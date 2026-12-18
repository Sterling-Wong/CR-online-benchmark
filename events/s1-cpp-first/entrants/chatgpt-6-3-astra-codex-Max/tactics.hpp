#pragma once
#include "state.hpp"

namespace game {

// Timing for continuous pulls and rolling spells is finer than the path
// model. Use narrow windows measured in isolated public matches. Coordinates
// are always relative to our end line, including the opposite-lane pull.
struct Intercept {
    State &st;
    int tick;
    int slot(int k) const {
        const auto &o=st.o;
        for(int j=0;j<4;j++)
            if(o.hand_slots[j] && o.placements[j] && st.mana>=db[k].cost &&
               key(o.placements[j]->visible_card_id.value_or(0))==k)return j;
        return -1;
    }
    std::optional<cr::Action> act(int k,int x,int y)const {
        int j=slot(k);
        int row=st.o.own_row(y);
        if(j<0 || !st.o.is_legal_cell(j,x,row))return {};
        mem.lastBlock=tick;
        mem.promise=-1;
        return cr::play(j,x,row);
    }
    bool reinforced(Point p,int ignore=-1)const {
        float dps=0;
        for(int i=6;i<st.board.n;i++) {
            auto &v=st.board.u[i];
            if(v.s || !v.alive(0) || v.k==ignore)continue;
            const auto &d=db[v.k];
            if(dist(v.p,p)<d.reach+1.5f && v.hp>250)dps+=d.dps();
        }
        return dps>475;
    }
    std::optional<cr::Action> barrel(const Cast &c)const {
        int age=tick-c.tick;
        if(age<0 || age>66 || c.p.x<.1f || c.positioned)return {};
        int l=lane(c.p),x=l?14:3;
        Point q=towerPos(0,l);
        if(!st.myHp[l] || abs(q.x-c.p.x)>2.6f || reinforced(q))return {};
        for(auto &prev:mem.casts) if(!prev.s && prev.tick>=c.tick-10 && lane(prev.p)==l &&
                prev.p.y<9 && in(prev.k,{Arrows,Log,BarbLog,Valk,Army,Delivery,Gang,Goblins}))return {};
        for(auto &p:st.o.pending_actions)if(p.card_id &&
                in(key(*p.card_id),{Arrows,Log,BarbLog,Valk,Army,Delivery,Gang,Goblins}))return {};
        for(int k:{Log,BarbLog}) {
            if(slot(k)<0)continue;
            if(age<20)return cr::wait();
            int y=age<=30?3:4;
            if(auto a=act(k,x,y))return a;
        }
        if(slot(Tornado)>=0 && st.myHp[2]>6000 && !st.board.awake[0] && age<50) {
            if(age<35)return cr::wait();
            if(auto a=act(Tornado,l?9:8,5))return a;
        }
        if(age<=40) {
            for(int k:{Gang,Army,Goblins,Valk}) {
                if(slot(k)<0)continue;
                if((k==Valk || k==Goblins) && slot(Arrows)>=0)continue;
                if(auto a=act(k,x,4))return a;
            }
        }
        if(slot(Arrows)>=0) {
            if(age<35)return cr::wait();
            if(auto a=act(Arrows,x,6))return a;
        }
        // Check whether elixir regenerates before the drop window closes.
        if(age<35) {
            float budget=st.mana+(40-age)*.0178f*st.rate;
            for(int k:{Log,BarbLog,Gang,Army,Arrows,Valk,Goblins}) {
                if(mem.hand[k] && st.mana<db[k].cost && budget>=db[k].cost)
                    return cr::wait();
            }
        }
        return {};
    }
    std::optional<cr::Action> meet(const Cast &c)const {
        const int l=lane(c.p),x=l?14:3,sign=l?-1:1;
        int elapsed=tick-c.tick;
        if(elapsed<0 || elapsed>10 || !c.positioned || !st.myHp[l] ||
           abs(c.p.x-laneX(l))>2.7f || !st.o.pending_actions.empty())return {};
        if(c.k==Wall && c.form!=1 && c.p.y>=17 && c.p.y<=18.6f) {
            if(reinforced({laneX(l),11}))return {};
            for(int i=6;i<st.board.n;i++) {
                auto &v=st.board.u[i];
                if(!v.s && v.building && v.hp>350 && dist(v.p,{laneX(l),11})<6)return {};
            }
            for(int k:{Skeletons,Goblins})
                if(auto a=act(k,x-sign,10))return a;
        }
        if(c.k==Drill && c.p.y>=8 && c.p.y<=9.6f && abs(c.p.x-laneX(l))<1.75f &&
           !reinforced(c.p)) {
            for(int k:{Demo,Valk})
                if(auto a=act(k,x+sign,8))return a;
            if(auto a=act(Knight,x+2*sign,8))return a;
        }
        return {};
    }
    std::optional<cr::Action> siegeBlock(const float *damage) const {
        if(slot(Tesla)<0 && slot(ITower)<0)return {};
        for(int j=6;j<st.board.n;j++) {
            auto &v=st.board.u[j];
            if(!v.s || v.k!=Xbow || v.hp<1500 || v.p.y>19.8f || v.ready<=.5f)continue;
            int l=lane(v.p),x=l?14:3;
            if(!st.myHp[l] || damage[1-l]>800 || damage[2]>500)continue;
            bool blocked=false;
            for(int i=6;i<st.board.n;i++) {
                auto &a=st.board.u[i];
                if(!a.s && a.building && a.hp>500 && dist(a.p,v.p)<6.5f)blocked=true;
            }
            if(blocked)continue;
            for(int k:{Tesla,ITower})
                for(int y:{13,14})
                    if(auto a=act(k,x,y))return a;
        }
        return {};
    }
    std::optional<cr::Action> control(const float *base)const {
        if(slot(Tornado)<0 || st.myHp[2]<5400 || st.board.awake[0])return {};
        for(int i=6;i<st.board.n;i++) {
            auto &v=st.board.u[i];
            if(!v.s || !v.alive(0))continue;
            int l=lane(v.p);
            const int pull=l?10:7;
            if(!st.myHp[l] || abs(v.p.x-laneX(l))>2.65f)continue;
            if(v.k==Hog && v.hp>1220 && v.p.y<17.3f && v.p.y>=9.1f && base[l]>430) {
                if(reinforced(v.p) || v.ready>0)continue;
                bool group=false;
                for(int j=6;j<st.board.n;j++) {
                    auto &b=st.board.u[j];
                    if(j!=i && b.s && b.alive(0) && b.p.y<18 && !b.building &&
                       b.hp>=420 && dist(b.p,v.p)<6.5f)group=true;
                }
                if(group)continue;
                if(v.p.y>12.95f) {
                    if(base[1-l]<480 && base[2]<250 && v.stun<=0 && st.mana<9.8f)return cr::wait();
                    continue;
                }
                if(auto a=act(Tornado,pull,5))return a;
            }
            if(v.k==Balloon && v.p.y>=8.2f && v.p.y<=9.95f && v.hp>850 &&
               base[l]>1050 && st.myHp[l]>1050 && !reinforced(v.p)) {
                if(auto a=act(Tornado,pull,5))return a;
            }
            if(v.k==Miner && v.p.y<6.3f && v.hp>1220 && tick<3800 && !reinforced(v.p)) {
                if(auto a=act(Tornado,pull,4))return a;
            }
        }
        return {};
    }
    std::optional<cr::Action> respond(const float *damage) const {
        if(tick-mem.lastBlock<50 || (st.lead<0 && st.timeLeft<13))return {};
        if(st.sudden && st.oppHp[st.focus]<=520)return {};
        for(auto it=mem.casts.rbegin();it!=mem.casts.rend();++it) {
            if(tick-it->tick>65)break;
            if(it->s && it->k==Barrel) {
                if(auto a=barrel(*it)) {
                    if(!std::holds_alternative<cr::Wait>(*a) ||
                       (damage[1-lane(it->p)]<460 && damage[2]<240 && damage[lane(it->p)]<1750))
                        return a;
                }
                break;
            }
        }
        if(st.o.pending_actions.empty()) {
            if(auto a=siegeBlock(damage))return a;
            for(auto it=mem.casts.rbegin();it!=mem.casts.rend();++it) {
                if(tick-it->tick>10)break;
                if(!it->s)continue;
                if(it->k==Wall || it->k==Drill) {
                    if(auto a=meet(*it))return a;
                }
            }
            return control(damage);
        }
        return {};
    }
};
} // namespace game
