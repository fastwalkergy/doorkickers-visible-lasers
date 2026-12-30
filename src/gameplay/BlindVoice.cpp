// Light blind voice lines: one-shot SoundEmitters from mod/entities/dk2ml_vlasers.xml (blind cries and back-alert
// shouts). Only the latest emitter of each clip is kept; if it is still alive on the next play it is flagged for
// deletion, so emitters don't pile up. The emitter is stopped when its speaker dies.
#include <algorithm>
#include <cstdint>
#include <iterator>

#include "BlindInternal.h"
#include "Lasers.h"
#include "game/Game.h"

namespace {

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

constexpr int kVoiceGlobalCooldownMs = 2500; // at most one blind cry / back-alert shout across all enemies
constexpr int kVoiceHumanCooldownMs = 8000;  // and at most one per enemy
int g_lastVoiceMs = -1000000;
SoundTemplate g_lastVoiceTemplate = kSoundCount; // never matches a template

// Sound clips: one-shot runtime SoundEmitters from the mod's entity XML, one slot per clip.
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
    if (count <= 0 || BlindInCooldown(now, g_lastVoiceMs, kVoiceGlobalCooldownMs) ||
        BlindInCooldown(now, exposed.lastVoiceMs, kVoiceHumanCooldownMs)) {
        return false;
    }
    int index = static_cast<int>(BlindRng()() % count);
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

} // namespace

bool Blind_PlayVoice(BlindVoicePool pool, Exposed& exposed, int now, uint32_t sourceId)
{
    switch (pool) {
    case BlindVoicePool::Cries:
        return PlayVoice(kBlindCries, static_cast<int>(std::size(kBlindCries)), exposed, now, sourceId);
    case BlindVoicePool::BackShouts:
        return PlayVoice(kBackShouts, static_cast<int>(std::size(kBackShouts)), exposed, now, sourceId);
    }
    return false;
}

void BlindVoice_MissionStart()
{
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
