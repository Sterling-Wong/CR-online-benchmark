#include "candidates.hpp"
#include "cr_arena.hpp"
#include "sim.hpp"
#include "state.hpp"
#include "tracker.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace {

struct BotBrain {
    int seat = 0;
    bot::OpponentTracker tracker;
    bot::DeckArchetype arch = bot::DeckArchetype::ControlCycle;
    bool deck_analyzed = false;
    int committed_lane = 0;
    int last_action_tick = -100;
    int last_wincon_tick = 0;

    void reset(int s) {
        seat = s;
        tracker.reset(s);
        arch = bot::DeckArchetype::ControlCycle;
        deck_analyzed = false;
        committed_lane = (s == 0 ? 0 : 1);
        last_action_tick = -100;
        last_wincon_tick = 0;
    }

    int choose_primary_lane(const bot::TowerState& ts, const bot::BoardSummary& bs) {
        // If one enemy Princess Tower is already destroyed, decide whether to take the other or push King
        if (!ts.enemy_left_alive && ts.enemy_right_alive) return 1;
        if (ts.enemy_left_alive && !ts.enemy_right_alive) return 0;
        if (!ts.enemy_left_alive && !ts.enemy_right_alive) {
            return bs.own_push_val[0] >= bs.own_push_val[1] ? 0 : 1;
        }

        // Both enemy Princess Towers alive: strongly prefer the more damaged one
        const double diff = ts.enemy_right_hp - ts.enemy_left_hp;
        if (diff > 220.0) { committed_lane = 0; return 0; }
        if (diff < -220.0) { committed_lane = 1; return 1; }

        // Otherwise follow our active counterpush if meaningful
        if (bs.own_push_val[0] > bs.own_push_val[1] + 2.0) { committed_lane = 0; return 0; }
        if (bs.own_push_val[1] > bs.own_push_val[0] + 2.0) { committed_lane = 1; return 1; }

        // Heavy beatdown prefers pushing into the lane where enemy's tower is weaker OR same lane as enemy's weaker defense
        return committed_lane;
    }

    // Generate 1-ply opponent counter placement for minimax check (with generic fallback when early/unrevealed!)
    double eval_with_opponent_reply(const bot::SimState& after_our_play,
                                    const bot::CandidatePlay& cand,
                                    const bot::TowerState& ts,
                                    const bot::SimEvalWeights& w,
                                    double horizon_s,
                                    double mult) const {
        const auto known_opp_hand = tracker.predicted_hand();
        if (tracker.enemy_elixir < 2.0) {
            bot::SimState s = after_our_play;
            bot::simulate(s, horizon_s, 0.25);
            return bot::evaluate_sim(s, w, cand.cost);
        }

        const bot::CardRole our_role = bot::classify_card(cand.card_id, cand.form_code, cand.cost);
        const double our_x = bot::cell_x(cand.col);
        const double our_y = bot::cell_own_y(cand.own_row);
        const int lane = bot::lane_of_x(our_x);

        // Build list of likely opponent response cards (tracked hand + generic unseen defenders!)
        std::vector<cr::Id> opp_hand = known_opp_hand;
        if (opp_hand.size() < 2) {
            // Early game before opponent reveals cards: assume opponent holds standard balanced answers!
            if (our_role.is_flying) opp_hand.push_back(bot::cid::Archer);
            else if (cand.card_id == bot::cid::GoblinBarrel || our_role.is_swarm) opp_hand.push_back(bot::cid::Log);
            else opp_hand.push_back(bot::cid::Knight);
            if (our_role.is_fast_wincon || our_role.is_heavy_tank) opp_hand.push_back(bot::cid::Cannon);
        }

        // Baseline: opponent waits
        bot::SimState wait_s = after_our_play;
        bot::simulate(wait_s, horizon_s, 0.25);
        double worst_score = bot::evaluate_sim(wait_s, w, cand.cost);

        int tried = 0;
        for (cr::Id oid : opp_hand) {
            if (tried >= 4) break;
            const auto* oc = cr::cards::find(oid);
            if (!oc) continue;
            const double ocost = static_cast<double>(oc->base_cost);
            if (ocost > tracker.enemy_elixir + 1.0) continue;
            const bot::CardRole orole = bot::classify_card(oid, 0, ocost);

            double rx = our_x;
            double ry = std::clamp(our_y + 3000.0, 17500.0, 29000.0);
            bool relevant = false;

            // Opposite-lane punish check ONLY in 1x elixir when enemy actually has strong elixir lead!
            // (In 2x/3x we regenerate fast enough to defend, so simulating 9s unopposed falsely bans Golem/Lava/E-Giant!)
            bool opp_lane_punish = false;
            if (cand.tag == 2 && cand.cost >= 6.0) {
                if (mult < 1.5 && (orole.is_fast_wincon || orole.is_bridge_spam) &&
                    tracker.enemy_elixir >= ocost + 2.0) {
                    rx = bot::lane_x(1 - lane);
                    ry = 17500.0;
                    relevant = true;
                    opp_lane_punish = true;
                }
            } else if (orole.is_small_spell &&
                (cand.card_id == bot::cid::GoblinBarrel || cand.card_id == bot::cid::SkeletonBarrel ||
                 our_role.is_swarm || cand.card_id == bot::cid::Princess || cand.card_id == bot::cid::DartGoblin ||
                 cand.card_id == bot::cid::WallBreakers)) {
                rx = our_x;
                ry = (oid == bot::cid::Log || oid == bot::cid::BarbLog) ? std::min(29500.0, our_y + 3000.0) : our_y;
                relevant = true;
            } else if (orole.is_big_spell &&
                       (our_role.is_pump || our_role.is_siege_building ||
                        (our_role.is_ranged && our_y < 12000.0) || cand.cost >= 4.0)) {
                rx = our_x;
                ry = our_y;
                relevant = true;
            } else if (orole.is_defensive_building && !orole.is_pump &&
                       (our_role.is_fast_wincon || our_role.is_heavy_tank)) {
                rx = (lane == 0 ? 9500.0 : 8500.0);
                ry = 21500.0;
                relevant = true;
            } else if ((orole.is_tank_killer || orole.is_swarm || orole.is_mini_tank || orole.is_ranged) &&
                       (our_role.is_fast_wincon || our_role.is_heavy_tank || our_role.is_siege_building ||
                        our_role.is_direct_tower_card || our_role.is_bridge_spam || cand.tag == 1)) {
                rx = our_x;
                ry = std::clamp(our_y + 2800.0, 18000.0, 26500.0);
                if (our_role.is_direct_tower_card) {
                    rx = bot::lane_x(lane);
                    ry = bot::kEnemyPrincessY;
                }
                relevant = true;
            } else if (orole.is_anti_air && our_role.is_flying) {
                rx = (lane == 0 ? 5500.0 : 12500.0);
                ry = 23000.0;
                relevant = true;
            }

            if (!relevant) continue;
            ++tried;

            bot::SimState cs = after_our_play;
            bot::inject_card_into_sim(cs, false, oid, 0, rx, ry, 0.70);
            bot::simulate(cs, opp_lane_punish ? 4.5 : horizon_s, 0.25);
            // Opponent spends ocost elixir; credit us back opponent's spent elixir (scaled).
            const double counter_score = bot::evaluate_sim(cs, w, cand.cost) + ocost * w.spent_elixir_w * 0.90;
            if (counter_score < worst_score) {
                worst_score = counter_score;
            }
        }
        return worst_score;
    }

    cr::Action decide(const cr::Observation& obs) {
        const auto t_start = std::chrono::steady_clock::now();

        tracker.update(obs);
        const auto& own = obs.own_player();
        if (!deck_analyzed && !own.deck.empty()) {
            arch = bot::detect_deck_archetype(own.deck);
            deck_analyzed = true;
        }

        const bot::TowerState ts = bot::extract_towers(obs);
        const auto hand = bot::extract_hand(obs);
        const bot::BoardSummary bs = bot::analyze_board(obs, tracker);

        const double eff_elixir = obs.effective_elixir.value_or(own.elixir_exact.value_or(0.0));
        const double mult = obs.elixir_multiplier.value_or(1.0);
        const bool overtime = (obs.phase == "overtime" || obs.phase == "tiebreaker");
        const int rem_ms = obs.remaining_ms.value_or(120000);
        const int elapsed_ms = obs.elapsed_ms.value_or(obs.tick * 50);
        const bool tiebreaker_soon = (overtime && rem_ms <= 35000);
        const int crown_diff = ts.own_crowns - ts.enemy_crowns;
        const int primary_lane = choose_primary_lane(ts, bs);
        const double total_threat = bs.enemy_threat[0] + bs.enemy_threat[1];

        // True opening discipline: never dump cards blindly at 6-8 elixir before opponent plays!
        if (obs.tick < 200 && total_threat < 0.4 && eff_elixir < 9.30 &&
            tracker.play_history.empty() && bs.enemies.empty()) {
            return cr::wait();
        }

        // Check for INSTANT LETHAL SPELL FINISH on enemy lowest alive tower!
        // (Zero-hesitation win condition!)
        for (const auto& hc : hand) {
            if (!hc.playable || !hc.role.is_spell || hc.role.spell_crown_dmg <= 0.0) continue;
            for (int lane = 0; lane < 2; ++lane) {
                if (!ts.enemy_lane_alive(lane)) continue;
                const double thp = ts.enemy_lane_hp(lane);
                if (thp <= hc.role.spell_crown_dmg * 0.99) {
                    const bool game_winning = overtime || crown_diff >= 0 || (rem_ms <= 25000);
                    if (game_winning || hc.cost <= 4.0) {
                        const int tc = (lane == 0 ? 3 : 14);
                        const int tr = (hc.card_id == bot::cid::Log) ? 15 : 25;
                        int lc = 0, lar = 0;
                        if (bot::snap_legal(obs, hc.slot, tc, tr, lc, lar, 1)) {
                            last_action_tick = obs.tick;
                            return cr::play(hc.slot, lc, lar);
                        }
                    }
                }
            }
            if (ts.enemy_king_alive && ts.enemy_king_hp <= hc.role.spell_crown_dmg * 0.99 &&
                hc.card_id != bot::cid::Log) {
                int lc = 0, lar = 0;
                if (bot::snap_legal(obs, hc.slot, 9, 29, lc, lar, 1)) {
                    last_action_tick = obs.tick;
                    return cr::play(hc.slot, lc, lar);
                }
            }
        }

        // Compute deck spell finish potential for Spell-Cycle Mode
        double deck_spell_cycle_dmg = 0.0;
        for (cr::Id id : own.deck) {
            const auto r = bot::classify_card(id);
            if (r.is_spell && r.spell_crown_dmg >= 100.0) deck_spell_cycle_dmg += r.spell_crown_dmg;
        }
        const double enemy_low_hp = ts.enemy_lowest_hp();
        const bool spell_cycle_mode =
            (deck_spell_cycle_dmg >= 200.0) &&
            (overtime || elapsed_ms >= 135000) &&
            (enemy_low_hp <= deck_spell_cycle_dmg * 2.2) &&
            (crown_diff >= 0);

        const bool defensive_lock_mode =
            (!overtime && crown_diff > 0 && rem_ms <= 32000 && ts.own_lowest_hp() < 2600.0) ||
            (!overtime && crown_diff > 0 && rem_ms <= 20000);

        // Configure dynamic evaluation weights by game phase & situation
        bot::SimEvalWeights w;
        w.target_lane = primary_lane;
        w.overtime = overtime;
        w.tiebreaker_soon = tiebreaker_soon;
        w.crown_diff = crown_diff;

        if (overtime) {
            // Sudden Death + Tiebreaker Precision!
            w.own_crown_loss_pen = 11000.0;
            w.enemy_crown_gain_bon = 10500.0;
            w.own_tower_dmg_w = 1.45;
            w.enemy_tower_dmg_w = 1.25;
            w.low_tower_bonus_w = 0.55;
            if (rem_ms <= 45000) {
                if (ts.own_lowest_hp() > ts.enemy_lowest_hp() + 200.0) {
                    // Ahead on Tiebreaker -> defend our lowest-HP tower like a fortress!
                    w.own_tower_dmg_w = 2.05;
                    w.low_tower_bonus_w = 0.85;
                } else {
                    // Behind on Tiebreaker -> pressure enemy lowest-HP tower!
                    w.enemy_tower_dmg_w = 1.65;
                    w.low_tower_bonus_w = 0.90;
                }
            }
        } else if (defensive_lock_mode) {
            w.own_tower_dmg_w = 1.85;
            w.own_crown_loss_pen = 8500.0;
            w.enemy_tower_dmg_w = 0.55;
        } else if (crown_diff < 0 && rem_ms <= 45000) {
            // Desperate comeback mode: push hard for the equalizer crown!
            w.enemy_tower_dmg_w = 1.45;
            w.enemy_crown_gain_bon = 6500.0;
            w.own_tower_dmg_w = 0.85;
        }

        // Economic Equilibrium: keep surviving_own_elixir_w / spent_elixir_w ~ 0.94 across ALL phases!
        // That way surviving 4-7 elixir defenders (Valkyrie/Hunter/Tesla/BombTower/MegaKnight/Pekka) are NOT
        // penalized 4x-7x harder than 1-elixir Skeletons/Spirits; empty-board patience is handled by flat wait bonus!
        if (mult >= 2.5) {
            w.spent_elixir_w = 240.0;
            w.surviving_own_elixir_w = 228.0;
        } else if (mult >= 1.9) {
            w.spent_elixir_w = 280.0;
            w.surviving_own_elixir_w = 266.0;
        } else {
            w.spent_elixir_w = 320.0;
            w.surviving_own_elixir_w = 300.0;
        }

        if (eff_elixir >= 9.40) {
            w.spent_elixir_w *= 0.68;
        } else if (eff_elixir >= 8.70) {
            w.spent_elixir_w *= 0.88;
        }

        // Build base simulation state (includes own pending actions + tracked enemy ghosts!)
        const bot::SimState base = bot::build_sim_state(obs, ts, tracker);
        const double horizon_s = 9.0;

        // Evaluate WAIT baseline (do nothing)
        bot::SimState wait_sim = base;
        bot::simulate(wait_sim, horizon_s, 0.25);
        double wait_score = bot::evaluate_sim(wait_sim, w, 0.0);

        // WAIT-AND-PLAY FUTURE-ELIXIR LOOKAHEAD:
        // Simulate waiting `wait_s` seconds to play an unaffordable card in hand (e.g. InfernoTower, Valkyrie,
        // Rascals, MegaKnight, Golem, Balloon, Graveyard, X-Bow) instead of panic-spending 1-3 elixir right now!
        if (eff_elixir < 9.30) {
            const auto fspots = bot::generate_future_spots(
                hand, ts, bs, primary_lane, eff_elixir, mult, defensive_lock_mode);
            for (const auto& fs : fspots) {
                bot::SimState fs_sim = base;
                bot::inject_card_into_sim(fs_sim, true, fs.card_id, fs.form_code, fs.x, fs.own_y, fs.wait_s + 0.35);
                bot::simulate(fs_sim, horizon_s, 0.25);
                double fscore = bot::evaluate_sim(fs_sim, w, fs.cost) + fs.bonus - fs.wait_s * 35.0;
                // Discount offensive future plays slightly since opponent also gains elixir while we wait
                if (fs.is_offense) fscore -= 90.0;
                if (fscore - 45.0 > wait_score) {
                    wait_score = fscore - 45.0;
                }
            }
        }

        // Flat (cost-independent!) Patience & Anti-Leak adjustments on WAIT score
        bool has_own_pending = false;
        for (const auto& pa : obs.pending_actions) {
            if (pa.owner == obs.owner) { has_own_pending = true; break; }
        }
        const bool pocket_danger =
            (!ts.own_left_alive && bs.enemy_threat[0] >= 1.8) ||
            (!ts.own_right_alive && bs.enemy_threat[1] >= 1.8);
        const bool king_survival_mode =
            (!ts.own_left_alive && !ts.own_right_alive && total_threat >= 1.8 && ts.own_king_hp < 5200.0);
        const bool under_heavy_attack = (total_threat >= 3.6) || pocket_danger || king_survival_mode;

        const bool recent_heavy_commit =
            (obs.tick - tracker.heavy_commit_tick <= 70 && tracker.heavy_commit_lane >= 0);

        if (eff_elixir >= 9.80) {
            wait_score -= 1400.0; // NEVER leak elixir!
        } else if (eff_elixir >= 9.50) {
            wait_score -= 650.0;
        } else if (eff_elixir >= 9.20 && total_threat < 1.0) {
            wait_score -= 220.0;
        } else if (total_threat < 1.0 && !spell_cycle_mode && !recent_heavy_commit) {
            if (eff_elixir < 6.5) wait_score += 360.0;
            else if (eff_elixir < 8.6) wait_score += 220.0;
        }
        if (has_own_pending && !pocket_danger && total_threat < 5.5 && eff_elixir < 9.2) {
            wait_score += 420.0; // Prevent 5-tick double-dumping!
        }

        // Check active hero/champion abilities
        const bot::AbilityDecision ab_dec = bot::evaluate_abilities(obs, ts, bs, eff_elixir);

        // Generate candidate card plays
        auto cands = bot::generate_candidates(
            obs, hand, ts, bs, tracker, arch, primary_lane, eff_elixir, spell_cycle_mode, defensive_lock_mode);

        // Hold Barrel-counter spell while an enemy GoblinBarrel is flying in mid-air before position reveals!
        const bool barrel_flying_unrevealed =
            (obs.tick - tracker.barrel_in_flight_tick <= 52) &&
            std::none_of(tracker.ghosts.begin(), tracker.ghosts.end(), [](const bot::GhostUnit& g) {
                return g.card_id == bot::cid::GoblinBarrel;
            });
        const bool wincon_hungry = (!defensive_lock_mode && !under_heavy_attack &&
                                    obs.tick - last_wincon_tick >= 520 && total_threat < 3.0);

        // Check if opponent's GoblinBarrel is live / about to land near our towers
        bool active_barrel_or_tower_swarm = false;
        for (const auto& g : tracker.ghosts) {
            if (g.card_id == bot::cid::GoblinBarrel) { active_barrel_or_tower_swarm = true; break; }
        }
        if (!active_barrel_or_tower_swarm) {
            for (const auto& e : bs.enemies) {
                if (e.y <= 10500.0 && e.hp <= 400.0 && !e.flying && !e.is_building) {
                    active_barrel_or_tower_swarm = true;
                    break;
                }
            }
        }
        const bool hold_log_for_barrel =
            tracker.enemy_barrel_threat() && !active_barrel_or_tower_swarm && !barrel_flying_unrevealed &&
            eff_elixir < 9.4 && !spell_cycle_mode;

        for (auto& cp : cands) {
            const auto r = bot::classify_card(cp.card_id, cp.form_code, cp.cost);
            if (barrel_flying_unrevealed &&
                (cp.card_id == bot::cid::Log || cp.card_id == bot::cid::BarbLog ||
                 cp.card_id == bot::cid::Arrows || cp.card_id == bot::cid::Snowball ||
                 cp.card_id == bot::cid::Tornado) && cp.own_row > 10) {
                cp.prior_bonus -= 500.0;
            }
            // LOG BAIT DISCIPLINE: save Log/BarbLog when opponent holds GoblinBarrel instead of wasting it on bridge Princess!
            if (hold_log_for_barrel && (cp.card_id == bot::cid::Log || cp.card_id == bot::cid::BarbLog) &&
                cp.prior_bonus < 1000.0) {
                cp.prior_bonus -= 380.0;
            }
            // DEFENSE-FIRST GATE: when facing a real push or pocket King-Tower attack, STOP base-racing opposite lane!
            if (under_heavy_attack && (cp.tag == 1 || cp.tag == 2 || cp.tag == 5 || cp.tag == 6)) {
                cp.prior_bonus -= (king_survival_mode ? 750.0 : (pocket_danger ? 420.0 : 260.0));
            }
            // 1X ELIXIR OFFENSIVE RESERVE DISCIPLINE: don't empty our elixir bar at the bridge when opponent has elixir!
            if (mult < 1.5 && (cp.tag == 1 || cp.tag == 5) && !recent_heavy_commit && tracker.enemy_elixir >= 4.5) {
                const double rem = eff_elixir - cp.cost;
                if (rem < 2.6) {
                    cp.prior_bonus -= (2.6 - rem) * 145.0;
                }
            }
            if (wincon_hungry && r.is_wincon && (cp.tag == 1 || cp.tag == 2 || cp.tag == 5)) {
                cp.prior_bonus += 130.0;
            }
        }

        // Evaluate all candidates with 1-ply forward simulation
        struct ScoredCand {
            int idx;
            double score;
            double raw_sim_score;
        };
        std::vector<ScoredCand> scored;
        scored.reserve(cands.size());

        for (int i = 0; i < static_cast<int>(cands.size()); ++i) {
            if ((i & 7) == 7) {
                const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - t_start).count();
                if (elapsed_us > 16000) break;
            }
            const auto& cp = cands[i];
            bot::SimState s = base;
            bot::inject_card_into_sim(s, true, cp.card_id, cp.form_code,
                                      bot::cell_x(cp.col), bot::cell_own_y(cp.own_row), 0.35);
            bot::simulate(s, horizon_s, 0.25);
            const double raw = bot::evaluate_sim(s, w, cp.cost);
            scored.push_back({i, raw + cp.prior_bonus, raw});
        }

        std::sort(scored.begin(), scored.end(), [](const ScoredCand& a, const ScoredCand& b) {
            return a.score > b.score;
        });

        // 1-ply Opponent Counter-Response Minimax on top 16 candidates
        const int refine_n = std::min(16, static_cast<int>(scored.size()));
        int best_idx = -1;
        double best_score = wait_score;

        for (int k = 0; k < refine_n; ++k) {
            const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - t_start).count();
            const int ci = scored[k].idx;
            const auto& cp = cands[ci];
            double final_sc = scored[k].score;

            if (elapsed_us < 22000 &&
                (cp.tag == 1 || cp.tag == 5 || cp.tag == 6 || (cp.tag == 2 && mult < 1.5))) {
                bot::SimState after = base;
                bot::inject_card_into_sim(after, true, cp.card_id, cp.form_code,
                                          bot::cell_x(cp.col), bot::cell_own_y(cp.own_row), 0.35);
                const double opp_sc = eval_with_opponent_reply(after, cp, ts, w, horizon_s, mult);
                const double opp_w = (cp.tag == 2) ? 0.25
                                                   : ((tracker.enemy_elixir >= 4.0) ? 0.65 : 0.45);
                final_sc = (1.0 - opp_w) * scored[k].score + opp_w * (opp_sc + cp.prior_bonus);
            }

            if (final_sc > best_score) {
                best_score = final_sc;
                best_idx = ci;
            }
        }

        // Compare top card play against active Hero/Champion ability! (score_gain is already NET above elixir cost!)
        if (ab_dec.activate) {
            const double ab_total = wait_score + ab_dec.score_gain;
            if (ab_total > best_score && ab_total > wait_score + 100.0) {
                last_action_tick = obs.tick;
                return cr::activate_ability(ab_dec.source_entity, ab_dec.ability_id);
            }
        }

        if (best_idx >= 0) {
            const auto& chosen = cands[best_idx];
            last_action_tick = obs.tick;
            if (bot::classify_card(chosen.card_id, chosen.form_code, chosen.cost).is_wincon) {
                last_wincon_tick = obs.tick;
            }
            return cr::play(chosen.slot, chosen.col, chosen.abs_row);
        }

        // Fallback anti-leak safety net: if at >= 9.9 elixir and somehow no candidate beat wait,
        // pick the least bad non-spell play in back!
        if (eff_elixir >= 9.88 && !scored.empty()) {
            const auto& chosen = cands[scored[0].idx];
            last_action_tick = obs.tick;
            return cr::play(chosen.slot, chosen.col, chosen.abs_row);
        }

        return cr::wait();
    }
};

BotBrain g_bot;

}  // namespace

void init(int seat) {
    g_bot.reset(seat);
}

cr::Action decide(const cr::Observation& obs) {
    return g_bot.decide(obs);
}
