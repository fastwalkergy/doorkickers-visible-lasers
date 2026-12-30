#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "dk2ml.hpp"

// --- settings (Plugin.cpp) ---
struct ColorPreset {
    const char* name;
    int red, green, blue;
};

constexpr int kColorPresetCount = 11;
constexpr int kRedColor = 0;
constexpr int kGreenColor = 1;
constexpr int kWhiteColor = 8;
constexpr int kCustomColor = kColorPresetCount - 1;
extern const ColorPreset kColorPresets[kColorPresetCount];

struct LaserStyle {
    int color = kRedColor;
    int red = 255, green = 0, blue = 0; // used when color is Custom
    float thickness = 1.0f;
    float strength = 1.0f; // beam alpha multiplier
    float dotBrightness = 1.0f;
    float dotSize = 1.0f;
    bool on = true; // per mission, not saved
};

struct LightStyle {
    int color = kWhiteColor;
    int red = 255, green = 255, blue = 255; // used when color is Custom
    float brightness = 2.0f; // colorMultiplier
    float rangeM = 10.0f;
    float widthDeg = 50.0f; // full cone angle
    float flicker = 1.0f;   // brightness variation multiplier, 0 = constant
    bool glow = true;
    float glowSize = 0.4f;
    float glowAngleDeg = 65.0f; // max camera angle off the beam; 180: no limit
    bool cone = true;
    float coneLengthM = 1.5f;
    float coneStrength = 0.6f;
    bool on = true; // per mission, not saved
};

struct Range {
    float min, max;
};

constexpr Range kThicknessRange{0.25f, 5.0f};
constexpr Range kStrengthRange{0.25f, 4.0f};
constexpr Range kDotRange{0.0f, 4.0f};
constexpr Range kDotSizeRange{0.25f, 5.0f};
constexpr Range kHeightRange{-20.0f, 20.0f}; // cm, up positive
constexpr Range kBackRange{0.0f, 50.0f};   // cm
constexpr Range kSideRange{-10.0f, 10.0f}; // cm, right positive
constexpr Range kBrightnessRange{0.25f, 8.0f};
constexpr Range kLightRange{2.0f, 25.0f};   // m
constexpr Range kWidthRange{10.0f, 120.0f}; // degrees
constexpr Range kFlickerRange{0.0f, 3.0f};
constexpr Range kGlowSizeRange{0.25f, 4.0f};
constexpr Range kGlowAngleRange{20.0f, 180.0f}; // degrees
constexpr Range kConeLengthRange{0.5f, 10.0f}; // m
constexpr Range kConeStrengthRange{0.1f, 2.0f};
constexpr Range kHoldRange{0.25f, 5.0f};    // s
constexpr Range kStrobeRange{2.0f, 15.0f};  // Hz
constexpr Range kSettleRange{0.0f, 2.0f};   // s
constexpr Range kBlindRange{0.0f, 5.0f};    // s
constexpr Range kPanicRange{0.0f, 100.0f};  // %
constexpr Range kGlanceMaxRange{0.0f, 8.0f}; // targets per glance window; 0 = no limit
constexpr Range kShoutRange{0.0f, 100.0f};  // %
constexpr Range kAiSurrenderRange{0.0f, 100.0f}; // %
constexpr Range kBlindStackRange{0.0f, 100.0f};  // % extra per extra light
constexpr Range kGlancePctRange{0.0f, 100.0f};   // % of the eye-hit time
constexpr Range kEyeRadiusRange{0.05f, 1.0f};    // m
constexpr Range kFaceConeRange{10.0f, 180.0f};   // degrees
constexpr Range kSteadyGapRange{0.1f, 5.0f};     // s
constexpr Range kFalloffNearRange{0.0f, 25.0f};  // m
constexpr Range kFalloffFarRange{0.0f, 100.0f};  // %
constexpr Range kPanicDistRange{1.0f, 30.0f};    // m
constexpr Range kEyeHeightRange{1.2f, 2.0f};      // m
constexpr Range kBodyHeightRange{0.2f, 2.0f};     // m
constexpr Range kMinIntervalRange{0.05f, 2.0f};   // s
constexpr Range kGlanceWindowRange{0.05f, 2.0f};  // s

// IR lasers show only in the NVG view, visible ones only outside it, the light in both.
enum Kind { kVisibleLaser, kIrLaser, kLight, kBehaviors, kKindCount };

enum BehaviorMode { kBehaviorStrobe, kBehaviorSteady, kBehaviorModeCount };

extern const char* const kBehaviorModeNames[kBehaviorModeCount];

// Strobe or hold on the laser/light while engaging (Engagement.cpp). One set per view.
struct Behaviors {
    bool onLaser = false;
    bool onLight = false;
    int mode = kBehaviorStrobe;
    bool onlyIfOn = false;     // only lasers/lights already switched on
    bool engageOnAim = true;   // also from aiming at a seen enemy, not only shots
    float aimSettleS = 0.3f;   // aim held this long
    float holdS = 1.5f;        // after the last shot or sighting
    float strobeHz = 6.0f;
};

struct Settings {
    bool visibleAtStart = false;
    int toggleKey = 'K'; // virtual-key code, 0 = unbound
    bool perUnitLasers = true; // also the lights
    float heightCm = 4.0f;
    float backCm = 11.4f;
    float sideCm = 1.0f;
    LaserStyle visible{kRedColor, 255, 0, 0, 1.0f, 2.0f, 1.0f};
    LaserStyle nvg{kGreenColor, 0, 255, 0, 1.0f, 1.0f, 1.0f};
    bool lightAtStart = false;
    bool irLaserAtStart = true;
    int lightToggleKey = 'J';
    bool lightShadows = true;
    float lightHeightCm = 1.0f; // default light position
    float lightBackCm = 4.0f;
    float lightSideCm = 3.5f;
    LightStyle light;
    float blindS = 1.5f;     // seconds an enemy the light shines on stays stunned; 0 = off
    float blindPanic = 60.0f; // % chance a blinded enemy with a gun fires wildly in a random direction instead of stunned
    int blindGlanceMax = 2;   // most targets dazzled by a glance (strobe in view, off the eyes) per 300 ms; 0 = no limit
    bool blindTeammates = false; // also blind the player's own troopers; off: enemies only, like the flashbang
    bool blindGoggles = true; // teammates wear goggles: they ignore glances and take half the time from an eye hit
    bool blindBackAlert = true; // a light on a turned back alerts the enemy (it investigates the light)
    float blindShout = 25.0f; // % chance a newly dazzled human plays a shout
    float blindBackShout = 45.0f; // % chance an enemy newly alerted by its lit back plays a shout
    float blindAiSurrenderPct = 2.0f; // % chance a regular enemy blinded on a new exposure surrenders (HVT always does)
    float blindStackPct = 50.0f;     // % extra blind time per extra light on the same target; 0 = off, total capped at 3x
    float blindGlancePct = 50.0f;    // glance (strobe in view, beam off the eyes) time, % of an eye hit's blind
    float blindEyeRadiusM = 0.3f;    // the beam passes within this of the eye point = eye hit
    float blindFaceConeDeg = 60.0f;  // the human must look within this angle of the light; a turned back isn't blinded
    float blindSteadyGapS = 0.5f;    // a steady light on a face this long is one exposure (one dazzle)
    float blindFalloffNearM = 2.0f;  // full blind within this distance from the light
    float blindFalloffFarPct = 40.0f; // % of the blind left at the light's range edge
    float blindPanicMinM = 4.0f;     // panic wild fire: target distance from the enemy, min / max
    float blindPanicMaxM = 12.0f;
    float blindEyeHeightM = 1.8f;    // fallback eye height above the origin when the game's eye position is missing
    float blindBodyHeightM = 1.0f;   // body point height above the origin the light cone has to cover for a glance
    float blindMinIntervalS = 0.2f;  // minimum time between re-dazzles of the same human (strobe)
    float blindGlanceWindowS = 0.3f; // glance budget window: Glance targets per flash counts per this many seconds
    Behaviors visibleBehaviors{false, true, kBehaviorStrobe, false, true, 0.15f, 1.0f, 5.0f}; // without night vision
    Behaviors nvgBehaviors{true, false, kBehaviorSteady, false, true, 0.15f, 0.75f};          // with night vision
    bool behaviorsAtStart = false;
    bool behaviorsOn = true;       // per mission, not saved
};

extern Settings g_settings;

constexpr Kind MakeKind(bool light, bool ir)
{
    return light ? kLight : ir ? kIrLaser : kVisibleLaser;
}

constexpr bool IsIr(Kind kind)
{
    return kind == kIrLaser;
}

constexpr bool IsLight(Kind kind)
{
    return kind == kLight;
}

void Settings_Save();
void Settings_SaveSoon();         // debounced
void Settings_SaveNow();          // flushes a pending SaveSoon
bool& Settings_On(Kind kind);     // global switch
bool Settings_AtStart(Kind kind);
Behaviors& Settings_Behaviors(bool nvgView);
uint32_t StyleRgb(const LaserStyle& style); // 0x00BBGGRR, Vertex3D::color's byte order
uint32_t StyleRgb(const LightStyle& style);
int GenericModifier(int vk); // left/right Shift, Ctrl, Alt to the generic key
std::string Utf8(std::wstring_view text);

// --- lasers/Lasers.cpp ---
bool Lasers_Init(const DK2ML_API* api);

// --- lasers/Lights.cpp ---
namespace game {
struct Vector3;
}

bool Lights_Init(const DK2ML_API* api);
// reachM: distance to the wall along the beam; strobing: the Engagement behavior's strobe is showing the light
void Lights_Show(void* human, const LightStyle& style, const game::Vector3& from, const game::Vector3& forward,
                 float reachM, bool strobing);
void Lights_Hide(void* human);
void Lights_Remove(void* human); // trooper dead or deleted
void Lights_MissionStart();
void Lights_PlaySwitchSound(); // the weapon light's toggle click (a one-shot runtime SoundEmitter)
void Lights_AutoStrobe(void* human, bool strobing); // engagement strobe on/off transition click

// --- gameplay/Blind.cpp ---
// Enemies facing the light's cone (and in its line of sight) get the game's own stun state, as from a flashbang.
// Steady light: one dazzle per exposure. Engagement behavior's strobe: re-dazzles while it shines on the face.
void Blind_Update(void* human, const game::Vector3& from, const game::Vector3& aim, const LightStyle& style,
                  bool strobing);
void Blind_Forget(void* human); // entity deleted: drop its exposure timestamps
void Blind_MissionStart();
void Blind_SoundTick(); // per frame: stops a voice emitter once its speaker dies
void Blind_LogStatus(); // init: logs whether the server names resolved

// --- lasers/Engagement.cpp ---
bool Engagement_Init(const DK2ML_API* api);
bool Engagement_Active(void* human, const Behaviors& behaviors); // fired, or aimed at a seen enemy, within holdS
bool Engagement_StrobeOn(void* human, float strobeHz); // the strobe's phase, offset per trooper
void Engagement_Forget(void* human);
void Engagement_MissionStart();

// --- lasers/Units.cpp ---
Kind Units_KindInView(bool light); // the light, or the IR laser in the NVG view, else the visible one
bool Units_On(void* human, Kind kind); // always true while perUnitLasers is off
bool Units_OnId(uint32_t id, Kind kind);
void* Units_Human(uint32_t id); // or null
void Units_Toggle(uint32_t id, Kind kind);
bool Units_ToggleSelected(bool light); // the kind in view; true if a trooper was toggled
bool Units_ToggleAll(bool light);      // the kind in view, all the local player's troopers; true if any
void Units_SetAll(Kind kind, bool on); // also troopers that appear later
bool Units_AnyOn(Kind kind);           // any of the local player's troopers
void Units_SetPerUnit(bool perUnit); // sets Settings::perUnitLasers, carrying the on/off state over
void Units_Clear();                  // on MAP_LOADED
// The recording kept in replay files (init). False: the loader is older than API 3, replays use the start settings.
bool Units_AddReplayData(const DK2ML_API* api);

// --- lasers/Guns.cpp ---
struct GunOffset {
    float heightCm, backCm, sideCm;
};

using GunTable = std::map<std::string, GunOffset, std::less<>>;
using GunLaserTable = std::map<std::string, bool, std::less<>>; // also the lights

const char* Guns_Name(void* human); // or null
bool Guns_IsFirearm(void* human);
bool Guns_StockLaser(void* human); // the game's hasLaser
bool Guns_HasLaser(void* human); // with this gun's override
void Guns_SetLaser(std::string_view name, bool on);
void Guns_RemoveLaser(std::string_view name);
const GunLaserTable& Guns_Lasers();
bool Guns_HasLight(void* human); // override, else Guns_HasLaser
void Guns_SetLight(std::string_view name, bool on);
void Guns_RemoveLight(std::string_view name);
const GunLaserTable& Guns_Lights();
GunOffset Guns_Offset(void* human);
GunOffset* Guns_Find(std::string_view name);
void Guns_Set(std::string_view name, GunOffset offset);
void Guns_Remove(std::string_view name);
const GunTable& Guns_All();
GunOffset Guns_LightOffset(void* human); // this gun's, else the Settings one
GunOffset* Guns_FindLightOffset(std::string_view name);
void Guns_SetLightOffset(std::string_view name, GunOffset offset);
void Guns_RemoveLightOffset(std::string_view name);
const GunTable& Guns_LightOffsets();
void Guns_Load(const std::wstring& file);
void Guns_Save(const std::wstring& file);

// --- ui ---
bool UnitButton_Init(const DK2ML_API* api);
void MenuButton_Register(const DK2ML_API* api);
void Window_Toggle();
bool Window_IsRebinding();
bool Window_WantsInput();
bool Window_ImGuiWantsKeyboard(); // any ImGui window
void Window_Draw(); // every frame
