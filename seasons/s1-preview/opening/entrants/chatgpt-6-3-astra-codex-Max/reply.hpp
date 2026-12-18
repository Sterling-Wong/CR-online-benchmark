#pragma once
#include "state.hpp"
namespace game {

// Plausible replies to an attack, limited to affordable, cycled cards.
// Scores here only rank the moves to search; combat is resolved on Board.
struct Replies {
    struct Option {Move m;float rank,chance;};
    vector<Option> options;
    float exposure=0;
    Replies(const State &st,const Move &m) {
        int k=m.k;
        if(m.ability() || building(k)&&!siege(k) || m.p.y<9 || k==Tornado)return;
        Point p=m.p;
        int l=lane(p);
        float x=laneX(l),h=l?-1:1;
        bool spellCast=spell(k);
        bool drop=remote(k);
        bool big=db[k].hp>2450 || k==Balloon;
        bool air=db[k].air;
        bool group=fragile(k) || db[k].count>1 || k==Barrel || k==Grave || k==SkelBarrel || k==Drill;
        bool pure=db[k].only;
        bool direct=wincon(k);
        if(spellCast && k!=Rage && k!=Freeze)return;
        float delay=1.25f;
        if(!drop && !siege(k))delay+=min(3.f,max(0.f,14-p.y)/max(1.f,db[k].speed));
        if(heavy(k)) delay+=1.f;
        if(k==Miner || k==Drill)delay+=1.65f;
        float budget=st.opp+(delay+.4f)*st.rate*.35f;
        if(budget<.95f)return;
        int available=0;
        for(int j:mem.played)available+=j!=0;
        bool doubtful=available<2;
        auto tryCard=[&](int b,float chance) {
            const Type &d=db[b];
            if(chance<=.01f || d.cost==0 || d.cost>budget+1.f ||
               b==Pump || b==Cage&&air || siege(b) || remote(b) ||
               b==Heal || d.only || b==Rage || b==Freeze || b==Tornado)return;
            float rank=0;
            Point q{};
            float lag=delay;
            if(spell(b)) {
                if((b==Log || b==Quake || b==BarbLog) && air)return;
                if((b==Quake && !siege(k)) || b==Rocket && !siege(k) && k!=Sparky)return;
                float harm=d.dmg;
                if(b==Poison) harm=650;
                if(b==Arrows) harm=588;
                if(b==Quake) harm=1370;
                if(b==Lightning)harm=1690;
                float hp=k==Barrel||k==Drill?323:k==Grave?130:db[k].hp;
                if(harm<hp*.45f && !(b==Zap && (k==Inferno || k==Sparky)))return;
                rank=(min(1.f,harm/hp)*db[k].cost-d.cost*.52f)+(harm>=hp?.8f:0);
                if(k==Barrel || k==Grave || k==Drill)q=towerPos(1,l);
                else if(siege(k)||k==Princess)q=p;
                else q={x,p.y+clamp(db[k].speed*(lag-1+flight(b,orient(p,1))),.5f,max(.5f,23.f-p.y))};
                if(b==BarbLog || b==Log) {
                    q.y=max(17.5f,q.y+2.8f);
                    if(k==Barrel)lag=2.15f;
                }
                if(k==Barrel && b!=Log && b!=BarbLog)lag=2.75f;
            } else if(building(b)) {
                if(drop || siege(k) || k==Princess || air&&!d.aa&&!pure)return;
                rank=(pure?4.7f:2.4f)+.22f*d.cost;
                if(big && b==ITower)rank+=2;
                q={x+3*h,20.5f};
            } else {
                if(!d.aa && air)return;
                if(d.air && k==Princess && !d.aa)return;
                if(k==Princess && !d.air && d.reach<3 && !in(b,{Bandit,Ghost}))return;
                rank=1.65f+min(1.8f,d.dps()*d.count/360);
                if(group && (d.splash>0 || in(b,{Ewiz,Bowler,Magic,EDrag,Cracker})))rank+=2;
                if(antiTank(b) && big)rank+=2;
                if(!db[k].aa && d.air)rank+=.95f;
                if((k==Prince || k==Bandit || k==Pekka || k==Mini) && fragile(b))rank+=1.8f;
                if(db[k].splash>0 && fragile(b))rank-=2.8f;
                if(d.count>1 && (k==EGiant||k==MK))rank-=2;
                if(siege(k) && d.hp>1800)rank+=1.5f;
                if(drop) {
                    q={x+1.5f*h,24.5f};
                    if(b==Valk || b==Ghost)q={x+1.8f*h,25.5f};
                } else if(siege(k))q={x+2*h,17.5f};
                else if(d.reach>=3.5f)q={x+2*h,22.5f};
                else if(!pure && !d.air)q={x+2*h,19.5f};
                else q={x,19.5f};
            }
            rank-=.19f*d.cost;
            if(rank<.25f)return;
            lag=max(lag,(d.cost-st.opp)*2.8f/st.rate);
            if(lag>delay+2.75f)return;
            rank*=.72f+.28f*chance;
            rank-=max(0.f,lag-delay)*.29f;
            options.push_back({{b,q,lag,0,-1,-1,float(d.cost)},rank,chance});
        };
        for(int b=0;b<=Delivery;b++) {
            float prob=mem.likely(b);
            if(prob>.35f)tryCard(b,prob);
        }
        if(doubtful && options.size()<3) {
            for(int b:{Knight,Cannon,Musk,Log,Arrows,Mini})if(mem.possible[b]<.35f && mem.cycled(b))tryCard(b,.3f);
        }
        std::sort(options.begin(),options.end(),[](const Option &a,const Option &b){return a.rank>b.rank;});
        exposure=clip((budget-1)/3.f)*(doubtful?.58f:1.f);
        if(!options.empty() && options.front().chance<.5f)exposure*=.79f;
    }
};
} // namespace game

