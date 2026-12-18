#include "search.hpp"

void init(int) {
    game::setup();
    game::mem=game::Memory{};
}

cr::Action decide(const cr::Observation &obs) {
    using namespace game;
    if(obs.tick<65 || obs.phase=="tiebreaker")return cr::wait();
    // Track every reveal, including steps on which no card can be afforded.
    if(mem.last<0)mem.pool=6+obs.tick*.0178f;
    State state(obs);
    if(obs.pending_actions.size()>1)return cr::wait();
    if(!obs.pending_actions.empty() && obs.pending_actions.front().kind!="play_card")return cr::wait();
    if(!std::any_of(obs.hand_slots.begin(),obs.hand_slots.end(),[](bool b){return b;}) &&
       obs.ability_sources.empty())return cr::wait();
    return Planner(state).run();
}
