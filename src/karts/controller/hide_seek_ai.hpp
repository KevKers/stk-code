//
//  SuperTuxKart - a fun racing game with go-kart
//  Hide and Seek AI controller (logic-based, DriveGraph + raycast perception)
//  GPLv3-or-later

#ifndef HEADER_HIDE_SEEK_AI_HPP
#define HEADER_HIDE_SEEK_AI_HPP

#include "karts/controller/ai_base_controller.hpp"
#include "items/item.hpp"
#include "utils/vec3.hpp"

class HideAndSeekWorld;

/**
 * Custom logic-based AI controller for Hide and Seek mode on normal race tracks.
 * Unlike BattleAI and SoccerAI (which depend on ArenaGraph navmeshes), HideSeekAI
 * operates directly on DriveGraph + track raycasts and runs distinct role-based
 * state machines for Hiders (Red team) and Seekers (Blue team).
 */
class HideSeekAI : public AIBaseController
{
public:
    enum HiderState
    {
        HS_HIDER_SEEK_SPOT = 0,
        HS_HIDER_HIDDEN,
        HS_HIDER_FLEE,
        HS_HIDER_REHIDE
    };

    enum SeekerState
    {
        HS_SEEKER_WAIT = 0,
        HS_SEEKER_PATROL,
        HS_SEEKER_INVESTIGATE,
        HS_SEEKER_CHASE
    };

    HideSeekAI(AbstractKart* kart);
    virtual ~HideSeekAI() {}

    virtual void reset() OVERRIDE;
    virtual void update(int ticks) OVERRIDE;
    virtual void crashed(const Material* m) OVERRIDE;
    virtual void crashed(const AbstractKart* k) OVERRIDE;
    virtual void newLap(int lap) OVERRIDE {}
    virtual bool saveState(BareNetworkString* buffer) const OVERRIDE;
    virtual void rewindTo(BareNetworkString* buffer) OVERRIDE;

protected:
    virtual bool canSkid(float steer_fraction) OVERRIDE;

private:
    HideAndSeekWorld* m_hs_world;

    // Navigation & stuck recovery
    int   m_track_node;
    int   m_stuck_ticks;
    int   m_recover_reverse_ticks;
    int   m_recover_count;
    float m_recover_steer_dir;
    bool  m_patrol_forward;
    int   m_branch_seed;

    // Difficulty-derived tuning parameters
    float m_seeker_sight_range;
    float m_seeker_fov_cos;
    float m_seeker_close_range;
    float m_seeker_hint_cooldown_sec;
    float m_hider_threat_range;
    float m_seeker_fire_cone_slope;

    // Hider state
    HiderState m_hider_state;
    int        m_hide_target_node;
    Vec3       m_hide_target_pos;
    float      m_hide_lateral_sign;
    int        m_hide_start_ticks;
    int        m_last_threat_ticks;
    bool       m_has_hide_spot;

    // Seeker state
    SeekerState m_seeker_state;
    int         m_target_hider_id;
    Vec3        m_last_seen_pos;
    int         m_last_seen_ticks;
    int         m_investigate_start_ticks;
    int         m_next_ai_hint_tick;
    int         m_fire_pulse_cooldown_ticks;
    float       m_patrol_lane_phase;

    // Difficulty / role helpers
    void initDifficultyParams();
    void updateTrackNode();
    void stopKart();

    // Role updates
    void updateHider(int ticks);
    void updateSeeker(int ticks);

    // Hider helpers
    void pickHidingSpot(bool avoid_seekers);
    int  findThreateningSeeker(float range, bool require_los, float* out_dist) const;
    void useHiderItemIfHelpful(int nearest_seeker_id, float nearest_seeker_dist);

    // Seeker helpers
    int  detectBestVisibleHider(float* out_dist) const;
    bool canSeeKart(int target_id, float max_range, float fov_cos, float close_range,
                    float* out_dist) const;
    void updateSeekerHintPing(int now_ticks);

    // Movement & perception
    bool handleStuckRecovery(int ticks, bool want_move);
    void driveAlongGraph(bool forward, float lateral_offset_ratio, float target_speed_ratio,
                         bool allow_nitro, bool seek_bonus_box, bool seek_nitro);
    void steerWithObstacleAvoidance(const Vec3& target_pos, float accel, bool allow_nitro,
                                    float dt);
    bool findNearbyItem(bool want_bonus_box, bool want_nitro, float max_dist,
                        Vec3* out_pos) const;
    int  advanceNode(int node, int steps, bool forward) const;
    float raycastClearance(const Vec3& origin, const Vec3& dir, float max_dist) const;
    bool isTargetBehind(int target_id) const;
    void resetTransientControls();
};

#endif // HEADER_HIDE_SEEK_AI_HPP
