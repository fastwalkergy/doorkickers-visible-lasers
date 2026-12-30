// Back alert: a light covering an enemy's turned back feeds the enemy the same event a loud gunshot gives
// (Normal Guy: becomeAlerted + investigate), aimed at the light, once per exposure.
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "BlindGame.h"
#include "BlindInternal.h"
#include "Lasers.h"
#include "game/Game.h"

namespace {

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

constexpr int kEventHearCombat = 10; // AI::eEventType, the one a loud gunshot emits
constexpr int kEventEquip = 7;       // AI::eEventSubtype::ST_EQUIPMENT

} // namespace

void Blind_AlertBack(void* server, void* trooper, void* enemy, const game::Vector3& from,
                     const game::Vector3& direction, float halfWidthCos, float range, bool eyeHit, int now)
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
    const bool shouted = BlindRollChance(g_settings.blindBackShout) &&
                         Blind_PlayVoice(BlindVoicePool::BackShouts, exposed, now, id);
    game::api->Log("blind: enemy %u alerted from behind by trooper %u%s", id, event.emitterId,
                   shouted ? ", shouted" : "");
}
