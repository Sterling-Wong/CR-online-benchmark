#pragma once

#include "state.hpp"

#include <algorithm>
#include <deque>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace bot {

struct GhostUnit {
    cr::Id card_id = 0;
    double x = kCenterX;
    double own_y = kRiverY;
    int seen_tick = 0;
    int expire_tick = 0;
};

struct OpponentTracker {
    int seat = 0;
    int last_tick = -1;
    double enemy_elixir = 6.0;
    double enemy_pump_accum = 0.0;

    cr::Id last_seq = 0;
    std::set<std::string> seen_native_ids;

    // Ordered list of enemy played card IDs (most recent at back)
    std::vector<cr::Id> play_history;
    std::vector<cr::Id> known_deck;
    std::unordered_map<cr::Id, int> last_played_index; // index in play_history
    std::unordered_map<cr::Id, int> play_count;

    // Recent heavy enemy commitment (for opposite-lane punish)
    int heavy_commit_tick = -1000;
    int heavy_commit_lane = -1;
    double heavy_commit_cost = 0.0;
    cr::Id heavy_commit_card = 0;

    // Hidden / burrowed / airborne enemy units (Miner, Drill, Barrel, Ghost, AQ)
    std::vector<GhostUnit> ghosts;
    int barrel_in_flight_tick = -1000;

    // Track last seen enemy entities (for Ghost stealth memory)
    struct LastSeen {
        std::string name;
        double x = 0.0;
        double own_y = 0.0;
        int tick = 0;
        double hp = 0.0;
    };
    std::unordered_map<cr::Id, LastSeen> prev_enemy_entities;

    void reset(int own_seat) {
        seat = own_seat;
        last_tick = -1;
        enemy_elixir = 6.0;
        enemy_pump_accum = 0.0;
        last_seq = 0;
        seen_native_ids.clear();
        play_history.clear();
        known_deck.clear();
        last_played_index.clear();
        play_count.clear();
        heavy_commit_tick = -1000;
        heavy_commit_lane = -1;
        heavy_commit_cost = 0.0;
        heavy_commit_card = 0;
        ghosts.clear();
        barrel_in_flight_tick = -1000;
        prev_enemy_entities.clear();
    }

    static double ability_cost_by_id(const std::string& aid) {
        if (aid.find("Valkyrie") != std::string::npos || aid.find("Musketeer") != std::string::npos ||
            aid.find("DarkPrince") != std::string::npos || aid.find("ChampGuardian") != std::string::npos ||
            aid.find("Berserker") != std::string::npos) {
            return 3.0;
        }
        if (aid.find("Tombstone") != std::string::npos) return 5.0;
        if (aid.find("Knight_hero") != std::string::npos || aid.find("BalloonHero") != std::string::npos ||
            aid.find("IceWizardHero") != std::string::npos || aid.find("BowlerHero") != std::string::npos ||
            aid.find("MegaMinion") != std::string::npos || aid.find("ElectroWizard") != std::string::npos ||
            aid.find("EliteArcher") != std::string::npos || aid.find("GiantHero") != std::string::npos ||
            aid.find("IceGolemite") != std::string::npos) {
            return 2.0;
        }
        return 1.0; // ArcherQueen, GoldenKnight, MightyMiner, Monk, MiniPekka, BarbLog, Wizard, Goblin
    }

    void update(const cr::Observation& obs) {
        if (last_tick < 0) {
            last_tick = obs.tick;
            enemy_elixir = 6.0;
        } else if (obs.tick > last_tick) {
            const double dt_s = static_cast<double>(obs.tick - last_tick) * 0.05;
            const double mult = obs.elixir_multiplier.value_or(1.0);
            enemy_elixir = std::min(10.0, enemy_elixir + dt_s * mult / 2.8);

            // Check enemy Elixir Collector on board
            int enemy_pumps = 0;
            for (const auto& e : obs.entities) {
                if (e.owner != obs.owner && e.name.find("ElixirCollector") != std::string::npos) {
                    ++enemy_pumps;
                }
            }
            if (enemy_pumps > 0) {
                enemy_pump_accum += dt_s * static_cast<double>(enemy_pumps) / 8.5;
                if (enemy_pump_accum >= 1.0) {
                    const double gain = std::floor(enemy_pump_accum);
                    enemy_pump_accum -= gain;
                    enemy_elixir = std::min(10.0, enemy_elixir + gain);
                }
            }
            last_tick = obs.tick;
        }

        // Prune expired ghosts
        ghosts.erase(
            std::remove_if(ghosts.begin(), ghosts.end(), [&](const GhostUnit& g) {
                return obs.tick >= g.expire_tick;
            }),
            ghosts.end());

        // Process incremental events
        for (const auto& ev : obs.events) {
            if (ev.seq <= last_seq) continue;
            last_seq = ev.seq;

            if (!ev.owner.has_value() || *ev.owner == obs.owner) continue;

            // Deduplicate via native_event_id if present
            std::string native_id;
            if (!ev.data.is_null()) {
                const auto& nid = ev.data.get("native_event_id");
                if (!nid.is_null()) {
                    try {
                        native_id = nid.as<std::string>();
                    } catch (...) {}
                }
            }

            if (ev.event_type == "action_position_revealed") {
                // CRITICAL: GoblinBarrel / Miner / Drill initially arrive with position=null!
                // Create OR update the ghost as soon as position is revealed!
                if (ev.position && ev.card_id) {
                    const cr::Id cid_val = *ev.card_id;
                    const double gx = static_cast<double>((*ev.position)[0]);
                    const double gy = static_cast<double>(obs.own_y((*ev.position)[1]));
                    bool updated = false;
                    for (auto& g : ghosts) {
                        if (g.card_id == cid_val && std::abs(g.seen_tick - ev.tick) <= 80) {
                            g.x = gx;
                            g.own_y = gy;
                            g.expire_tick = std::max(g.expire_tick, obs.tick + 40);
                            updated = true;
                        }
                    }
                    if (!updated && (cid_val == cid::GoblinBarrel || cid_val == cid::GoblinDrill ||
                                     cid_val == cid::Miner || cid_val == cid::Graveyard)) {
                        GhostUnit g;
                        g.card_id = cid_val;
                        g.x = gx;
                        g.own_y = gy;
                        g.seen_tick = obs.tick;
                        g.expire_tick = obs.tick + 40;
                        ghosts.push_back(g);
                    }
                }
                continue;
            }

            if (!native_id.empty()) {
                if (seen_native_ids.count(native_id)) continue;
                seen_native_ids.insert(native_id);
            }

            std::string kind;
            if (!ev.data.is_null()) {
                const auto& kj = ev.data.get("kind");
                if (!kj.is_null()) {
                    try { kind = kj.as<std::string>(); } catch (...) {}
                }
            }

            if (kind == "activate_ability") {
                std::string aid;
                const auto& aj = ev.data.get("ability_id");
                if (!aj.is_null()) {
                    try { aid = aj.as<std::string>(); } catch (...) {}
                }
                const double ac = ability_cost_by_id(aid);
                enemy_elixir = std::max(0.0, enemy_elixir - ac);
                continue;
            }

            if ((ev.event_type == "action_executed" || ev.event_type == "card_revealed") && ev.card_id) {
                const cr::Id id = *ev.card_id;
                const auto* c = cr::cards::find(id);
                const double cost = c ? static_cast<double>(c->base_cost) : 3.0;
                enemy_elixir = std::max(0.0, enemy_elixir - cost);

                const int idx = static_cast<int>(play_history.size());
                play_history.push_back(id);
                last_played_index[id] = idx;
                play_count[id]++;
                if (std::find(known_deck.begin(), known_deck.end(), id) == known_deck.end()) {
                    known_deck.push_back(id);
                }

                // Track TRUE heavy backline commitments (>=6 elixir slow tanks/pumps/Sparky/Recruits behind y>=22500!)
                if (cost >= 6.0 && ev.position) {
                    const double px = static_cast<double>((*ev.position)[0]);
                    const double py = static_cast<double>(obs.own_y((*ev.position)[1]));
                    const bool is_true_heavy =
                        (id == cid::Golem || id == cid::LavaHound || id == cid::ElectroGiant ||
                         id == cid::GoblinGiant || id == cid::Pekka || id == cid::MegaKnight ||
                         id == cid::RoyalRecruits || id == cid::ElixirCollector || id == cid::Sparky ||
                         id == cid::GiantSkeleton);
                    if (is_true_heavy && (py >= 22500.0 || id == cid::ElixirCollector)) {
                        heavy_commit_tick = obs.tick;
                        heavy_commit_lane = lane_of_x(px);
                        heavy_commit_cost = cost;
                        heavy_commit_card = id;
                    }
                }

                // Track burrowed / airborne ambush deployments (even if position is null initially!)
                if (id == cid::GoblinBarrel) {
                    barrel_in_flight_tick = obs.tick;
                }
                if ((id == cid::Miner || id == cid::GoblinDrill || id == cid::GoblinBarrel) && ev.position) {
                    GhostUnit g;
                    g.card_id = id;
                    g.x = static_cast<double>((*ev.position)[0]);
                    g.own_y = static_cast<double>(obs.own_y((*ev.position)[1]));
                    g.seen_tick = obs.tick;
                    g.expire_tick = obs.tick + 45;
                    ghosts.push_back(g);
                }
            }
        }

        // Track Royal Ghost / Archer Queen going invisible on our side
        std::unordered_map<cr::Id, LastSeen> cur_enemies;
        for (const auto& e : obs.entities) {
            if (e.owner == obs.owner || !e.position) continue;
            const int hp_val = entity_effective_hp(e);
            if (hp_val <= 0 || e.entity_kind != "character") continue;
            LastSeen ls;
            ls.name = e.name;
            ls.x = static_cast<double>((*e.position)[0]);
            ls.own_y = static_cast<double>(obs.own_y((*e.position)[1]));
            ls.tick = obs.tick;
            ls.hp = static_cast<double>(hp_val);
            cur_enemies[e.entity_id] = ls;
        }
        for (const auto& [eid, prev] : prev_enemy_entities) {
            if (!cur_enemies.count(eid) && prev.hp > 300.0 && prev.own_y < 19000.0) {
                if (prev.name.find("Ghost") != std::string::npos ||
                    prev.name.find("ArcherQueen") != std::string::npos) {
                    GhostUnit g;
                    g.card_id = prev.name.find("Ghost") != std::string::npos ? cid::RoyalGhost : cid::ArcherQueen;
                    g.x = prev.x;
                    g.own_y = std::max(6000.0, prev.own_y - 1000.0);
                    g.seen_tick = obs.tick;
                    g.expire_tick = obs.tick + 35;
                    ghosts.push_back(g);
                }
            }
        }
        prev_enemy_entities = std::move(cur_enemies);
    }

    // How many cards opponent has played since last playing `card_id` (>= 4 means back in hand!)
    int cards_since_played(cr::Id id) const {
        auto it = last_played_index.find(id);
        if (it == last_played_index.end()) return 99;
        return static_cast<int>(play_history.size()) - 1 - it->second;
    }

    bool known_in_deck(cr::Id id) const {
        return std::find(known_deck.begin(), known_deck.end(), id) != known_deck.end();
    }

    bool likely_in_hand(cr::Id id) const {
        if (!known_in_deck(id)) return false;
        return cards_since_played(id) >= 4;
    }

    bool definitely_out_of_hand(cr::Id id) const {
        if (!known_in_deck(id)) return false;
        return cards_since_played(id) < 4;
    }

    std::vector<cr::Id> predicted_hand() const {
        std::vector<cr::Id> hand;
        for (cr::Id id : known_deck) {
            if (cards_since_played(id) >= 4) {
                hand.push_back(id);
            }
        }
        // Sort by oldest played (most certain to be in hand)
        std::sort(hand.begin(), hand.end(), [&](cr::Id a, cr::Id b) {
            return cards_since_played(a) > cards_since_played(b);
        });
        if (hand.size() > 4) hand.resize(4);
        return hand;
    }

    bool enemy_has_small_spell_ready() const {
        for (cr::Id id : predicted_hand()) {
            const auto r = classify_card(id);
            if (r.is_small_spell) return true;
        }
        return false;
    }

    bool enemy_has_building_ready() const {
        for (cr::Id id : predicted_hand()) {
            const auto r = classify_card(id);
            if (r.is_defensive_building && !r.is_pump) return true;
        }
        return false;
    }

    bool enemy_has_big_spell_ready() const {
        for (cr::Id id : predicted_hand()) {
            const auto r = classify_card(id);
            if (r.is_big_spell) return true;
        }
        return false;
    }

    bool enemy_barrel_threat() const {
        if (!known_in_deck(cid::GoblinBarrel)) return false;
        return cards_since_played(cid::GoblinBarrel) >= 3; // in hand or 1 card away!
    }

    bool enemy_known_card_type_in_deck(bool (*pred)(const CardRole&)) const {
        for (cr::Id id : known_deck) {
            if (pred(classify_card(id))) return true;
        }
        return false;
    }
};

}  // namespace bot
