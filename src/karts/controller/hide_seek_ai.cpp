//
//  SuperTuxKart - a fun racing game with go-kart
//  Hide and Seek AI controller (logic-based, DriveGraph + raycast perception)
//  GPLv3-or-later

#include "karts/controller/hide_seek_ai.hpp"

#include "config/stk_config.hpp"
#include "items/item_manager.hpp"
#include "items/powerup.hpp"
#include "items/powerup_manager.hpp"
#include "karts/abstract_kart.hpp"
#include "karts/controller/kart_control.hpp"
#include "modes/hide_seek_world.hpp"
#include "modes/world.hpp"
#include "network/network_string.hpp"
#include "network/server_config.hpp"
#include "physics/triangle_mesh.hpp"
#include "race/race_manager.hpp"
#include "tracks/drive_graph.hpp"
#include "tracks/drive_node.hpp"
#include "tracks/track.hpp"
#include "utils/constants.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

HideSeekAI::HideSeekAI(AbstractKart* kart)
          : AIBaseController(kart)
{
    m_hs_world = dynamic_cast<HideAndSeekWorld*>(World::getWorld());
    m_track = Track::getCurrentTrack();

    const int wid = m_kart->getWorldKartId();
    m_patrol_forward = (wid % 2 == 0);
    m_branch_seed = wid * 31 + 7;
    m_hide_lateral_sign = (wid % 2 == 0) ? 1.0f : -1.0f;

    initDifficultyParams();
    reset();

    Controller::setControllerName("HideSeekAI");
}   // HideSeekAI

//-----------------------------------------------------------------------------
void HideSeekAI::initDifficultyParams()
{
    switch (RaceManager::get()->getDifficulty())
    {
        case RaceManager::DIFFICULTY_EASY:
            m_seeker_sight_range       = 35.0f;
            m_seeker_fov_cos           = cosf(55.0f * DEGREE_TO_RAD);
            m_seeker_close_range       = 10.0f;
            m_seeker_hint_cooldown_sec = 28.0f;
            m_hider_threat_range       = 22.0f;
            m_seeker_fire_cone_slope   = 0.30f;
            break;
        case RaceManager::DIFFICULTY_MEDIUM:
            m_seeker_sight_range       = 50.0f;
            m_seeker_fov_cos           = cosf(70.0f * DEGREE_TO_RAD);
            m_seeker_close_range       = 12.0f;
            m_seeker_hint_cooldown_sec = 22.0f;
            m_hider_threat_range       = 30.0f;
            m_seeker_fire_cone_slope   = 0.40f;
            break;
        case RaceManager::DIFFICULTY_HARD:
            m_seeker_sight_range       = 65.0f;
            m_seeker_fov_cos           = cosf(85.0f * DEGREE_TO_RAD);
            m_seeker_close_range       = 15.0f;
            m_seeker_hint_cooldown_sec = 17.0f;
            m_hider_threat_range       = 38.0f;
            m_seeker_fire_cone_slope   = 0.50f;
            break;
        case RaceManager::DIFFICULTY_BEST:
        default:
            m_seeker_sight_range       = 85.0f;
            m_seeker_fov_cos           = cosf(110.0f * DEGREE_TO_RAD);
            m_seeker_close_range       = 20.0f;
            m_seeker_hint_cooldown_sec = 12.0f;
            m_hider_threat_range       = 45.0f;
            m_seeker_fire_cone_slope   = 0.60f;
            break;
    }
}   // initDifficultyParams

//-----------------------------------------------------------------------------
void HideSeekAI::reset()
{
    AIBaseController::reset();

    m_track_node = Graph::UNKNOWN_SECTOR;
    m_stuck_ticks = 0;
    m_recover_reverse_ticks = 0;
    m_recover_count = 0;
    m_recover_steer_dir = (m_kart->getWorldKartId() % 2 == 0) ? 1.0f : -1.0f;

    m_hider_state = HS_HIDER_SEEK_SPOT;
    m_hide_target_node = Graph::UNKNOWN_SECTOR;
    m_hide_target_pos = m_kart->getXYZ();
    m_hide_start_ticks = -1;
    m_last_threat_ticks = -10000;
    m_has_hide_spot = false;

    m_seeker_state = HS_SEEKER_WAIT;
    m_target_hider_id = -1;
    m_last_seen_pos = m_kart->getXYZ();
    m_last_seen_ticks = -10000;
    m_investigate_start_ticks = -10000;
    m_next_ai_hint_tick = 0;
    m_fire_pulse_cooldown_ticks = 0;
    m_patrol_lane_phase = (float)m_kart->getWorldKartId() * 1.7f;

    updateTrackNode();
}   // reset

//-----------------------------------------------------------------------------
bool HideSeekAI::canSkid(float steer_fraction)
{
    return fabsf(steer_fraction) > 0.90f && m_kart->getSpeed() > 14.0f;
}   // canSkid

//-----------------------------------------------------------------------------
void HideSeekAI::crashed(const Material* m)
{
    AIBaseController::crashed(m);
}   // crashed

//-----------------------------------------------------------------------------
void HideSeekAI::crashed(const AbstractKart* k)
{
    AIBaseController::crashed(k);
}   // crashed

//-----------------------------------------------------------------------------
bool HideSeekAI::saveState(BareNetworkString* buffer) const
{
    if (!AIBaseController::saveState(buffer))
        return false;
    buffer->addUInt8((uint8_t)m_hider_state);
    buffer->addUInt8((uint8_t)m_seeker_state);
    buffer->addUInt32((uint32_t)m_track_node);
    buffer->addUInt32((uint32_t)m_target_hider_id);
    buffer->addUInt8(m_has_hide_spot ? 1 : 0);
    return true;
}   // saveState

//-----------------------------------------------------------------------------
void HideSeekAI::rewindTo(BareNetworkString* buffer)
{
    AIBaseController::rewindTo(buffer);
    m_hider_state     = (HiderState)buffer->getUInt8();
    m_seeker_state    = (SeekerState)buffer->getUInt8();
    m_track_node      = (int)buffer->getUInt32();
    m_target_hider_id = (int)buffer->getUInt32();
    m_has_hide_spot   = buffer->getUInt8() != 0;
}   // rewindTo

//-----------------------------------------------------------------------------
void HideSeekAI::resetTransientControls()
{
    m_controls->setFire(false);
    m_controls->setLookBack(false);
    m_controls->setRescue(false);
    m_controls->setNitro(false);
}   // resetTransientControls

//-----------------------------------------------------------------------------
void HideSeekAI::stopKart()
{
    m_controls->setAccel(0.0f);
    m_controls->setBrake(m_kart->getSpeed() > 0.35f);
    m_controls->setSteer(0.0f);
    m_controls->setSkidControl(KartControl::SC_NONE);
    m_controls->setNitro(false);
}   // stopKart

//-----------------------------------------------------------------------------
void HideSeekAI::updateTrackNode()
{
    DriveGraph* dg = DriveGraph::get();
    if (!dg || dg->getNumNodes() == 0)
    {
        m_track_node = Graph::UNKNOWN_SECTOR;
        return;
    }

    int prev = m_track_node;
    dg->findRoadSector(m_kart->getXYZ(), &m_track_node);
    if (m_track_node == Graph::UNKNOWN_SECTOR)
    {
        m_track_node = dg->findOutOfRoadSector(m_kart->getXYZ(), prev);
    }
}   // updateTrackNode

//-----------------------------------------------------------------------------
void HideSeekAI::update(int ticks)
{
    AIBaseController::update(ticks);
    resetTransientControls();

    if (m_fire_pulse_cooldown_ticks > 0)
        m_fire_pulse_cooldown_ticks--;

    if (!m_hs_world)
        m_hs_world = dynamic_cast<HideAndSeekWorld*>(World::getWorld());
    if (!m_track)
        m_track = Track::getCurrentTrack();

    if (!m_hs_world || m_kart->isEliminated() || m_hs_world->isStartPhase() ||
        m_hs_world->isRaceOver())
    {
        stopKart();
        return;
    }

    updateTrackNode();

    const int my_id = m_kart->getWorldKartId();
    if (m_hs_world->isHider(my_id))
    {
        updateHider(ticks);
    }
    else if (m_hs_world->isSeeker(my_id))
    {
        updateSeeker(ticks);
    }
    else
    {
        stopKart();
    }
}   // update

//-----------------------------------------------------------------------------
void HideSeekAI::updateHider(int ticks)
{
    const int my_id = m_kart->getWorldKartId();
    const int now = m_hs_world->getTicksSinceStart();
    const HideAndSeekWorld::PhaseHS phase = m_hs_world->getPhase();

    if (m_hide_start_ticks < 0)
        m_hide_start_ticks = now;

    if (m_hs_world->isHiderFound(my_id))
    {
        // Found hiders still try to evade briefly until eliminated
        float threat_dist = 1e9f;
        int threat_id = findThreateningSeeker(m_hider_threat_range * 1.5f, false, &threat_dist);
        useHiderItemIfHelpful(threat_id, threat_dist);
        if (!handleStuckRecovery(ticks, true))
            driveAlongGraph(m_patrol_forward, 0.0f, 1.0f, true, false, true);
        return;
    }

    // ---- Hide Phase ----
    if (phase == HideAndSeekWorld::PHASE_HIDE)
    {
        if (!m_has_hide_spot)
            pickHidingSpot(false);

        if (m_hider_state == HS_HIDER_HIDDEN)
        {
            stopKart();
            if (!m_hs_world->isHiderConfirmed(my_id))
                m_hs_world->confirmHiderKart(my_id);
            return;
        }

        const float dist_to_spot = (m_kart->getXYZ() - m_hide_target_pos).length_2d();
        const int hide_elapsed_sec = (int)stk_config->ticks2Time(now - m_hide_start_ticks);
        const int hide_rem_sec = m_hs_world->getHidePhaseRemainingSeconds();

        if (dist_to_spot < 5.5f || hide_rem_sec <= 12 || hide_elapsed_sec >= 45)
        {
            m_hider_state = HS_HIDER_HIDDEN;
            stopKart();
            if (m_kart->getSpeed() < 1.5f && !m_hs_world->isHiderConfirmed(my_id))
                m_hs_world->confirmHiderKart(my_id);
            return;
        }

        if (handleStuckRecovery(ticks, true))
            return;

        if (dist_to_spot < 18.0f)
        {
            // Approach final hiding spot directly and decelerate smoothly
            float accel = (dist_to_spot < 9.0f) ? 0.5f : 0.85f;
            steerWithObstacleAvoidance(m_hide_target_pos, accel, false,
                                       stk_config->ticks2Time(1));
        }
        else
        {
            const bool want_box =
                (m_kart->getPowerup()->getType() == PowerupManager::POWERUP_NOTHING);
            driveAlongGraph(m_patrol_forward, m_hide_lateral_sign * 0.35f, 1.0f,
                            m_kart->getEnergy() > 25.0f, want_box, true);
        }
        return;
    }

    // ---- Seek Phase ----
    float nearest_seeker_dist = 1e9f;
    int threat_id = findThreateningSeeker(m_hider_threat_range, true, &nearest_seeker_dist);

    // Also treat very close seekers as threats even without clean LOS
    if (threat_id < 0)
    {
        float close_d = 1e9f;
        int close_id = findThreateningSeeker(m_hider_threat_range * 0.55f, false, &close_d);
        if (close_id >= 0)
        {
            threat_id = close_id;
            nearest_seeker_dist = close_d;
        }
    }

    if (threat_id >= 0)
    {
        m_last_threat_ticks = now;
        m_hider_state = HS_HIDER_FLEE;
    }

    useHiderItemIfHelpful(threat_id, nearest_seeker_dist);

    if (m_hider_state == HS_HIDER_HIDDEN)
    {
        stopKart();
        return;
    }

    if (m_hider_state == HS_HIDER_FLEE)
    {
        // Choose forward/backward track direction away from nearest seeker
        DriveGraph* dg = DriveGraph::get();
        bool flee_forward = m_patrol_forward;
        if (threat_id >= 0 && dg && m_track_node != Graph::UNKNOWN_SECTOR)
        {
            const Vec3 away = m_kart->getXYZ() - m_hs_world->getKart(threat_id)->getXYZ();
            int fwd_node = advanceNode(m_track_node, 3, true);
            int bwd_node = advanceNode(m_track_node, 3, false);
            if (fwd_node != Graph::UNKNOWN_SECTOR && bwd_node != Graph::UNKNOWN_SECTOR)
            {
                const Vec3 fwd_dir = dg->getNode(fwd_node)->getCenter() - m_kart->getXYZ();
                const Vec3 bwd_dir = dg->getNode(bwd_node)->getCenter() - m_kart->getXYZ();
                flee_forward = (fwd_dir.dot(away) >= bwd_dir.dot(away));
            }
        }

        if (handleStuckRecovery(ticks, true))
            return;

        const bool want_box =
            (m_kart->getPowerup()->getType() == PowerupManager::POWERUP_NOTHING);
        driveAlongGraph(flee_forward, 0.0f, 1.0f, true, want_box, true);

        // If clear of seekers for 4 seconds, re-hide at a new spot
        if (threat_id < 0 &&
            (now - m_last_threat_ticks) >= stk_config->time2Ticks(4.0f))
        {
            pickHidingSpot(true);
            m_hider_state = HS_HIDER_REHIDE;
        }
        return;
    }

    // HS_HIDER_SEEK_SPOT / HS_HIDER_REHIDE during Seek Phase
    if (!m_has_hide_spot)
        pickHidingSpot(true);

    const float dist_to_spot = (m_kart->getXYZ() - m_hide_target_pos).length_2d();
    if (dist_to_spot < 5.5f)
    {
        m_hider_state = HS_HIDER_HIDDEN;
        stopKart();
        return;
    }

    if (handleStuckRecovery(ticks, true))
        return;

    if (dist_to_spot < 18.0f)
    {
        steerWithObstacleAvoidance(m_hide_target_pos, 0.7f, false,
                                   stk_config->ticks2Time(1));
    }
    else
    {
        const bool want_box =
            (m_kart->getPowerup()->getType() == PowerupManager::POWERUP_NOTHING);
        driveAlongGraph(m_patrol_forward, m_hide_lateral_sign * 0.35f, 1.0f,
                        m_kart->getEnergy() > 35.0f, want_box, true);
    }
}   // updateHider

//-----------------------------------------------------------------------------
void HideSeekAI::updateSeeker(int ticks)
{
    const int my_id = m_kart->getWorldKartId();
    const int now = m_hs_world->getTicksSinceStart();

    if (m_hs_world->getPhase() == HideAndSeekWorld::PHASE_HIDE)
    {
        m_seeker_state = HS_SEEKER_WAIT;
        stopKart();
        return;
    }

    if (m_seeker_state == HS_SEEKER_WAIT)
        m_seeker_state = HS_SEEKER_PATROL;

    m_patrol_lane_phase += 0.015f;

    // 1. Scan for visible hiders
    float best_dist = 1e9f;
    int seen_hider = detectBestVisibleHider(&best_dist);
    if (seen_hider >= 0)
    {
        m_target_hider_id = seen_hider;
        m_last_seen_pos = m_hs_world->getKart(seen_hider)->getXYZ();
        m_last_seen_ticks = now;
        m_seeker_state = HS_SEEKER_CHASE;
    }

    // 2. Execute seeker state machine
    if (m_seeker_state == HS_SEEKER_CHASE)
    {
        if (m_target_hider_id < 0 ||
            m_target_hider_id >= (int)m_hs_world->getNumKarts() ||
            !m_hs_world->isHider(m_target_hider_id) ||
            m_hs_world->getKart(m_target_hider_id)->isEliminated() ||
            m_hs_world->isHiderFound(m_target_hider_id))
        {
            m_target_hider_id = -1;
            m_seeker_state = HS_SEEKER_PATROL;
        }
        else
        {
            AbstractKart* target = m_hs_world->getKart(m_target_hider_id);
            float dist = (target->getXYZ() - m_kart->getXYZ()).length();
            bool visible = (dist <= m_seeker_close_range) ||
                           m_hs_world->hasLineOfSight(my_id, m_target_hider_id);

            if (!visible)
            {
                // Lost sight — investigate last known position
                m_investigate_start_ticks = now;
                m_seeker_state = HS_SEEKER_INVESTIGATE;
            }
            else
            {
                m_last_seen_pos = target->getXYZ();
                m_last_seen_ticks = now;

                if (handleStuckRecovery(ticks, true))
                    return;

                // Slight lead prediction for moving hiders
                Vec3 aim_pos = target->getXYZ() +
                    target->getVelocity() * std::min(0.45f, dist / 35.0f);

                // Check alignment before burning nitro or firing SmartCake
                Vec3 lc = m_kart->getTrans().inverse()(target->getXYZ());
                bool in_front = lc.getZ() > 0.0f;
                bool aligned_nitro = in_front && dist > 5.0f &&
                                     fabsf(lc.getX()) < 0.55f * lc.getZ();

                steerWithObstacleAvoidance(aim_pos, 1.0f, aligned_nitro,
                                           stk_config->ticks2Time(1));

                // SmartCake firing: only when distance/LOS/cooldown gate approves
                Powerup* p = m_kart->getPowerup();
                if (m_fire_pulse_cooldown_ticks == 0 &&
                    p && p->getType() == PowerupManager::POWERUP_CAKE &&
                    p->getNum() > 0 &&
                    dist >= 6.0f &&
                    in_front &&
                    fabsf(lc.getX()) <= m_seeker_fire_cone_slope * lc.getZ() &&
                    m_hs_world->shouldAllowSeekerFire(my_id))
                {
                    m_controls->setFire(true);
                    m_fire_pulse_cooldown_ticks = stk_config->time2Ticks(1.0f);
                }
                return;
            }
        }
    }

    if (m_seeker_state == HS_SEEKER_INVESTIGATE)
    {
        const float dist = (m_last_seen_pos - m_kart->getXYZ()).length_2d();
        const bool timed_out = (now - m_investigate_start_ticks) >
                               stk_config->time2Ticks(10.0f);

        if (dist < 6.0f || timed_out)
        {
            m_seeker_state = HS_SEEKER_PATROL;
        }
        else
        {
            if (handleStuckRecovery(ticks, true))
                return;

            const Vec3 from = m_kart->getXYZ() + Vec3(0.0f, 0.7f, 0.0f);
            const Vec3 to   = m_last_seen_pos  + Vec3(0.0f, 0.7f, 0.0f);
            if (dist < 30.0f && m_hs_world->hasLineOfSightPoint(from, to))
            {
                steerWithObstacleAvoidance(m_last_seen_pos, 1.0f, dist > 10.0f,
                                           stk_config->ticks2Time(1));
            }
            else
            {
                // Navigate toward the graph sector nearest to last_seen_pos
                DriveGraph* dg = DriveGraph::get();
                bool go_forward = m_patrol_forward;
                if (dg && m_track_node != Graph::UNKNOWN_SECTOR)
                {
                    int goal_node = Graph::UNKNOWN_SECTOR;
                    dg->findRoadSector(m_last_seen_pos, &goal_node);
                    if (goal_node == Graph::UNKNOWN_SECTOR)
                        goal_node = dg->findOutOfRoadSector(m_last_seen_pos);
                    if (goal_node != Graph::UNKNOWN_SECTOR)
                    {
                        float lap_len = std::max(1.0f, dg->getLapLength());
                        float d_me = dg->getDistanceFromStart(m_track_node);
                        float d_goal = dg->getDistanceFromStart(goal_node);
                        float fwd = d_goal - d_me;
                        if (fwd < 0.0f) fwd += lap_len;
                        go_forward = (fwd <= lap_len * 0.5f);
                    }
                }
                // Seekers can grab nitro, never bonus boxes
                driveAlongGraph(go_forward, 0.0f, 1.0f, true, false, true);
            }
            return;
        }
    }

    // HS_SEEKER_PATROL
    updateSeekerHintPing(now);

    if (handleStuckRecovery(ticks, true))
        return;

    // Sweep lanes laterally to spot hiders tucked against walls; seek nitro only
    float lane_ratio = 0.28f * sinf(m_patrol_lane_phase);
    driveAlongGraph(m_patrol_forward, lane_ratio, 0.95f,
                    m_kart->getEnergy() > 30.0f, false, true);
}   // updateSeeker

//-----------------------------------------------------------------------------
void HideSeekAI::pickHidingSpot(bool avoid_seekers)
{
    DriveGraph* dg = DriveGraph::get();
    if (!dg || dg->getNumNodes() == 0)
    {
        m_hide_target_node = Graph::UNKNOWN_SECTOR;
        m_hide_target_pos = m_kart->getXYZ();
        m_has_hide_spot = true;
        return;
    }

    const unsigned int n = dg->getNumNodes();
    const int my_id = m_kart->getWorldKartId();

    int best_node = (int)((my_id * 17 + n / 3) % n);
    float best_score = -1e9f;

    // Sample candidate nodes around the track and pick a good tucked spot
    const unsigned int samples = std::min(n, 24u);
    const unsigned int step = std::max(1u, n / samples);
    for (unsigned int s = 0; s < samples; ++s)
    {
        int cand = (int)((s * step + (my_id * 7)) % n);
        DriveNode* dn = dg->getNode(cand);
        if (!dn || dn->letAIIgnore())
            continue;

        Vec3 center = dn->getCenter();
        float dist_from_me = (center - m_kart->getXYZ()).length_2d();

        float min_seeker_dist = 1e9f;
        for (unsigned int i = 0; i < m_hs_world->getNumKarts(); ++i)
        {
            if (!m_hs_world->isSeeker((int)i)) continue;
            float d = (center - m_hs_world->getKart(i)->getXYZ()).length_2d();
            if (d < min_seeker_dist) min_seeker_dist = d;
        }
        if (min_seeker_dist > 1e8f) min_seeker_dist = dist_from_me;

        // Prefer nodes far from seekers, and reasonably reachable from our location
        float score = min_seeker_dist * 1.2f;
        if (!avoid_seekers)
        {
            // During hide phase, prefer spreading out 40m-140m from start
            score -= fabsf(dist_from_me - (65.0f + (float)(my_id % 5) * 18.0f)) * 0.4f;
        }
        else
        {
            // When re-hiding, stay well away from seekers without driving across the whole map
            if (min_seeker_dist < 40.0f) score -= 200.0f;
            score -= dist_from_me * 0.25f;
        }

        if (score > best_score)
        {
            best_score = score;
            best_node = cand;
        }
    }

    DriveNode* target_dn = dg->getNode(best_node);
    Vec3 spot = target_dn->getCenter();
    float half_w = target_dn->getPathWidth() * 0.42f;
    Vec3 side_dir = target_dn->getRightUnitVector() * m_hide_lateral_sign;
    float clear = raycastClearance(spot + Vec3(0.0f, 0.6f, 0.0f), side_dir, half_w + 1.5f);
    float safe_offset = std::max(0.0f, std::min(half_w, clear - m_kart_width * 0.75f));

    m_hide_target_node = best_node;
    m_hide_target_pos = spot + side_dir * safe_offset;
    m_has_hide_spot = true;
}   // pickHidingSpot

//-----------------------------------------------------------------------------
int HideSeekAI::findThreateningSeeker(float range, bool require_los, float* out_dist) const
{
    const int my_id = m_kart->getWorldKartId();
    int best_id = -1;
    float best_d = range;

    for (unsigned int i = 0; i < m_hs_world->getNumKarts(); ++i)
    {
        if (!m_hs_world->isSeeker((int)i)) continue;
        const AbstractKart* s = m_hs_world->getKart(i);
        if (!s || s->isEliminated()) continue;

        float d = (s->getXYZ() - m_kart->getXYZ()).length();
        if (d > best_d) continue;
        if (require_los && !m_hs_world->hasLineOfSight(i, my_id)) continue;

        best_d = d;
        best_id = (int)i;
    }

    if (out_dist) *out_dist = best_d;
    return best_id;
}   // findThreateningSeeker

//-----------------------------------------------------------------------------
void HideSeekAI::useHiderItemIfHelpful(int nearest_seeker_id, float nearest_seeker_dist)
{
    if (m_fire_pulse_cooldown_ticks > 0)
        return;

    Powerup* p = m_kart->getPowerup();
    if (!p || p->getNum() <= 0)
        return;

    const PowerupManager::PowerupType type = p->getType();
    if (type == PowerupManager::POWERUP_NOTHING)
        return;

    bool should_fire = false;
    bool look_back = false;

    if (type == PowerupManager::POWERUP_ZIPPER)
    {
        should_fire = (nearest_seeker_id >= 0 && nearest_seeker_dist < m_hider_threat_range);
    }
    else if (type == PowerupManager::POWERUP_BUBBLEGUM)
    {
        should_fire = (nearest_seeker_id >= 0 &&
                       nearest_seeker_dist < 25.0f &&
                       isTargetBehind(nearest_seeker_id));
    }
    else if (type == PowerupManager::POWERUP_SWATTER)
    {
        should_fire = (nearest_seeker_id >= 0 && nearest_seeker_dist < 10.0f);
    }
    else if (type == PowerupManager::POWERUP_BOWLING ||
             type == PowerupManager::POWERUP_CAKE ||
             type == PowerupManager::POWERUP_PLUNGER)
    {
        if (nearest_seeker_id >= 0 && nearest_seeker_dist < 25.0f &&
            m_hs_world->hasLineOfSight(m_kart->getWorldKartId(), nearest_seeker_id))
        {
            should_fire = true;
            look_back = isTargetBehind(nearest_seeker_id);
        }
    }
    else if (type == PowerupManager::POWERUP_RUBBERBALL ||
             type == PowerupManager::POWERUP_PARACHUTE ||
             type == PowerupManager::POWERUP_ANVIL)
    {
        should_fire = (nearest_seeker_id >= 0 && nearest_seeker_dist < 18.0f);
    }

    if (should_fire)
    {
        m_controls->setLookBack(look_back);
        m_controls->setFire(true);
        m_fire_pulse_cooldown_ticks = stk_config->time2Ticks(1.5f);
    }
}   // useHiderItemIfHelpful

//-----------------------------------------------------------------------------
bool HideSeekAI::canSeeKart(int target_id, float max_range, float fov_cos,
                            float close_range, float* out_dist) const
{
    const int my_id = m_kart->getWorldKartId();
    const AbstractKart* target = m_hs_world->getKart(target_id);
    if (!target || target->isEliminated())
        return false;

    const Vec3 delta = target->getXYZ() - m_kart->getXYZ();
    const float dist = delta.length();
    if (out_dist) *out_dist = dist;

    if (dist <= close_range)
        return true;

    if (dist > max_range)
        return false;

    Vec3 lc = m_kart->getTrans().inverse()(target->getXYZ());
    const float horiz_len = sqrtf(lc.getX() * lc.getX() + lc.getZ() * lc.getZ());
    if (horiz_len > 0.001f)
    {
        float cos_angle = lc.getZ() / horiz_len;
        if (cos_angle < fov_cos)
            return false;
    }

    return m_hs_world->hasLineOfSight(my_id, target_id);
}   // canSeeKart

//-----------------------------------------------------------------------------
int HideSeekAI::detectBestVisibleHider(float* out_dist) const
{
    int best_id = -1;
    float best_d = 1e9f;

    for (unsigned int i = 0; i < m_hs_world->getNumKarts(); ++i)
    {
        if (!m_hs_world->isHider((int)i)) continue;
        if (m_hs_world->isHiderFound((int)i)) continue;

        float d = 1e9f;
        if (canSeeKart((int)i, m_seeker_sight_range, m_seeker_fov_cos,
                       m_seeker_close_range, &d))
        {
            if (d < best_d)
            {
                best_d = d;
                best_id = (int)i;
            }
        }
    }

    if (out_dist) *out_dist = best_d;
    return best_id;
}   // detectBestVisibleHider

//-----------------------------------------------------------------------------
void HideSeekAI::updateSeekerHintPing(int now_ticks)
{
    if (now_ticks < m_next_ai_hint_tick)
        return;

    const int elapsed = now_ticks - m_hs_world->getGameStartTicks();
    if (elapsed < stk_config->time2Ticks((float)m_hs_world->getHintUnlockSeconds()))
        return;

    const int my_id = m_kart->getWorldKartId();
    int nearest_hider = -1;
    float dist = m_hs_world->getNearestHiderDistanceFrom(my_id, &nearest_hider);
    if (nearest_hider >= 0 && dist <= (float)ServerConfig::m_hs_warm_max)
    {
        m_last_seen_pos = m_hs_world->getKart(nearest_hider)->getXYZ();
        m_last_seen_ticks = now_ticks;
        m_investigate_start_ticks = now_ticks;
        m_seeker_state = HS_SEEKER_INVESTIGATE;
    }

    m_next_ai_hint_tick = now_ticks + stk_config->time2Ticks(m_seeker_hint_cooldown_sec);
}   // updateSeekerHintPing

//-----------------------------------------------------------------------------
bool HideSeekAI::handleStuckRecovery(int ticks, bool want_move)
{
    if (m_recover_reverse_ticks > 0)
    {
        m_recover_reverse_ticks--;
        m_controls->setAccel(0.0f);
        m_controls->setBrake(true);
        m_controls->setSteer(m_recover_steer_dir);
        m_controls->setSkidControl(KartControl::SC_NONE);
        return true;
    }

    if (!want_move)
    {
        m_stuck_ticks = 0;
        return false;
    }

    if (fabsf(m_kart->getSpeed()) < 1.5f || AIBaseController::isStuck())
        m_stuck_ticks++;
    else
    {
        m_stuck_ticks = 0;
        m_recover_count = 0;
    }

    if (m_stuck_ticks >= stk_config->time2Ticks(1.2f))
    {
        m_stuck_ticks = 0;
        m_recover_count++;
        if (m_recover_count >= 3)
        {
            m_recover_count = 0;
            m_controls->setRescue(true);
            return true;
        }
        m_recover_steer_dir = -m_recover_steer_dir;
        m_recover_reverse_ticks = stk_config->time2Ticks(0.8f);
        return true;
    }

    return false;
}   // handleStuckRecovery

//-----------------------------------------------------------------------------
int HideSeekAI::advanceNode(int node, int steps, bool forward) const
{
    DriveGraph* dg = DriveGraph::get();
    if (!dg || node == Graph::UNKNOWN_SECTOR || dg->getNumNodes() == 0)
        return Graph::UNKNOWN_SECTOR;

    int cur = node;
    for (int s = 0; s < steps; ++s)
    {
        DriveNode* dn = dg->getNode(cur);
        if (!dn) break;
        if (forward)
        {
            unsigned int n_succ = dn->getNumberOfSuccessors();
            if (n_succ == 0) break;
            cur = (int)dn->getSuccessor((unsigned int)(m_branch_seed % n_succ));
        }
        else
        {
            unsigned int n_pred = dn->getNumberOfPredecessors();
            if (n_pred == 0) break;
            cur = dn->getPredecessor((unsigned int)(m_branch_seed % n_pred));
        }
    }
    return cur;
}   // advanceNode

//-----------------------------------------------------------------------------
void HideSeekAI::driveAlongGraph(bool forward, float lateral_offset_ratio,
                                 float target_speed_ratio, bool allow_nitro,
                                 bool seek_bonus_box, bool seek_nitro)
{
    const float dt = stk_config->ticks2Time(1);

    // Optional short detour to pick up allowed items
    Vec3 item_pos;
    if ((seek_bonus_box || seek_nitro) &&
        findNearbyItem(seek_bonus_box, seek_nitro, 14.0f, &item_pos))
    {
        steerWithObstacleAvoidance(item_pos, target_speed_ratio, allow_nitro, dt);
        return;
    }

    DriveGraph* dg = DriveGraph::get();
    if (!dg || m_track_node == Graph::UNKNOWN_SECTOR)
    {
        // Fallback: keep moving with obstacle avoidance straight ahead
        Vec3 forward_dir = m_kart->getTrans().getBasis().getColumn(2);
        steerWithObstacleAvoidance(m_kart->getXYZ() + forward_dir * 10.0f,
                                   target_speed_ratio, false, dt);
        return;
    }

    int target_node = advanceNode(m_track_node, 3, forward);
    if (target_node == Graph::UNKNOWN_SECTOR)
        target_node = m_track_node;

    DriveNode* dn = dg->getNode(target_node);
    Vec3 aim = dn->getCenter() +
               dn->getRightUnitVector() * (dn->getPathWidth() * lateral_offset_ratio);

    steerWithObstacleAvoidance(aim, target_speed_ratio, allow_nitro, dt);
}   // driveAlongGraph

//-----------------------------------------------------------------------------
void HideSeekAI::steerWithObstacleAvoidance(const Vec3& target_pos, float accel,
                                            bool allow_nitro, float dt)
{
    float steer_angle = steerToPoint(target_pos);

    // Short forward raycasts to dodge walls, pillars, and track dividers
    const float feeler_dist = 8.0f;
    const Vec3 origin = m_kart->getXYZ() + Vec3(0.0f, 0.55f, 0.0f);
    const btMatrix3x3& basis = m_kart->getTrans().getBasis();
    const Vec3 fwd   = basis.getColumn(2);
    const Vec3 right = basis.getColumn(0);

    Vec3 left_dir  = (fwd - right * 0.55f).normalized();
    Vec3 right_dir = (fwd + right * 0.55f).normalized();

    float clear_c = raycastClearance(origin, fwd, feeler_dist);
    float clear_l = raycastClearance(origin, left_dir, feeler_dist);
    float clear_r = raycastClearance(origin, right_dir, feeler_dist);

    if (clear_c < feeler_dist * 0.75f || clear_l < feeler_dist * 0.55f ||
        clear_r < feeler_dist * 0.55f)
    {
        float bias = (clear_r - clear_l) / feeler_dist;
        steer_angle += bias * m_kart->getMaxSteerAngle() * 1.4f;
        if (clear_c < feeler_dist * 0.45f)
            accel = std::min(accel, 0.45f);
    }

    setSteering(steer_angle, dt);
    m_controls->setAccel(accel);
    m_controls->setBrake(false);

    bool use_nitro = allow_nitro &&
                     m_kart->getEnergy() > 5.0f &&
                     fabsf(steer_angle) < m_kart->getMaxSteerAngle() * 0.5f &&
                     clear_c > feeler_dist * 0.8f;
    m_controls->setNitro(use_nitro);
}   // steerWithObstacleAvoidance

//-----------------------------------------------------------------------------
bool HideSeekAI::findNearbyItem(bool want_bonus_box, bool want_nitro,
                                float max_dist, Vec3* out_pos) const
{
    if (!m_track) return false;
    ItemManager* im = m_track->getItemManager();
    if (!im) return false;

    const unsigned int count = im->getNumberOfItems();
    float best_d2 = max_dist * max_dist;
    bool found = false;
    Vec3 best_pos;

    for (unsigned int i = 0; i < count; ++i)
    {
        const ItemState* item = im->getItem(i);
        if (!item || !item->isAvailable() || item->isUsedUp())
            continue;

        const ItemState::ItemType t = item->getType();
        bool match = false;
        if (want_bonus_box && t == ItemState::ITEM_BONUS_BOX)
            match = true;
        else if (want_nitro &&
                 (t == ItemState::ITEM_NITRO_BIG || t == ItemState::ITEM_NITRO_SMALL))
            match = true;

        if (!match) continue;

        Vec3 lc = m_kart->getTrans().inverse()(item->getXYZ());
        if (lc.getZ() <= 1.0f || fabsf(lc.getX()) > lc.getZ() * 0.85f)
            continue; // only take items reasonably ahead

        float d2 = (item->getXYZ() - m_kart->getXYZ()).length2_2d();
        if (d2 < best_d2)
        {
            best_d2 = d2;
            best_pos = item->getXYZ();
            found = true;
        }
    }

    if (found && out_pos)
        *out_pos = best_pos;
    return found;
}   // findNearbyItem

//-----------------------------------------------------------------------------
float HideSeekAI::raycastClearance(const Vec3& origin, const Vec3& dir,
                                   float max_dist) const
{
    if (!m_track) return max_dist;

    const Vec3 end = origin + dir * max_dist;
    Vec3 hit_point;
    const Material* mat = nullptr;
    Vec3 normal;
    if (m_track->getTriangleMesh().castRay(origin, end, &hit_point, &mat, &normal))
        return (hit_point - origin).length();
    return max_dist;
}   // raycastClearance

//-----------------------------------------------------------------------------
bool HideSeekAI::isTargetBehind(int target_id) const
{
    if (target_id < 0 || target_id >= (int)m_hs_world->getNumKarts())
        return false;
    Vec3 lc = m_kart->getTrans().inverse()(m_hs_world->getKart(target_id)->getXYZ());
    return lc.getZ() < 0.0f;
}   // isTargetBehind
