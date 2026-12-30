// Light blinding: an enemy looking into a trooper's tactical light, with the beam running across its eyes, gets the
// game's own stun state (Human_Server::CmdStun, the one a flashbang's StunEffect applies).
// A steady light dazzles once per exposure (the enemy then squints and turns away); the Engagement behavior's Strobe
// keeps re-dazzling, so a strobing light holds the enemy stunned while it shines on the eyes.
// Client frame only: called from Lights_Show while the light is on; the enemy is found in Human_Client_typeList and its
// server human by entity id.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <random>
#include <unordered_map>

#include "Lasers.h"
#include "game/Game.h"

namespace {

constexpr float kPi = 3.14159265f;
constexpr int kMinStunMs = 150;       // CmdStun does something else for durations <= 150
constexpr float kLosFovDeg = 120.0f;  // HasLineOfSight also tests the angle: wide, the cone is tested here
// One-shot sounds from mod/entities/dk2ml_vlasers.xml: the blind cries and back-alert shouts.
enum SoundTemplate {
    kSoundBlindCry1,
    kSoundBlindCry2,
    kSoundBackShout1,
    kSoundBackShout2,
    kSoundBackShout3,
    kSoundCount
};
constexpr const char* kSoundTemplates[kSoundCount] = {
    "dk2ml_vlasers_blind_cry_1", "dk2ml_vlasers_blind_cry_2", "dk2ml_vlasers_shout_1", "dk2ml_vlasers_shout_2",
    "dk2ml_vlasers_shout_3",
};
constexpr SoundTemplate kBlindCries[] = {kSoundBlindCry1, kSoundBlindCry2};
constexpr SoundTemplate kBackShouts[] = {kSoundBackShout1, kSoundBackShout2, kSoundBackShout3};

// What the server-side gun has to be in for a shot: the game's own shoot command only fires in these two states.
constexpr int kStateGuarded = 3;            // eEquipmentState::FIREARM_STATE_GUARDED
constexpr int kStateReadied = 5;            // eEquipmentState::FIREARM_STATE_READIED
constexpr float kServerEyeHeightM = 1.47f;  // y the game adds to the origin for AI::Human_TryShootingFirearm's from
constexpr float kPointTargetRadiusM = 0.4f; // target radius the game's point-target shoot commands pass

// Firearm::Fire's last argument (PDB `sFirearmShoot`, 40 bytes): the per-shot modifiers the AI's shoot path fills in.
struct FirearmShoot {
    float targetDist = 0.0f;            // 0x00
    float targetRadius = 0.0f;          // 0x04
    float accuracyAdd = 0.0f;           // 0x08
    float critChanceAdd = 0.0f;         // 0x0c
    float critChanceMul = 1.0f;         // 0x10
    float rpsAdd = 0.0f;                // 0x14
    float customRoundsPerSecond = 0.0f; // 0x18: <= 0 uses the ammo template's rate
    float suppressionScale = 1.0f;      // 0x1c
    float coverReduction = 0.0f;        // 0x20
    bool ignoreArmor = false;           // 0x24
    bool noAISoundEvent = false;        // 0x25: false = the shot reports a loud gunshot to the AI
};
static_assert(sizeof(FirearmShoot) == 40);

// All the game internals the blind feature touches, in one class. Every binding is resolved by name from the game's
// PDB at load (dk2ml: no address, no fixed offset in here). A name missing from a new game build is logged once by
// ResolveAll, the matching Can...() goes false, and only that part of the feature is skipped: the mod and the other
// parts keep working. The shared names (Equipment_Template::type, Human_Client::m_pEquippedItem, ...) stay in
// game\Game.cpp.
class BlindGame {
  public:
    // What a flashbang's stun does: Human_Server::CmdStun(ms), the server and its entity table.
    // ms; ignores <= 150; sets m_stunnedUntil = max(m_stunnedUntil, server game time + ms) and stops its commands.
    static inline dk2ml::Fn<void(void*, int)> CmdStun{"?CmdStun@Human_Server@@QEAAXH@Z", dk2ml::Optional};
    static inline dk2ml::Global<void*> g_pGameServer{"g_pGameServer", dk2ml::Optional};
    static inline dk2ml::Fn<void*(void*, uint32_t)> GetEntityHuman{
        "??$GetEntity@VHuman_Server@@@GameServer@@QEAAPEAVHuman_Server@@I@Z", dk2ml::Optional};

    // Panic fire: Firearm::Fire, the call AI::Human_TryShootingFirearm makes to loose one round (from = eye
    // position, to = unit aim direction, targetDist = 2D range, targetRadius = target size), and the server-side gun
    // it fires: Human_Server::m_pEquippedItem -> Equipment (m_pTemplate, m_state, m_quantity: rounds in the gun).
    static inline dk2ml::Fn<bool(void*, const game::Vector3& from, const game::Vector3& to, float targetDist,
                                  float targetRadius, const FirearmShoot& shoot)>
        FirearmFire{"?Fire@Firearm@@QEAA_NAEBVVector3@@0MMAEBUsFirearmShoot@@@Z", dk2ml::Optional};
    static inline dk2ml::Field<void*> Human_m_pEquippedItem{"Human_Server", "m_pEquippedItem", dk2ml::Optional};
    static inline dk2ml::Field<void*> Equipment_m_pTemplate{"Equipment", "m_pTemplate", dk2ml::Optional};
    static inline dk2ml::Field<int> Equipment_m_state{"Equipment", "m_state", dk2ml::Optional};
    static inline dk2ml::Field<uint16_t> Equipment_m_quantity{"Equipment", "m_quantity", dk2ml::Optional};

    // Back alert: AI::Brain::AddEvent(sAwarenessEvent) and Human_Server::m_pBrain.
    static inline dk2ml::Fn<void(void*, const void*)> BrainAddEvent{
        "?AddEvent@Brain@AI@@QEAAXAEBUsAwarenessEvent@2@@Z", dk2ml::Optional};
    static inline dk2ml::Field<void*> Human_m_pBrain{"Human_Server", "m_pBrain", dk2ml::Optional};

    // Extras: the enemy's eye and look-at points (filled even when it returns false) and the pinned-down state (status
    // command 7, may shout on its own).
    static inline dk2ml::Fn<bool(void*, game::Vector3*, game::Vector3*)> GetEyePos{
        "?GetEyePos@Human_Client@@QEBA_NAEAVVector3@@0@Z", dk2ml::Optional};
    static inline dk2ml::Fn<void(void*)> CmdPinned{"Human_Server::CmdPinned", dk2ml::Optional};

    static bool CanStun() { return CmdStun && g_pGameServer && GetEntityHuman; }
    static bool CanPanicFire()
    {
        return FirearmFire && Human_m_pEquippedItem.Resolved() && Equipment_m_pTemplate.Resolved() &&
               Equipment_m_state.Resolved() && Equipment_m_quantity.Resolved();
    }
    static bool CanAlertBack() { return BrainAddEvent && Human_m_pBrain.Resolved(); }
};

struct Exposed {
    int lastLitMs = -1000000;       // last frame the light was on the enemy's face
    int lastStunMs = -1000000;      // last CmdStun / panic fire call
    int lastLosCheckMs = -1000000;  // last frame LOS was confirmed while already exposed
    int lastBackMs = -1000000;      // last frame the light was on the enemy's back
    int lastVoiceMs = -1000000;     // last time this enemy played a shout or cry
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

constexpr int kVoiceGlobalCooldownMs = 2500; // at most one blind cry / back-alert shout across all enemies
constexpr int kVoiceHumanCooldownMs = 8000;  // and at most one per enemy
int g_lastVoiceMs = -1000000;
SoundTemplate g_lastVoiceTemplate = kSoundCount; // never matches a template

// Sound clips: one-shot runtime SoundEmitters from the mod's entity XML, one slot per clip. Only the latest emitter
// of each clip is kept; if it is still alive on the next play it is flagged for deletion, so emitters don't pile up.
struct SoundEmitterSlot {
    uint32_t id;
    void* entity;
    uint32_t sourceId; // the human that spoke; the emitter is stopped when it dies (0 = no source)
};
SoundEmitterSlot g_soundEmitters[kSoundCount];
bool g_soundEmitterFailed[kSoundCount] = {};

void* LiveEntity(const SoundEmitterSlot& piece)
{
    // Before ResolveAll (LoadSettings -> Blind_MissionStart) g_pGameClient has no address yet: don't touch it.
    if (piece.id == 0 || piece.id >= game::kEntityPoolSize || !game::g_pGameClient) {
        return nullptr;
    }
    void* client = *game::g_pGameClient;
    if (!client) {
        return nullptr;
    }
    void* const* pool = &dk2ml::At<void*>(client, game::GameCommon_m_entityPool.Offset());
    return pool[piece.id] == piece.entity ? piece.entity : nullptr;
}

bool RollChance(float percent)
{
    return percent > 0.0f && static_cast<int>(g_rng() % 100) < static_cast<int>(percent);
}

bool InCooldown(int now, int lastMs, int cooldownMs)
{
    return now >= lastMs && now - lastMs < cooldownMs;
}

bool IsHumanAlive(uint32_t id)
{
    bool alive = false;
    game::EachHuman([&](void* human) {
        if (game::Entity_Common_m_id(human) == id && game::Entity_Common_m_health(human) > 0) {
            alive = true;
            return false;
        }
        return true;
    });
    return alive;
}

// Client frame only. Returns false when the sound couldn't be created (e.g. the mod's sound data is missing).
bool PlaySound(SoundTemplate sound, uint32_t sourceId)
{
    void* client = *game::g_pGameClient;
    if (!client || !game::SoundEmitter_Client_Init || g_soundEmitterFailed[sound]) {
        return false;
    }
    if (void* previous = LiveEntity(g_soundEmitters[sound])) {
        game::Entity_Common_m_flags(previous) |= static_cast<uint32_t>(game::EF_DELETE_ME.Get());
    }
    g_soundEmitters[sound] = {};
    void* entity = game::GameClient_CreateRuntimeEntity(client, kSoundTemplates[sound], nullptr, true);
    if (!entity) {
        g_soundEmitterFailed[sound] = true;
        game::api->Log("couldn't create the \"%s\" sound emitter; no sound from it until the next mission",
                       kSoundTemplates[sound]);
        return false;
    }
    game::SoundEmitter_Client_Init(entity);
    g_soundEmitters[sound] = {game::Entity_Common_m_id(entity), entity, sourceId};
    return true;
}

// Picks a random clip from the pool, never the same clip twice in a row, and applies the global and per-enemy
// cooldowns. The cooldowns are game time, so they stop while paused and slow down with slow motion.
bool PlayVoice(const SoundTemplate* pool, int count, Exposed& exposed, int now, uint32_t sourceId)
{
    if (count <= 0 || InCooldown(now, g_lastVoiceMs, kVoiceGlobalCooldownMs) ||
        InCooldown(now, exposed.lastVoiceMs, kVoiceHumanCooldownMs)) {
        return false;
    }
    int index = static_cast<int>(g_rng() % count);
    if (count > 1 && pool[index] == g_lastVoiceTemplate) {
        index = (index + 1) % count;
    }
    const SoundTemplate sound = pool[index];
    if (!PlaySound(sound, sourceId)) {
        return false;
    }
    g_lastVoiceMs = now;
    g_lastVoiceTemplate = sound;
    exposed.lastVoiceMs = now;
    return true;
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

// Panic fire is switched off for now (no setting, nothing calls these): kept so it can be turned back on by
// calling PanicFire() from Blind_Update and restoring the menu options.
[[maybe_unused]] bool PanicFireReady()
{
    return BlindGame::CanPanicFire();
}

[[maybe_unused]] bool HasGun(void* enemy)
{
    void* item = game::Human_Client_m_pEquippedItem(enemy);
    return item && game::Equipment_Template_type(item) == static_cast<int>(game::EQUIPMENT_FIREARM.Get());
}

// Fires the enemy's gun once toward a random point with Firearm::Fire (the call AI::Human_TryShootingFirearm makes
// to loose one round): the shot does the damage, the muzzle flash and the loud gunshot AI event. Returns false, so
// the caller falls back to the stun, while the gun isn't ready to shoot (holstered, reloading, firing, empty...).
[[maybe_unused]] bool PanicFire(void* serverHuman, const game::Vector3& origin, uint32_t id, game::Vector3* pointOut)
{
    if (!BlindGame::CanPanicFire()) {
        return false;
    }
    void* item = BlindGame::Human_m_pEquippedItem(serverHuman);
    void* tmpl = item ? BlindGame::Equipment_m_pTemplate(item) : nullptr;
    const int state = item ? BlindGame::Equipment_m_state(item) : -1;
    const uint16_t rounds = item ? BlindGame::Equipment_m_quantity(item) : 0;
    const int type = tmpl ? game::Equipment_Template_type(tmpl) : -1;
    game::api->Log("blind: enemy %u panic check: item %p type %d state %d rounds %u", id, item, type, state, rounds);
    if (!item || type != static_cast<int>(game::EQUIPMENT_FIREARM.Get()) ||
        (state != kStateGuarded && state != kStateReadied) || rounds == 0) {
        return false;
    }

    std::uniform_real_distribution<float> angle(0.0f, 2.0f * kPi);
    const float panicMinM = std::min(g_settings.blindPanicMinM, g_settings.blindPanicMaxM);
    const float panicMaxM = std::max(g_settings.blindPanicMinM, g_settings.blindPanicMaxM);
    std::uniform_real_distribution<float> distance(panicMinM, panicMaxM);
    std::uniform_real_distribution<float> height(0.3f, 1.5f);
    const float a = angle(g_rng);
    const float d = distance(g_rng);
    game::Vector3 point{origin.x + std::cos(a) * d, origin.y + height(g_rng), origin.z + std::sin(a) * d};

    const game::Vector3 eye{origin.x, origin.y + kServerEyeHeightM, origin.z};
    game::Vector3 to{point.x - eye.x, point.y - eye.y, point.z - eye.z};
    const float range = std::sqrt(to.x * to.x + to.z * to.z); // the game passes the 2D distance
    const float length = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
    if (length < 1e-3f) {
        return false;
    }
    to.x /= length;
    to.y /= length;
    to.z /= length;
    FirearmShoot shoot{};
    shoot.targetDist = range;
    shoot.targetRadius = kPointTargetRadiusM;
    if (!BlindGame::FirearmFire(item, eye, to, shoot.targetDist, shoot.targetRadius, shoot)) {
        game::api->Log("blind: enemy %u panic fire refused by the game (state %d rounds %u)", id, state, rounds);
        return false;
    }
    *pointOut = point;
    return true;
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

constexpr int kEventHearCombat = 10; // AI::eEventType, the one a loud gunshot emits
constexpr int kEventEquip = 7;       // AI::eEventSubtype::ST_EQUIPMENT

// A light on a turned back: feed the enemy the same event a loud gunshot gives (Normal Guy: becomeAlerted +
// investigate), aimed at the light, once per exposure.
void AlertBack(void* server, void* trooper, void* enemy, const game::Vector3& from, const game::Vector3& direction,
               float halfWidthCos, float range, bool eyeHit, int now)
{
    if (!BlindGame::CanAlertBack()) {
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
    if (!newExposure) {
        return;
    }
    game::Vector3 toBodyDir{toBody.x / bodyLength, toBody.y / bodyLength, toBody.z / bodyLength};
    uint32_t visionBlock = static_cast<uint32_t>(game::COL_VISION_BLOCK.Get());
    if (!game::GameCommon_HasLineOfSight(&from, &toBodyDir, kLosFovDeg, enemy, visionBlock, false)) {
        return;
    }
    void* serverHuman = BlindGame::GetEntityHuman(server, id);
    void* brain = serverHuman ? BlindGame::Human_m_pBrain(serverHuman) : nullptr;
    if (!brain) {
        return;
    }
    AwarenessEvent event{};
    event.type = kEventHearCombat;
    event.subType = kEventEquip;
    event.emitterId = game::Entity_Common_m_id(trooper);
    event.emitter = BlindGame::GetEntityHuman(server, event.emitterId);
    event.location = from;
    BlindGame::BrainAddEvent(brain, &event);
    // Only a delivered alert counts as exposure: a blocked attempt is retried next frame instead of hiding the enemy
    // from the alert for the whole steady gap.
    exposed.lastBackMs = now;
    const bool shouted = RollChance(g_settings.blindBackShout) &&
                         PlayVoice(kBackShouts, static_cast<int>(std::size(kBackShouts)), exposed, now, id);
    game::api->Log("blind: enemy %u alerted from behind by trooper %u%s", id, event.emitterId,
                   shouted ? ", shouted" : "");
}

} // namespace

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
    g_lastVoiceMs = -1000000;
    g_lastVoiceTemplate = kSoundCount;
    for (int i = 0; i < kSoundCount; ++i) {
        if (void* entity = LiveEntity(g_soundEmitters[i])) {
            game::Entity_Common_m_flags(entity) |= static_cast<uint32_t>(game::EF_DELETE_ME.Get());
        }
        g_soundEmitters[i] = {};
        g_soundEmitterFailed[i] = false;
    }
}

// Called once per client frame: stops any voice emitter whose speaker has died or left the map.
void Blind_SoundTick()
{
    if (!*game::g_pGameClient) {
        return;
    }
    bool anyLive = false;
    for (const SoundEmitterSlot& slot : g_soundEmitters) {
        if (LiveEntity(slot)) {
            anyLive = true;
            break;
        }
    }
    if (!anyLive) {
        return;
    }
    for (SoundEmitterSlot& slot : g_soundEmitters) {
        void* entity = LiveEntity(slot);
        if (!entity) {
            slot = {};
            continue;
        }
        if (slot.sourceId != 0 && !IsHumanAlive(slot.sourceId)) {
            game::Entity_Common_m_flags(entity) |= static_cast<uint32_t>(game::EF_DELETE_ME.Get());
            slot = {};
        }
    }
}

void Blind_LogStatus()
{
    if (!BlindGame::CanStun()) {
        game::api->Log("blind: off (server names missing: see the missing names above)");
        return;
    }
    game::api->Log("blind: ready (Light blinds %.2f s; eye hit full, strobe light in view %.0f%% as a glance; steady light "
                   "dazzles once per exposure, strobe keeps re-dazzling%s; back alert %s; teammates %s%s)",
                   g_settings.blindS, GlanceFactor() * 100.0f,
                   BlindGame::GetEyePos ? "" : ", no GetEyePos: eye height estimated",
                   BlindGame::CanAlertBack() ? "ready" : "unavailable",
                   g_settings.blindTeammates ? "blinded" : "not blinded",
                   g_settings.blindTeammates && g_settings.blindGoggles ? " (wear goggles)" : "");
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
        const bool newExposure = now < exposed.lastLitMs || now - exposed.lastLitMs > exposureGapMs;
        const int appliedRefreshMs = std::max(appliedMs / 2, minIntervalMs);
        const bool inRefresh = strobing && now >= exposed.lastStunMs && now - exposed.lastStunMs < appliedRefreshMs;
        const bool adapted = !strobing && !newExposure;
        game::Vector3 toEyeDirection{toEye.x / distance, toEye.y / distance, toEye.z / distance};
        if (inRefresh || adapted) {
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
        if (!game::GameCommon_HasLineOfSight(&from, &toEyeDirection, kLosFovDeg, enemy, visionBlock, false)) {
            return true;
        }
        exposed.lastLosCheckMs = now;
        exposed.lastLitMs = now;

        void* serverHuman = BlindGame::GetEntityHuman(server, id);
        if (!serverHuman) {
            return true;
        }
        // Panic fire is off for now: PanicFire() below is kept, but not called (and has no setting in the menus).
        const bool shouted = newExposure && RollChance(g_settings.blindShout) &&
                             PlayVoice(kBlindCries, static_cast<int>(std::size(kBlindCries)), exposed, now, id);
        BlindGame::CmdStun(serverHuman, appliedMs);
        if (BlindGame::CmdPinned) {
            BlindGame::CmdPinned(serverHuman); // pinned-down state on top of the stun
        }
        exposed.lastStunMs = now;
        if (glance) {
            ++g_glanceUsed;
        }
        // One line per new exposure: strobe refreshes would otherwise log repeatedly for the same target.
        if (newExposure) {
            game::api->Log("blind: trooper %u stunned %s %u for %.2f s (%.1f m, %s; eye offset %.2f m, %s%s%s)",
                           game::Entity_Common_m_id(human), isEnemy ? "enemy" : "teammate", id,
                           appliedMs / 1000.0f, distance, strobing ? "strobe" : "steady",
                           std::sqrt(std::max(lateral2, 0.0f)), glance ? "glance" : "eye",
                           shouted ? ", shouted" : "", BlindGame::CmdPinned ? ", pinned" : "");
        }
        return true;
    });
}