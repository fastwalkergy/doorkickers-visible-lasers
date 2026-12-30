// Light blinding: an enemy looking into a trooper's tactical light, with the beam running across its eyes, gets the
// game's own stun state (Human_Server::CmdStun, the one a flashbang's StunEffect applies).
// A steady light dazzles once per exposure (the enemy then squints and turns away); the Engagement behavior's Strobe
// keeps re-dazzling, so a strobing light holds the enemy stunned while it shines on the eyes.
// Client frame only: called from Lights_Show while the light is on; the enemy is found in Human_Client_typeList and its
// server human by entity id. Voice lines live in BlindVoice.cpp, surrender in BlindSurrender.cpp, the back alert in
// BlindAlertBack.cpp and the disabled panic fire in BlindPanic.cpp.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <random>
#include <unordered_map>

#include "BlindGame.h"
#include "BlindInternal.h"
#include "Lasers.h"
#include "game/Game.h"

std::unordered_map<uint32_t, Exposed> g_exposed; // by enemy entity id, client game time

namespace {

std::mt19937 g_rng{std::random_device{}()};
int g_glanceWindowMs = 0; // start of the current glance budget window
int g_glanceUsed = 0;     // glances applied in this window

// Counts the lights dazzling the same human in this frame; the array is fixed and tiny (no allocation).
// At most 4 sources are kept: an extra source replaces the oldest slot.
int RecordLightHit(Exposed& exposed, uint32_t trooperId, int now)
{
    int slot = -1;
    int oldest = 0;
    for (int i = 0; i < static_cast<int>(std::size(exposed.lights)); ++i) {
        Exposed::LightHit& hit = exposed.lights[i];
        if (hit.trooperId == trooperId) {
            hit.ms = now;
            slot = i;
        }
        if (hit.trooperId == 0 || now < hit.ms || now - hit.ms > 2) {
            if (slot < 0) {
                slot = i;
            }
        } else if (hit.ms < exposed.lights[oldest].ms) {
            oldest = i;
        }
    }
    if (slot < 0) {
        // All slots are fresh: replace the oldest source.
        slot = oldest;
    }
    exposed.lights[slot] = {trooperId, now};
    int active = 0;
    for (const Exposed::LightHit& hit : exposed.lights) {
        if (hit.trooperId != 0 && now >= hit.ms && now - hit.ms <= 2) {
            ++active;
        }
    }
    return active;
}

float GlanceFactor()
{
    return std::clamp(g_settings.blindGlancePct, 0.0f, 100.0f) / 100.0f;
}

// Shorter with distance: full within blindFalloffNearM, down to blindFalloffFarPct at the light's range edge.
float DistanceFalloff(float distance, float range)
{
    const float nearM = g_settings.blindFalloffNearM;
    const float far = std::clamp(g_settings.blindFalloffFarPct, 0.0f, 100.0f) / 100.0f;
    if (distance <= nearM || range <= nearM) {
        return 1.0f;
    }
    float t = std::min((distance - nearM) / (range - nearM), 1.0f);
    return 1.0f - t * (1.0f - far);
}

bool IsType(void* human, const dk2ml::Enum& type)
{
    void* tmpl = game::Entity_Common_m_pTemplate(human);
    return tmpl && game::Human_Template_type(tmpl) == type.Get();
}

// The enemy's aim (m_aimDirection), or its body's forward when that's flat. Horizontal: toLight is light - enemy.
bool LooksAtLight(void* enemy, float toLightX, float toLightZ, float faceCos)
{
    const game::Vector3& aim = game::Human_Client_m_aimDirection(enemy);
    float x = aim.x;
    float z = aim.z;
    if (x * x + z * z < 1e-6f) {
        const game::Vector3& forward = game::Entity_Common_m_forward(enemy);
        x = forward.x;
        z = forward.z;
    }
    float faceLength = std::sqrt(x * x + z * z);
    float toLength = std::sqrt(toLightX * toLightX + toLightZ * toLightZ);
    if (faceLength < 1e-4f || toLength < 1e-4f) {
        return false;
    }
    float cosine = (x * toLightX + z * toLightZ) / (faceLength * toLength);
    return cosine >= faceCos;
}

} // namespace

std::mt19937& BlindRng()
{
    return g_rng;
}

bool BlindRollChance(float percent)
{
    return percent > 0.0f && static_cast<int>(BlindRng()() % 100) < static_cast<int>(percent);
}

bool BlindInCooldown(int now, int lastMs, int cooldownMs)
{
    return now >= lastMs && now - lastMs < cooldownMs;
}

void Blind_Forget(void* human)
{
    if (human) {
        g_exposed.erase(game::Entity_Common_m_id(human));
    }
}

void Blind_MissionStart()
{
    g_exposed.clear();
    g_glanceWindowMs = 0;
    g_glanceUsed = 0;
    BlindVoice_MissionStart();
}

void Blind_LogStatus()
{
    if (!BlindGame::CanStun()) {
        game::api->Log("blind: off (server names missing: see the missing names above)");
        return;
    }
    const float stackPct = std::clamp(g_settings.blindStackPct, 0.0f, 100.0f);
    game::api->Log("blind: ready (Light blinds %.2f s; eye hit full, strobe light in view %.0f%% as a glance; steady light "
                   "dazzles once per exposure, strobe keeps re-dazzling%s; back alert %s; teammates %s%s; extra light "
                   "+%.0f%%)",
                   g_settings.blindS, GlanceFactor() * 100.0f,
                   BlindGame::GetEyePos ? "" : ", no GetEyePos: eye height estimated",
                   BlindGame::CanAlertBack() ? "ready" : "unavailable",
                   g_settings.blindTeammates ? "blinded" : "not blinded",
                   g_settings.blindTeammates && g_settings.blindGoggles ? " (wear goggles)" : "", stackPct);
}

void Blind_Update(void* human, const game::Vector3& from, const game::Vector3& aim, const LightStyle& style,
                  bool strobing)
{
    const int stunMs = static_cast<int>(g_settings.blindS * 1000.0f);
    if (stunMs <= kMinStunMs || !BlindGame::CanStun()) {
        return;
    }
    void* server = *BlindGame::g_pGameServer;
    void* client = *game::g_pGameClient;
    if (!server || !client || game::Editing() || game::Entity_Common_m_health(human) <= 0) {
        return;
    }

    const int now = game::GameCommon_m_gameTime(client);
    const int glanceMs = static_cast<int>(stunMs * GlanceFactor());
    const float range = style.rangeM;
    const float halfWidthCos = std::cos(std::clamp(style.widthDeg, 1.0f, 179.0f) * 0.5f * kPi / 180.0f);
    const float faceCos = std::cos(std::clamp(g_settings.blindFaceConeDeg, 1.0f, 180.0f) * kPi / 180.0f);
    const float eyeHeightM = std::clamp(g_settings.blindEyeHeightM, 0.0f, 5.0f);
    const float bodyHeightM = std::clamp(g_settings.blindBodyHeightM, 0.0f, 5.0f);
    const float eyeRadiusM = std::clamp(g_settings.blindEyeRadiusM, 0.0f, 5.0f);
    // The eye is within 5 m (the clamp above) of the origin: reject far or behind enemies before GetEyePos.
    const float prefilterMarginM = 5.0f + eyeRadiusM;
    const float prefilterRangeM = range + prefilterMarginM;
    game::Vector3 direction{aim.x, aim.y, aim.z};
    float aimLength = std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (aimLength < 1e-4f) {
        return;
    }
    direction.x /= aimLength;
    direction.y /= aimLength;
    direction.z /= aimLength;
    const uint32_t visionBlock = static_cast<uint32_t>(game::COL_VISION_BLOCK.Get());

    const int glanceWindowMs = static_cast<int>(std::clamp(g_settings.blindGlanceWindowS, 0.0f, 10.0f) * 1000.0f);
    if (now < g_glanceWindowMs || now - g_glanceWindowMs >= glanceWindowMs) {
        g_glanceWindowMs = now;
        g_glanceUsed = 0;
    }
    const int exposureGapMs = static_cast<int>(std::clamp(g_settings.blindSteadyGapS, 0.0f, 10.0f) * 1000.0f);
    const int minIntervalMs = static_cast<int>(std::clamp(g_settings.blindMinIntervalS, 0.0f, 10.0f) * 1000.0f);
    // While a target is already lit (adapted or inside the strobe refresh), LOS only needs an occasional recheck.
    const int losRecheckMs = std::clamp(exposureGapMs / 2, 20, 150);
    const float stackPct = std::clamp(g_settings.blindStackPct, 0.0f, 100.0f);
    const uint32_t trooperId = game::Entity_Common_m_id(human);

    game::EachHuman([&](void* enemy) {
        const bool isEnemy = IsType(enemy, game::HUMAN_BADGUY);
        const bool isFriend = IsType(enemy, game::HUMAN_GOODGUY);
        if (!isEnemy && !isFriend) {
            return true;
        }
        if (game::Entity_Common_m_health(enemy) <= 0) {
            g_exposed.erase(game::Entity_Common_m_id(enemy));
            return true;
        }
        if (enemy == human || game::Human_Client_m_isSurrendered(enemy)) {
            return true;
        }
        if (isFriend && !g_settings.blindTeammates) {
            return true; // like the flashbang (friendlyFire off): the light only blinds enemies by default
        }

        const game::Vector3& origin = game::Entity_Common_m_origin(enemy);
        game::Vector3 toOrigin{origin.x - from.x, origin.y - from.y, origin.z - from.z};
        float originAlong = toOrigin.x * direction.x + toOrigin.y * direction.y + toOrigin.z * direction.z;
        float originDistSq = toOrigin.x * toOrigin.x + toOrigin.y * toOrigin.y + toOrigin.z * toOrigin.z;
        if (originAlong < -prefilterMarginM || originDistSq > prefilterRangeM * prefilterRangeM) {
            return true;
        }

        game::Vector3 eye{origin.x, origin.y + eyeHeightM, origin.z};
        game::Vector3 look{};
        if (BlindGame::GetEyePos) {
            BlindGame::GetEyePos(enemy, &eye, &look); // fills both even when it returns false
        }

        game::Vector3 toEye{eye.x - from.x, eye.y - from.y, eye.z - from.z};
        float along = toEye.x * direction.x + toEye.y * direction.y + toEye.z * direction.z;
        float distance = std::sqrt(toEye.x * toEye.x + toEye.y * toEye.y + toEye.z * toEye.z);
        if (along <= 0.0f || distance > range) {
            return true;
        }
        float lateral2 = toEye.x * toEye.x + toEye.y * toEye.y + toEye.z * toEye.z - along * along;
        const bool eyeHit = lateral2 <= eyeRadiusM * eyeRadiusM;
        if (!LooksAtLight(enemy, from.x - eye.x, from.z - eye.z, faceCos)) {
            if (isEnemy && g_settings.blindBackAlert) {
                Blind_AlertBack(server, human, enemy, from, direction, halfWidthCos, range, eyeHit, now);
            }
            return true; // back or far side to the light: no dazzle
        }
        // 余光: the beam misses the eyes, but the strobe's light is in view and the body is inside the cone.
        bool glance = false;
        if (!eyeHit) {
            if (!strobing || glanceMs <= kMinStunMs) {
                return true;
            }
            game::Vector3 toChest{origin.x - from.x, origin.y + bodyHeightM - from.y, origin.z - from.z};
            float chestLength =
                std::sqrt(toChest.x * toChest.x + toChest.y * toChest.y + toChest.z * toChest.z);
            if (chestLength < 1e-3f ||
                (toChest.x * direction.x + toChest.y * direction.y + toChest.z * direction.z) / chestLength <
                    halfWidthCos) {
                return true; // the light doesn't cover the body either
            }
            glance = true;
        }
        int appliedMs = static_cast<int>((glance ? glanceMs : stunMs) * DistanceFalloff(distance, range));
        if (appliedMs <= kMinStunMs) {
            appliedMs = kMinStunMs + 1;
        }
        // Goggles (self-made; the game has no eyewear item or flash protection trait): teammates ignore glances
        // and take half the time from a direct eye hit.
        if (isFriend && g_settings.blindGoggles) {
            if (glance) {
                return true;
            }
            appliedMs = std::max(appliedMs / 2, kMinStunMs + 1);
        }
        if (glance && g_settings.blindGlanceMax > 0 && g_glanceUsed >= g_settings.blindGlanceMax) {
            return true; // this flash's glance budget is used up
        }

        const uint32_t id = game::Entity_Common_m_id(enemy);
        Exposed& exposed = g_exposed[id];
        // Track this light while it covers the target (also in the refresh/adapted frames) so extra lights stack.
        const int activeLights = RecordLightHit(exposed, trooperId, now);
        const float stackMul = std::clamp(1.0f + static_cast<float>(activeLights - 1) * stackPct / 100.0f, 1.0f, 3.0f);
        const int boostedMs = static_cast<int>(appliedMs * stackMul);
        const bool newExposure = now < exposed.lastLitMs || now - exposed.lastLitMs > exposureGapMs;
        const int appliedRefreshMs = std::max(boostedMs / 2, minIntervalMs);
        const bool inRefresh = strobing && now >= exposed.lastStunMs && now - exposed.lastStunMs < appliedRefreshMs;
        const bool adapted = !strobing && !newExposure;
        // Another trooper's light already stunned this target in this very frame: apply the stacked duration now.
        const bool stackApply = stackMul > 1.0f && activeLights > 1 && exposed.lastStunMs == now;
        game::Vector3 toEyeDirection{toEye.x / distance, toEye.y / distance, toEye.z / distance};
        if (!stackApply && (inRefresh || adapted)) {
            // Already exposed: keep the exposure fresh without a LOS raycast every frame, but recheck it now and
            // then so a target behind a wall stops counting as lit.
            if (now >= exposed.lastLosCheckMs && now - exposed.lastLosCheckMs < losRecheckMs) {
                exposed.lastLitMs = now;
                return true;
            }
            if (!game::GameCommon_HasLineOfSight(&from, &toEyeDirection, kLosFovDeg, enemy, visionBlock, false)) {
                return true;
            }
            exposed.lastLosCheckMs = now;
            exposed.lastLitMs = now;
            return true;
        }
        if (!stackApply &&
            !game::GameCommon_HasLineOfSight(&from, &toEyeDirection, kLosFovDeg, enemy, visionBlock, false)) {
            return true;
        }
        exposed.lastLosCheckMs = now;
        exposed.lastLitMs = now;

        void* serverHuman = BlindGame::GetEntityHuman(server, id);
        if (!serverHuman) {
            return true;
        }
        // Panic fire is off for now: PanicFire() lives in BlindPanic.cpp, but isn't called (and has no menu setting).
        const bool shouted = newExposure && BlindRollChance(g_settings.blindShout) &&
                             Blind_PlayVoice(BlindVoicePool::Cries, exposed, now, id);
        BlindGame::CmdStun(serverHuman, boostedMs);
        if (BlindGame::CmdPinned) {
            BlindGame::CmdPinned(serverHuman); // pinned-down state on top of the stun
        }
        if (isEnemy) {
            Blind_SurrenderAfterDazzle(enemy, serverHuman, id, newExposure);
        }
        exposed.lastStunMs = now;
        if (glance && !stackApply) {
            ++g_glanceUsed;
        }
        if (stackApply && (now < exposed.lastStackLogMs || now - exposed.lastStackLogMs > exposureGapMs)) {
            game::api->Log("blind: %u hit by %d lights, stunned %.2f s (x%.2f)", id, activeLights,
                           boostedMs / 1000.0f, stackMul);
            exposed.lastStackLogMs = now;
        }
        // One line per new exposure: strobe refreshes would otherwise log repeatedly for the same target.
        if (newExposure) {
            game::api->Log("blind: trooper %u stunned %s %u for %.2f s (%.1f m, %s; eye offset %.2f m, %s%s%s; %d lights x%.2f)",
                           trooperId, isEnemy ? "enemy" : "teammate", id,
                           boostedMs / 1000.0f, distance, strobing ? "strobe" : "steady",
                           std::sqrt(std::max(lateral2, 0.0f)), glance ? "glance" : "eye",
                           shouted ? ", shouted" : "", BlindGame::CmdPinned ? ", pinned" : "", activeLights, stackMul);
        }
        return true;
    });
}
