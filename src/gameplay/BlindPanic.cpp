// Panic fire is switched off for now (no setting, nothing calls these): kept so it can be turned back on by
// calling PanicFire() from Blind_Update and restoring the menu options.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

#include "BlindGame.h"
#include "BlindInternal.h"
#include "Lasers.h"
#include "game/Game.h"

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

namespace {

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
    const float a = angle(BlindRng());
    const float d = distance(BlindRng());
    game::Vector3 point{origin.x + std::cos(a) * d, origin.y + height(BlindRng()), origin.z + std::sin(a) * d};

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

} // namespace
