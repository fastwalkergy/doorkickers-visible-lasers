// All the game internals the blind feature touches, in one class. Every binding is resolved by name from the game's
// PDB at load (dk2ml: no address, no fixed offset in here). A name missing from a new game build is logged once by
// ResolveAll, the matching Can...() goes false, and only that part of the feature is skipped: the mod and the other
// parts keep working. The shared names (Equipment_Template::type, Human_Client::m_pEquippedItem, ...) stay in
// game\Game.cpp.
#pragma once

#include <cstdint>

#include "dk2ml.hpp"
#include "game/Game.h"

struct FirearmShoot; // defined in BlindPanic.cpp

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

    // Surrender: Human_Server::CmdQueueSurrender(bool) and the surrender state fields. An arrest target (HVT,
    // Human_Template::isVIP) is made to surrender right after a dazzle so it stops fighting/fleeing and the vanilla
    // arrest order accepts it (ActionArrest requires m_isSurrendered and !m_isControlable; m_isArrested is untouched).
    static inline dk2ml::Fn<void(void*, bool)> CmdQueueSurrender{
        "?CmdQueueSurrender@Human_Server@@QEAAX_N@Z", dk2ml::Optional};
    static inline dk2ml::Field<bool> Human_m_isSurrendered{"Human_Server", "m_isSurrendered", dk2ml::Optional};
    static inline dk2ml::Field<bool> Human_m_isArrested{"Human_Server", "m_isArrested", dk2ml::Optional};
    static inline dk2ml::Field<bool> Human_Template_isVIP{"Human_Template", "isVIP", dk2ml::Optional};

    static bool CanStun() { return CmdStun && g_pGameServer && GetEntityHuman; }
    static bool CanPanicFire()
    {
        return FirearmFire && Human_m_pEquippedItem.Resolved() && Equipment_m_pTemplate.Resolved() &&
               Equipment_m_state.Resolved() && Equipment_m_quantity.Resolved();
    }
    static bool CanAlertBack() { return BrainAddEvent && Human_m_pBrain.Resolved(); }
    static bool CanSurrender()
    {
        return CmdQueueSurrender && Human_m_isSurrendered.Resolved() && Human_m_isArrested.Resolved() &&
               Human_Template_isVIP.Resolved();
    }
};
