// Light blinding: an enemy looking into a trooper's tactical light, with the beam running across its eyes, gets the
// game's own stun state (Human_Server::CmdStun, the one a flashbang's StunEffect applies).
// A steady light dazzles once per exposure (the enemy then squints and turns away); the Engagement behavior's Strobe
// keeps re-dazzling, so a strobing light holds the enemy stunned while it shines on the eyes.
// Client frame only: called from Lights_Show while the light is on; the enemy is found in Human_Client_typeList and its
// server human by entity id.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <unordered_map>

#include "Lasers.h"
#include "game/Game.h"

namespace {

constexpr float kPi = 3.14159265f;
constexpr int kMinStunMs = 150;       // CmdStun does something else for durations <= 150
constexpr float kLosFovDeg = 120.0f;  // HasLineOfSight also tests the angle: wide, the cone is tested here
const char* const kShoutVoiceline = "VOX_AI_PINNED_DOWN"; // what the game plays for a pinned-down human

// Human_Server layout used by the AI's shoot command (from the 1.16 build's ProcessCmdShootFirearmProjectile and the
// AI code that queues it). Fixed offsets: recheck them against the PDB when the game updates.
constexpr int kCmdStateOffset = 4;      // int: 0 = set the shot up, 1 = continue it
constexpr int kCmdPointAOffset = 0x10;  // Vector3: aim point (goes to Human_Server+0x240 for the shot)
constexpr int kCmdPointBOffset = 0x1c;  // Vector3: target point (range, weapon target)
constexpr int kCmdAiIndexOffset = 0x58; // int: index of the human's active AI in the +0x12c0 array
constexpr int kAiArrayOffset = 0x12c0;  // void*[kMaxAiCount]
constexpr int kActiveAiOffset = 0x1398; // void*: the human's active AI
constexpr int kMaxAiCount = 27;
constexpr int kWeaponOffset = 0x14c0;    // Human_Server: the equipped item's server object (*void)
constexpr int kAiStateOffset = 0x2c;     // the AI's state: ProcessCmdShootFirearmProjectile wants 3 or 5
constexpr int kAiAmmoOffset = 0x3c;      // >> 16: something like rounds in the magazine; 0 = won't shoot
constexpr int kWeaponTypeOffset = 0x10;  // the server item's type: 2 = what the shot needs
constexpr int kPanicCheckMs = 500;

struct PanicCheck {
    void* serverHuman = nullptr;
    void* cmd = nullptr;
    int startMs = 0;
};

PanicCheck g_panicCheck; // the last queued panic command, checked once after kPanicCheckMs

struct Exposed {
    int lastLitMs = 0;  // last frame the light was on the enemy's face
    int lastStunMs = 0; // last CmdStun / panic fire call
    int lastBackMs = -1000000; // last frame the light was on the enemy's back
};

// AI::sAwarenessEvent (PDB: 64 bytes) and the values of a loud gunshot's event in Human_Server/Firearm::Fire.
struct AwarenessEvent {
    int type;
    int subType;
    uint32_t emitterId;
    uint32_t reserved;
    void* emitter;
    void* item;
    game::Vector3 location;
    float radius;
    game::Vector3 v2;
    float tail;
};
static_assert(sizeof(AwarenessEvent) == 64);

std::unordered_map<uint32_t, Exposed> g_exposed; // by enemy entity id, client game time
std::mt19937 g_rng{std::random_device{}()};
int g_glanceWindowMs = 0; // start of the current glance budget window
int g_glanceUsed = 0;     // glances applied in this window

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

bool PanicFireReady()
{
    return game::Human_Server_CreateQueueCommand && game::Human_Server_ProcessCmdShootFirearmProjectile &&
           game::HUMAN_CMD_SHOOT_FIREARM_PROJECTILE.Resolved();
}

bool HasGun(void* enemy)
{
    void* item = game::Human_Client_m_pEquippedItem(enemy);
    return item && game::Equipment_Template_type(item) == static_cast<int>(game::EQUIPMENT_FIREARM.Get());
}

// The index ProcessCmdShootFirearmProjectile expects at cmd+0x58: the human's active AI's slot in the +0x12c0 array.
int AiIndex(void* serverHuman)
{
    void* active = dk2ml::At<void*>(serverHuman, kActiveAiOffset);
    if (!active) {
        return -1;
    }
    for (int i = 0; i < kMaxAiCount; ++i) {
        if (dk2ml::At<void*>(serverHuman, kAiArrayOffset + i * 8) == active) {
            return i;
        }
    }
    return -1;
}

// Queues the AI's own shoot command toward a random point: the enemy fires wildly where it happens to point.
bool PanicFire(void* serverHuman, const game::Vector3& origin, uint32_t id, int now, game::Vector3* pointOut)
{
    if (!PanicFireReady()) {
        return false;
    }
    int aiIndex = AiIndex(serverHuman);
    if (aiIndex < 0) {
        return false;
    }
    void* ai = dk2ml::At<void*>(serverHuman, kActiveAiOffset);
    void* weapon = dk2ml::At<void*>(serverHuman, kWeaponOffset);
    game::api->Log("blind: enemy %u panic check: ai state %d, ammo %d, weapon %p type %d", id,
                   ai ? dk2ml::At<int>(ai, kAiStateOffset) : -1, ai ? (dk2ml::At<int>(ai, kAiAmmoOffset) >> 16) : -1,
                   weapon, weapon ? dk2ml::At<int>(weapon, kWeaponTypeOffset) : -1);
    std::uniform_real_distribution<float> angle(0.0f, 2.0f * kPi);
    const float panicMinM = std::min(g_settings.blindPanicMinM, g_settings.blindPanicMaxM);
    const float panicMaxM = std::max(g_settings.blindPanicMinM, g_settings.blindPanicMaxM);
    std::uniform_real_distribution<float> distance(panicMinM, panicMaxM);
    std::uniform_real_distribution<float> height(0.3f, 1.5f);
    float a = angle(g_rng);
    float d = distance(g_rng);
    game::Vector3 point{origin.x + std::cos(a) * d, origin.y + height(g_rng), origin.z + std::sin(a) * d};

    void* cmd = game::Human_Server_CreateQueueCommand(serverHuman,
                                                      static_cast<int>(game::HUMAN_CMD_SHOOT_FIREARM_PROJECTILE.Get()),
                                                      game::Human_Server_ProcessCmdShootFirearmProjectile.Address(),
                                                      nullptr);
    if (!cmd) {
        return false;
    }
    dk2ml::At<int>(cmd, kCmdStateOffset) = 0;
    dk2ml::At<int>(cmd, kCmdAiIndexOffset) = aiIndex;
    dk2ml::At<game::Vector3>(cmd, kCmdPointAOffset) = point;
    dk2ml::At<game::Vector3>(cmd, kCmdPointBOffset) = point;
    g_panicCheck = {serverHuman, cmd, now};
    *pointOut = point;
    return true;
}

bool IsType(void* human, const dk2ml::Enum& type)
{
    void* tmpl = game::Entity_Common_m_pTemplate(human);
    return tmpl && game::Human_Template_type(tmpl) == type.Get();
}

// The enemy's aim (m_aimDirection), or its body's forward when that's flat. Horizontal: toLight is light - enemy.
bool LooksAtLight(void* enemy, float toLightX, float toLightZ)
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
    return cosine >= std::cos(std::clamp(g_settings.blindFaceConeDeg, 1.0f, 180.0f) * kPi / 180.0f);
}

constexpr int kBrainOffset = 0x14c0; // Human_Server::m_pBrain (PDB)
constexpr int kEventHearCombat = 10; // AI::eEventType, the one a loud gunshot emits
constexpr int kEventEquip = 7;       // AI::eEventSubtype::ST_EQUIPMENT

// A light on a turned back: feed the enemy the same event a loud gunshot gives (Normal Guy: becomeAlerted +
// investigate), aimed at the light, once per exposure.
void AlertBack(void* server, void* trooper, void* enemy, const game::Vector3& from, const game::Vector3& direction,
               float halfWidthCos, float range, bool eyeHit, int now)
{
    if (!game::AI_Brain_AddEvent) {
        return;
    }
    const game::Vector3& origin = game::Entity_Common_m_origin(enemy);
    game::Vector3 toBody{origin.x - from.x, origin.y + std::clamp(g_settings.blindBodyHeightM, 0.0f, 5.0f) - from.y,
                         origin.z - from.z};
    float bodyLength = std::sqrt(toBody.x * toBody.x + toBody.y * toBody.y + toBody.z * toBody.z);
    if (bodyLength < 1e-3f ||
        (!eyeHit && (bodyLength > range ||
                     (toBody.x * direction.x + toBody.y * direction.y + toBody.z * direction.z) / bodyLength <
                         halfWidthCos))) {
        return; // the beam doesn't cover the body
    }
    const uint32_t id = game::Entity_Common_m_id(enemy);
    Exposed& exposed = g_exposed[id];
    const int gapMs = static_cast<int>(std::clamp(g_settings.blindSteadyGapS, 0.0f, 10.0f) * 1000.0f);
    const bool newExposure = now < exposed.lastBackMs || now - exposed.lastBackMs > gapMs;
    exposed.lastBackMs = now;
    if (!newExposure) {
        return;
    }
    game::Vector3 toBodyDir{toBody.x / bodyLength, toBody.y / bodyLength, toBody.z / bodyLength};
    uint32_t visionBlock = static_cast<uint32_t>(game::COL_VISION_BLOCK.Get());
    if (!game::GameCommon_HasLineOfSight(&from, &toBodyDir, kLosFovDeg, enemy, visionBlock, false)) {
        return;
    }
    void* serverHuman = game::GameServer_GetEntityHuman(server, id);
    void* brain = serverHuman ? dk2ml::At<void*>(serverHuman, kBrainOffset) : nullptr;
    if (!brain) {
        return;
    }
    AwarenessEvent event{};
    event.type = kEventHearCombat;
    event.subType = kEventEquip;
    event.emitterId = game::Entity_Common_m_id(trooper);
    event.emitter = game::GameServer_GetEntityHuman(server, event.emitterId);
    event.location = from;
    game::AI_Brain_AddEvent(brain, &event);
    game::api->Log("blind: enemy %u alerted from behind by trooper %u", id, event.emitterId);
}

// Whether the light this frame is the Engagement behavior's strobe (same conditions as Lasers.cpp's Shown).
bool StrobeShowing(void* human)
{
    const Behaviors& behaviors = Settings_Behaviors(game::NvgView());
    return behaviors.onLight && behaviors.mode == kBehaviorStrobe && Settings_On(kBehaviors) &&
           Units_On(human, kBehaviors) && Engagement_Active(human, behaviors);
}

} // namespace

void Blind_MissionStart()
{
    g_exposed.clear();
    g_glanceWindowMs = 0;
    g_glanceUsed = 0;
}

void Blind_LogStatus()
{
    if (!game::Human_Server_CmdStun || !game::g_pGameServer || !game::GameServer_GetEntityHuman) {
        game::api->Log("blind: off (server names missing: see the missing names above)");
        return;
    }
    game::api->Log("blind: ready (Light blinds %.2f s; eye hit full, strobe light in view %.0f%% as a glance; steady light "
                   "dazzles once per exposure, strobe keeps re-dazzling%s; panic fire %.0f%% %s; teammates %s%s)",
                   g_settings.blindS, GlanceFactor() * 100.0f,
                   game::Human_Client_GetEyePos ? "" : ", no GetEyePos: eye height estimated", g_settings.blindPanic,
                   PanicFireReady() ? "ready" : "unavailable",
                   g_settings.blindTeammates ? "blinded" : "not blinded",
                   g_settings.blindTeammates && g_settings.blindGoggles ? " (wear goggles)" : "");
}

void Blind_Update(void* human, const game::Vector3& from, const game::Vector3& aim, const LightStyle& style)
{
    const int stunMs = static_cast<int>(g_settings.blindS * 1000.0f);
    if (stunMs <= kMinStunMs || !game::Human_Server_CmdStun || !game::g_pGameServer || !game::GameServer_GetEntityHuman) {
        return;
    }
    void* server = *game::g_pGameServer;
    void* client = *game::g_pGameClient;
    if (!server || !client || game::Editing() || game::Entity_Common_m_health(human) <= 0) {
        return;
    }

    const int now = game::GameCommon_m_gameTime(client);
    if (g_panicCheck.serverHuman && now >= g_panicCheck.startMs && now - g_panicCheck.startMs >= kPanicCheckMs) {
        int cmdType = static_cast<int>(game::HUMAN_CMD_SHOOT_FIREARM_PROJECTILE.Get());
        void* still = game::Human_Server_TryFindQueuedCommand
                          ? game::Human_Server_TryFindQueuedCommand(g_panicCheck.serverHuman, cmdType)
                          : nullptr;
        if (still == g_panicCheck.cmd) {
            game::api->Log("blind: panic cmd %p still queued after %d ms, state %d", g_panicCheck.cmd, kPanicCheckMs,
                           dk2ml::At<int>(g_panicCheck.cmd, kCmdStateOffset));
        } else {
            game::api->Log("blind: panic cmd %p gone after %d ms (done, or dropped by the AI)", g_panicCheck.cmd,
                           kPanicCheckMs);
        }
        g_panicCheck = {};
    }
    const int glanceMs = static_cast<int>(stunMs * GlanceFactor());
    const bool strobing = StrobeShowing(human);
    const float range = style.rangeM;
    const float halfWidthCos = std::cos(std::clamp(style.widthDeg, 1.0f, 179.0f) * 0.5f * kPi / 180.0f);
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

    game::EachHuman([&](void* enemy) {
        const bool isEnemy = IsType(enemy, game::HUMAN_BADGUY);
        const bool isFriend = IsType(enemy, game::HUMAN_GOODGUY);
        if ((!isEnemy && !isFriend) || enemy == human || game::Entity_Common_m_health(enemy) <= 0 ||
            game::Human_Client_m_isSurrendered(enemy)) {
            return true;
        }
        if (isFriend && !g_settings.blindTeammates) {
            return true; // like the flashbang (friendlyFire off): the light only blinds enemies by default
        }

        const game::Vector3& origin = game::Entity_Common_m_origin(enemy);
        game::Vector3 eye{origin.x, origin.y + std::clamp(g_settings.blindEyeHeightM, 0.0f, 5.0f), origin.z};
        game::Vector3 look{};
        if (game::Human_Client_GetEyePos) {
            game::Human_Client_GetEyePos(enemy, &eye, &look); // fills both even when it returns false
        }

        game::Vector3 toEye{eye.x - from.x, eye.y - from.y, eye.z - from.z};
        float along = toEye.x * direction.x + toEye.y * direction.y + toEye.z * direction.z;
        float distance = std::sqrt(toEye.x * toEye.x + toEye.y * toEye.y + toEye.z * toEye.z);
        if (along <= 0.0f || distance > range) {
            return true;
        }
        float lateral2 = toEye.x * toEye.x + toEye.y * toEye.y + toEye.z * toEye.z - along * along;
        const float eyeRadiusM = std::clamp(g_settings.blindEyeRadiusM, 0.0f, 5.0f);
        const bool eyeHit = lateral2 <= eyeRadiusM * eyeRadiusM;
        if (!LooksAtLight(enemy, from.x - eye.x, from.z - eye.z)) {
            if (isEnemy && g_settings.blindBackAlert) {
                AlertBack(server, human, enemy, from, direction, halfWidthCos, range, eyeHit, now);
            }
            return true; // back or far side to the light: no dazzle
        }
        // 余光: the beam misses the eyes, but the strobe's light is in view and the body is inside the cone.
        bool glance = false;
        if (!eyeHit) {
            if (!strobing || glanceMs <= kMinStunMs) {
                return true;
            }
            game::Vector3 toChest{origin.x - from.x, origin.y + std::clamp(g_settings.blindBodyHeightM, 0.0f, 5.0f) - from.y,
                                  origin.z - from.z};
            float chestLength =
                std::sqrt(toChest.x * toChest.x + toChest.y * toChest.y + toChest.z * toChest.z);
            if (chestLength < 1e-3f ||
                (toChest.x * direction.x + toChest.y * direction.y + toChest.z * direction.z) / chestLength <
                    halfWidthCos) {
                return true; // the light doesn't cover the body either
            }
            glance = true;
        }
        game::Vector3 toEyeDirection{toEye.x / distance, toEye.y / distance, toEye.z / distance};
        if (!game::GameCommon_HasLineOfSight(&from, &toEyeDirection, kLosFovDeg, enemy, visionBlock, false)) {
            return true;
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
        const int exposureGapMs = static_cast<int>(std::clamp(g_settings.blindSteadyGapS, 0.0f, 10.0f) * 1000.0f);
        const bool newExposure = now < exposed.lastLitMs || now - exposed.lastLitMs > exposureGapMs;
        exposed.lastLitMs = now;
        const int minIntervalMs = static_cast<int>(std::clamp(g_settings.blindMinIntervalS, 0.0f, 10.0f) * 1000.0f);
        const int appliedRefreshMs = std::max(appliedMs / 2, minIntervalMs);
        if (strobing) {
            if (now >= exposed.lastStunMs && now - exposed.lastStunMs < appliedRefreshMs) {
                return true; // the last flash already stunned it
            }
        } else if (!newExposure) {
            return true; // steady light on an already dazzled face: the enemy has adapted
        }

        void* serverHuman = game::GameServer_GetEntityHuman(server, id);
        if (!serverHuman) {
            return true;
        }
        // Panic: first the chance, then a gun, then wild fire in a random direction instead of the stun.
        const int panicPercent = static_cast<int>(g_settings.blindPanic);
        if (isEnemy && panicPercent > 0 && static_cast<int>(g_rng() % 100) < panicPercent && HasGun(enemy)) {
            game::Vector3 point{};
            if (PanicFire(serverHuman, origin, id, now, &point)) {
                exposed.lastStunMs = now;
                game::api->Log("blind: enemy %u panics and fires at (%.1f, %.1f, %.1f) (%.1f m, %s; eye offset %.2f m, %s)",
                               id, point.x, point.y, point.z, distance, strobing ? "strobe" : "steady",
                               std::sqrt(std::max(lateral2, 0.0f)), glance ? "glance" : "eye");
                return true;
            }
        }
        const bool shouted = g_settings.blindShout > 0.0f && static_cast<int>(g_rng() % 100) <
                                                           static_cast<int>(g_settings.blindShout) &&
                             game::Human_Client_PlayVoiceline;
        if (shouted) {
            game::Human_Client_PlayVoiceline(enemy, kShoutVoiceline, false);
        }
        game::Human_Server_CmdStun(serverHuman, appliedMs);
        if (game::Human_Server_CmdPinned) {
            game::Human_Server_CmdPinned(serverHuman); // pinned-down state on top of the stun
        }
        exposed.lastStunMs = now;
        if (glance) {
            ++g_glanceUsed;
        }
        game::api->Log("blind: trooper %u stunned %s %u for %.2f s (%.1f m, %s; eye offset %.2f m, %s%s%s)",
                       game::Entity_Common_m_id(human), isEnemy ? "enemy" : "teammate", id, appliedMs / 1000.0f,
                       distance, strobing ? "strobe" : "steady", std::sqrt(std::max(lateral2, 0.0f)),
                       glance ? "glance" : "eye", shouted ? ", shouted" : "",
                       game::Human_Server_CmdPinned ? ", pinned" : "");
        return true;
    });
}