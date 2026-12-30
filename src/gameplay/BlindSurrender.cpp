// Surrender on dazzle: an arrest target (HVT, Human_Template::isVIP) gives up right after being dazzled so it stops
// fighting/fleeing and the vanilla arrest order accepts it; regular enemies do so rarely (blindAiSurrenderPct).
#include <cstdint>

#include "BlindGame.h"
#include "BlindInternal.h"
#include "Lasers.h"
#include "game/Game.h"

namespace {

// HVT / arrest objective (Human_Template::isVIP). Callers check BlindGame::CanSurrender() first.
bool IsArrestTarget(void* human)
{
    void* tmpl = game::Entity_Common_m_pTemplate(human);
    return tmpl && BlindGame::Human_Template_isVIP(tmpl);
}

// Ends the target's current state (the caller's CmdStun already cancelled its queued commands) and makes it
// surrendered, ready for the vanilla arrest order. Skipped when already surrendered or arrested.
bool SurrenderTarget(void* serverHuman, void* clientHuman, uint32_t id, bool arrestTarget)
{
    if (BlindGame::Human_m_isArrested(serverHuman) || BlindGame::Human_m_isSurrendered(serverHuman)) {
        return false;
    }
    BlindGame::CmdQueueSurrender(serverHuman, true);
    BlindGame::Human_m_isSurrendered(serverHuman) = true;
    // Mirror the client flag at once so the surrender animation/state applies this frame; the game syncs the same
    // value from the server anyway.
    game::Human_Client_m_isSurrendered(clientHuman) = true;
    game::api->Log("blind: %s %u surrendered", arrestTarget ? "arrest target" : "enemy", id);
    return true;
}

} // namespace

void Blind_SurrenderAfterDazzle(void* enemy, void* serverHuman, uint32_t id, bool newExposure)
{
    if (!BlindGame::CanSurrender()) {
        return;
    }
    if (IsArrestTarget(enemy)) {
        SurrenderTarget(serverHuman, enemy, id, true); // arrest targets always give up after a dazzle
    } else if (newExposure && BlindRollChance(g_settings.blindAiSurrenderPct)) {
        SurrenderTarget(serverHuman, enemy, id, false); // regular AI: rare, rolled once per new exposure
    }
}
