// Internal interface shared by the blind feature modules (Blind.cpp, BlindVoice.cpp, BlindSurrender.cpp,
// BlindAlertBack.cpp, BlindPanic.cpp). Public entry points stay in Lasers.h.
#pragma once

#include <cstdint>
#include <random>
#include <unordered_map>

#include "Lasers.h"

constexpr float kPi = 3.14159265f;
constexpr int kMinStunMs = 150;      // CmdStun does something else for durations <= 150
constexpr float kLosFovDeg = 120.0f; // HasLineOfSight also tests the angle: wide, the cone is tested here

struct Exposed {
    int lastLitMs = -1000000;      // last frame the light was on the enemy's face
    int lastStunMs = -1000000;     // last CmdStun / panic fire call
    int lastLosCheckMs = -1000000; // last frame LOS was confirmed while already exposed
    int lastBackMs = -1000000;     // last frame the light was on the enemy's back
    int lastVoiceMs = -1000000;    // last time this enemy played a shout or cry
    int lastStackLogMs = -1000000; // last time extra-light stacking was logged
    struct LightHit {
        uint32_t trooperId = 0;
        int ms = -1000000;
    };
    LightHit lights[4]; // lights currently dazzling this human (same-frame sources, for stacking)
};

// Shared state, owned by Blind.cpp.
extern std::unordered_map<uint32_t, Exposed> g_exposed; // by enemy entity id, client game time
std::mt19937& BlindRng();
bool BlindRollChance(float percent);
bool BlindInCooldown(int now, int lastMs, int cooldownMs);

// --- BlindVoice.cpp ---
enum class BlindVoicePool { Cries, BackShouts };
bool Blind_PlayVoice(BlindVoicePool pool, Exposed& exposed, int now, uint32_t sourceId);
void BlindVoice_MissionStart();

// --- BlindAlertBack.cpp ---
void Blind_AlertBack(void* server, void* trooper, void* enemy, const game::Vector3& from,
                     const game::Vector3& direction, float halfWidthCos, float range, bool eyeHit, int now);

// --- BlindSurrender.cpp ---
void Blind_SurrenderAfterDazzle(void* enemy, void* serverHuman, uint32_t id, bool newExposure);
