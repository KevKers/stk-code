//  SuperTuxKart - a fun racing game with go-kart
//  Hide and Seek mode (Fully Implemented)
//  GPLv3-or-later

#ifndef HIDE_SEEK_WORLD_HPP
#define HIDE_SEEK_WORLD_HPP

#include "modes/world_with_rank.hpp"
#include "states_screens/race_gui_base.hpp"
#include "network/protocols/lobby_protocol.hpp"
#include "network/protocols/server_lobby.hpp"
#include "network/server_config.hpp"
#include "config/stk_config.hpp"
#include "irrString.h"

#include <vector>
#include <string>
#include <unordered_map>

class NetworkString;
class AbstractKart;
class BareNetworkString;
class STKPeer;

class HideAndSeekWorld : public WorldWithRank
{
public:
    enum PhaseHS { PHASE_HIDE = 0, PHASE_SEEK = 1 };

    HideAndSeekWorld();
    virtual ~HideAndSeekWorld();

    // World overrides
    virtual void init() OVERRIDE;
    virtual void reset(bool restart = false) OVERRIDE;
    virtual bool isRaceOver() OVERRIDE;
    virtual bool raceHasLaps() OVERRIDE { return false; }
    virtual void update(int ticks) OVERRIDE;
    virtual void getKartsDisplayInfo(
        std::vector<RaceGUIBase::KartIconDisplayInfo>* info) OVERRIDE;

    virtual const std::string& getIdent() const OVERRIDE;
    virtual bool useFastMusicNearEnd() const OVERRIDE { return false; }
    virtual bool shouldDrawTimer() const OVERRIDE { return true; }
    virtual bool hasTeam() const OVERRIDE { return true; }
    // Phase 7: allow boxes to exist, seekers will ignore pickups in ItemManager
    virtual bool haveBonusBoxes() OVERRIDE { return true; }

    // Projectile hit hook
    virtual bool kartHit(int kart_id, int hitter = -1) OVERRIDE;

    // Physical contact (bump) tag hook
    bool tagHiderByContact(int kart_id, int hitter);

    // Line-of-sight check between two karts or two points (true if unobstructed)
    bool hasLineOfSight(int from_kart_id, int to_kart_id) const;
    bool hasLineOfSightPoint(const Vec3& from, const Vec3& to) const;

    // Role & phase accessors (used by HideSeekAI)
    PhaseHS getPhase() const { return m_phase; }
    bool isHider(int kart_id) const;
    bool isSeeker(int kart_id) const;
    bool isHiderConfirmed(int kart_id) const;
    bool isHiderFound(int kart_id) const;
    int  getHidePhaseRemainingSeconds() const;
    int  getHintUnlockSeconds() const { return m_hint_unlock_seconds; }
    int  getGameStartTicks() const { return m_game_start_ticks; }

    // Called once race is considered over to set winner flag and go to results
    virtual void enterRaceOverState() OVERRIDE;

    // Command helpers
    bool confirmHiderKart(int kart_id);

    // Hint handling for /hint
    // Returns true when a hint was produced, false with out_message explaining why
    bool handleHintFor(const std::string& seeker_name_utf8,
                       std::string& out_message);

    // Admin helpers for phase 5
    void setHintMaxUsesForRound(int n);

    // Phase 7: gating for seeker firing and cooldown management
    bool shouldAllowSeekerFire(int seeker_world_id);
    void applySeekerRefireCooldown(int seeker_world_id, float seconds);

    // Utility distance helpers
    float getNearestHiderDistanceFrom(int seeker_world_id, int* out_hider_world_id = nullptr) const;

    // Result helpers used by GUI
    bool didSeekersWin() const { return m_race_over_set && m_seekers_win; }
    bool didHidersWin() const { return m_race_over_set && !m_seekers_win; }
    int  getElapsedSeconds() const;
    int  getTotalCapSeconds() const { return m_total_cap_seconds; }

    // Phase 9: lists for result screen
    void getFoundHiders(std::vector<std::pair<irr::core::stringw, float>>& out) const;
    void getRemainingHiders(std::vector<irr::core::stringw>& out) const;

    // Networking support
    virtual void saveCompleteState(BareNetworkString* bns, STKPeer* peer) OVERRIDE;
    virtual void restoreCompleteState(const BareNetworkString& b) OVERRIDE;
    virtual std::pair<uint32_t, uint32_t> getGameStartedProgress() const OVERRIDE;
    virtual void addReservedKart(int kart_id) OVERRIDE;
    virtual void terminateRace() OVERRIDE;
    virtual void countdownReachedZero() OVERRIDE;

protected:
    virtual void setAITeam() OVERRIDE;

private:
    // Phase/time
    PhaseHS m_phase;
    int     m_phase_start_ticks;
    int     m_game_start_ticks;

    // Per-mode config snapshot
    int     m_hide_phase_seconds_current; // snapshot for this round
    int     m_total_cap_seconds;
    int     m_saved_prev_hide_time; // to restore one-shot admin change

    // Roles and state
    std::vector<bool> m_is_hider;          // by world kart id
    std::vector<bool> m_is_seeker;         // by world kart id
    std::vector<bool> m_hider_confirmed;   // during hide phase

    // Pending eliminations (kart id -> ticks when to eliminate)
    std::unordered_map<int,int> m_pending_elim_ticks;

    // Helpers
    void determineRoles();
    void transitionToSeek();
    void freezeKart(AbstractKart* k);
    void giveSeekerLoadout();
    bool allHidersConfirmed() const;
    bool allHidersEliminated() const;
    void broadcastAll(const std::string& msg);

    // Phase 5: Hint management per seeker
    // uses left and next tick when hint can be used again
    std::unordered_map<int,int> m_hint_uses_left;   // seeker_world_id -> remaining uses
    std::unordered_map<int,int> m_hint_next_tick;   // seeker_world_id -> next allowed tick for /hint
    int m_hint_max_uses_this_round;                 // default from ServerConfig, adjustable with /poweruphint

    // Phase 5: unlock time (seconds from game start) when /hint becomes available
    int m_hint_unlock_seconds;

    // Phase 7: Seeker refire cooldown management (ticks)
    std::unordered_map<int,int> m_fire_cooldown_next_tick; // seeker_world_id -> next allowed fire tick for refund cooldown

    // Phase 9: winner info
    bool m_seekers_win;
    bool m_race_over_set;

    // Phase 9: found time per hider (-1 if not found), in seconds
    std::vector<float> m_hider_found_time_sec;
};

#endif // HIDE_SEEK_WORLD_HPP