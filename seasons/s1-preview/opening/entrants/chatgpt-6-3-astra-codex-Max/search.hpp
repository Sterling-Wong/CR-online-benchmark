#pragma once
#include "reply.hpp"
#include "tactics.hpp"
#include <chrono>

namespace game {
struct Outcome {
    float damage[6]={},fall[6]={},material[2]={},shortDmg[6]={};
};
struct Candidate {
    Move m;
    float prior=0,score=0,hint=0;
    Outcome out;
    int follow=-1,after=0;
};
struct Lane {
    float support=0,air=0,incoming=0,danger=0,building=0;
    float front=0,tank=0,escort=0,enemy=0,swarm=0;
    int closest=-1;
};

inline float worth(const Unit &v) {
    const Type &d=db[v.k];
    float base=d.value;
    if(v.k==Cart)base=4.6f;
    if(v.k==Rider)base=5;
    if(v.k==GG)base=6;
    if(v.k==EGolem)base=4.5f;
    if(v.k==Lava)base=6;
    if(v.k==Golem)base=7;
    if(v.k==Recruits)base=1.25f;
    float ratio=clip(v.health()/(d.hp+d.shield));
    float body=.19f+.81f*std::sqrt(ratio);
    if(v.building && !siege(v.k))body=.15f+.85f*ratio;
    return body*base*(v.form==1?1.24f:1);
}
inline void sample(const Board &b,Outcome &out,float scale) {
    for(int j=6;j<b.n;j++) {
        const Unit &a=b.u[j];
        if(!a.alive(b.t))continue;
        float y=orient(a.p,a.s).y;
        float amount=worth(a);
        if(a.building && !siege(a.k) && a.k!=Drill)amount*=a.k==Pump?1.45f:.72f;
        if(!a.building && y>16)amount*=.83f;
        if(!a.building && y<12 && db[a.k].reach>=4)amount*=1.08f;
        if(a.k==Princess || a.k==Sparky)amount*=1.22f;
        if(orient(a.p,a.s).y>21 && db[a.k].only)amount*=.83f;
        out.material[a.s]+=amount*scale;
    }
}
struct Planner {
    State &st;
    Board forward[6];
    Outcome base;
    Lane side[2];
    float weight[6]={};
    float e,opp,rate,urgency,danger=0,center=0;
    int focus;
    vector<Candidate> choices;
    int steps=48;
    bool delayedBarrel=false;
    int vulnerable=0;
    using Clock=std::chrono::steady_clock;
    Clock::time_point start=Clock::now();

    explicit Planner(State &state):st(state),e(st.mana),opp(st.opp),rate(st.rate),focus(st.focus) {
        urgency=st.sudden?clip((65-st.timeLeft)/55):st.lead<0?clip((55-st.timeLeft)/48):0;
        if(st.lead && st.timeLeft<13)steps=clamp(int(st.timeLeft*4)+1,5,48);
        if(st.sudden && st.timeLeft<12)steps=clamp(int(st.timeLeft*4)+1,5,48);
        vulnerable=st.myHp[0] && (!st.myHp[1]||st.myHp[0]<st.myHp[1])?0:1;
        for(int i=0;i<6;i++) {
            float hp=st.board.u[i].hp;
            float other=st.board.u[(i/3)*3+(i%3==0?1:0)].hp;
            float low=1-clip(hp/4858);
            weight[i]=1+.55f*low*low;
            if(i%3==2)weight[i]=hp<3300?1.85f:st.board.awake[i/3]?(i<3?.95f:.55f):.18f;
            else if(other>0 && other+300<hp)weight[i]*=max(.38f,1-(hp-other)/4900);
            if(hp<=0)weight[i]=0;
        }
        for(int i=6;i<st.board.n;i++) {
            auto &a=st.board.u[i]; if(a.hp<=0)continue;
            auto &ln=side[lane(a.p)];
            float v=worth(a);
            if(a.s) {
                ln.enemy+=v;
                if(a.building && a.p.y<24)ln.building+=v;
                if(a.p.y<20 && !a.building)ln.incoming+=v;
                if(a.air && a.p.y<19)ln.air+=v;
                if(a.health()<600 && a.p.y<19)ln.swarm+=1;
                if(a.building && !siege(a.k) && a.p.y>=16)continue;
                if(ln.closest<0 || a.p.y<st.board.u[ln.closest].p.y)ln.closest=i;
                float near=clip((20-a.p.y)/6.f);
                if(siege(a.k) || a.k==Princess || a.k==RG)near=1;
                ln.danger+=near*v;
            } else if(!a.building) {
                ln.support+=v*clip((a.p.y-6)/6);
                ln.front=max(ln.front,a.p.y);
                if(a.p.y>10 && a.hp>1100 && db[a.k].reach<5.5f)ln.tank+=a.health();
                if(a.p.y>8 && a.p.y<17 && (db[a.k].reach>3 || a.air))ln.escort+=v;
            }
        }
        for(auto &c:mem.casts)if(c.s && c.k==Barrel && !c.positioned && st.o.tick-c.tick<60)delayedBarrel=true;
        if(abs(st.oppHp[0]-st.oppHp[1])<550) {
            auto attack=[&](int l){return side[l].support-.36f*side[l].enemy-.5f*side[l].building;};
            if(attack(1-focus)>attack(focus)+1.7f)focus=1-focus;
        }
        base=roll({},true);
        for(int i=0;i<3;i++)danger+=base.damage[i]*weight[i];
        for(int l:{0,1})center+=side[l].danger;
    }
    // The pass line also saves intermediate boards for aiming spells and
    // for predicting where defenders can meet the approaching enemy.
    Outcome roll(const Move &a,bool record=false,const Move &reply={},const Move &second={}) {
        Board b=st.board;
        b.play(a,0); b.play(reply,1); b.play(second,0);
        Outcome out;
        for(int j=1;j<=steps;j++) {
            b.advance();
            if(record) {
                if(j==4)forward[0]=b;
                if(j==6)forward[1]=b;
                if(j==8)forward[2]=b;
                if(j==10)forward[3]=b;
                if(j==13)forward[4]=b;
                if(j==17)forward[5]=b;
            }
            if(j==16) {
                sample(b,out,.24f);
                for(int l=0;l<6;l++)out.shortDmg[l]=b.dealt[l];
            }
            if(j==28)sample(b,out,.31f);
        }
        if(record && steps<17)for(auto &v:forward)if(v.t==0)v=b;
        sample(b,out,.35f);
        for(int l=0;l<6;l++) {out.damage[l]=b.dealt[l];out.fall[l]=b.falls[l];}
        return out;
    }
    const Board& at(float t)const {
        return forward[t<1.35f?0:t<1.8f?1:t<2.3f?2:t<2.85f?3:t<3.8f?4:5];
    }

    // Find a timed sequence of direct spells on the lowest reachable tower.
    // Reassess as each spell lands and when the next card comes into hand.
    bool hitsTower(const Move &a,Point q) const {
        int k=a.k;
        if(k==Log)return abs(a.p.x-q.x)<=2.8f && q.y>=a.p.y && q.y-a.p.y<11.2f;
        float radius=in(k,{Poison,Arrows,Quake,Lightning})?3.5f:k==Rocket?2:
                     k==Tornado?5.5f:in(k,{Freeze,Rage})?3:2.5f;
        return dist(q,a.p)<radius+1.1f;
    }
    float finishTime(int k,Point q) const {
        float land=1+flight(k,q);
        if(k==Quake)land+=2;
        if(k==Log)land=4.1f;
        if(k==Arrows)land+=.45f;
        if(k==Poison)land+=7.2f;
        return land;
    }
    float burst(const Move &m)const {
        int k=m.k;
        if(!db[k].crown || !spell(k))return 0;
        float urgency=st.sudden||st.lead<0?1.f:.6f;
        float value=0;
        for(int j=3;j<6;j++) {
            auto &v=st.board.u[j];
            if(v.hp<=0 || !hitsTower(m,v.p))continue;
            int hp=int(v.hp);
            float arrival=finishTime(k,v.p);
            if(hp<=db[k].crown) {
                float priority=35 - arrival*.65f - .4f*m.cost;
                if(k==Lightning && hp<430)priority-=1.5f;
                value=max(value,priority);
                continue;
            }
            for(auto &slot:st.o.placements) {
                if(!slot)continue;
                int b=key(slot->visible_card_id.value_or(0));
                if(k==b || !spell(b) || !db[b].crown || hp>db[k].crown+db[b].crown)continue;
                float wait=max(1.25f,(m.cost+db[b].cost-e)*2.81f/rate);
                float eta=max(arrival,wait+finishTime(b,v.p));
                if(eta>9.f || (st.lead!=0 && eta>st.timeLeft && !st.sudden))continue;
                if(!st.sudden && st.lead>=0 && danger>800 && wait>2)continue;
                value=max(value,(14.f-eta)*urgency);
            }
        }
        return value;
    }
    void insert(const Move &a,float hint=0) {
        choices.push_back({a,0,0,hint,{}});
    }
    void units(Move m) {
        int k=m.k;
        const Type &d=db[k];
        bool ranged=d.reach>=3.5f;
        auto cells=st.o.legal_cells(m.slot);
        if(cells.empty())return;
        bool used[32][18]={};
        auto add=[&](Point p) {
            int x=0,y=0;float ds=10000;
            for(auto c:cells) {
                int yy=st.o.own_row(c[1]);
                float dd=sq(c[0]+.5f-p.x)+sq(yy+.5f-p.y);
                if(dd<ds){ds=dd;x=c[0];y=yy;}
            }
            if(used[y][x])return;
            used[y][x]=true;
            m.p={x+.5f,y+.5f};
            insert(m);
        };
        for(int l:{focus,1-focus}) {
            float x=laneX(l),h=l?-1:1;
            auto &ln=side[l];
            if(remote(k)) {
                Point q=st.oppHp[l]?towerPos(1,l):Point{9,29};
                if(!st.oppHp[l] && st.oppHp[1-l]>0 && st.oppHp[2]>2800)continue;
                if(k==Barrel)add(q);
                if(k==Grave)add(q+Point{-h,-.6f});
                if(k==Drill || k==Miner) {
                    add(q-Point{0,2});
                    add(q-Point{2*h,0});
                    add(q+Point{0,2});
                }
                if(k==Miner)for(int i=6;i<st.board.n;i++) {
                    auto &v=st.board.u[i];
                    if(v.s && !v.air && lane(v.p)==l && (v.k==Princess || siege(v.k) || v.k==Pump))add(v.p);
                }
                continue;
            }
            if(k==Pump) {add({x,2.5f});add({9,5.5f});continue;}
            if(!st.myHp[l] && ln.closest>=0 && !wincon(k)) {
                add({x+4*h,6.5f});
                add({x+2*h,6.5f});
                add({x+h,3.5f});
            }
            if(siege(k)) {
                add({x,13.5f});add({x+2*h,13.5f});
            }
            if(building(k)) {
                add({x+4*h,10.5f});add({x+3*h,11.5f});add({x+3*h,12.5f});
                if(ln.closest>=0) {
                    add({x+2*h,9.5f});add({x+h,12.5f});
                    add({x+2*h,10.5f});add({x+5*h,9.5f}); add({x+4*h,9.5f});
                    if(siege(st.board.u[ln.closest].k))add({x,13.5f});
                }
                continue;
            }
            add({x,14.5f});
            if(wincon(k) || k==Princess)add({x-2*h,14.5f});
            if(!st.oppHp[l] && st.oppHp[1-l])add({x+4*h,20.5f});
            if(!wincon(k) || heavy(k) || k==Balloon || k==RG) {
                add({x,2.5f}); add({x+h,10.5f});
                if(ranged)add({x-2*h,9.5f});
            }
            if(ln.closest<0 && ln.danger==0)continue;
            if(ln.closest>=0) {
                const Unit &v=st.board.u[ln.closest];
                if(v.k==Drill && v.p.y<11 && !d.only) {
                    add(v.p);
                    add(v.p+Point{h,-1});
                    add(v.p+Point{-h,-1});
                    add(v.p+Point{0,1});
                }
                if(v.k==Ghost && v.p.y>=11 && !d.only && !d.air)
                    add({x+1.5f*h,10.5f});
            }
            add({x+4*h,11.5f}); add({x+4*h,8.5f});
            add({x,11.5f});
            if(ranged) {
                add({x+3*h,7.5f}); add({x-2*h,6.5f});
                add({x+2*h,12.5f});
            }
            int count=0;
            const Board &future=at(2);
            for(int i=6;i<future.n && count<4;i++) {
                auto &v=future.u[i];
                if(v.s!=1 || v.hp<=0 || v.building || (v.air&&!d.aa&&k!=MK) ||
                    lane(v.p)!=l || v.p.y>19)continue;
                ++count;
                Point q=v.p;
                if(!ranged || in(k,{Ewiz,IceWiz,Hunter})) {
                    add(q);add(q-Point{0,1.2f});
                    add(q+Point{1.65f*h,-.65f});
                    if(q.y<12)add(q+Point{0,1.5f});
                } else {
                    add(q+Point{h*(d.reach*.7f),-d.reach*.6f});
                    add(q-Point{0,d.reach*.8f});
                }
            }
        }
        if(delayedBarrel && !building(k) && !wincon(k)) {
            for(int j=6;j<st.board.n;j++) {
                auto &v=st.board.u[j]; if(v.s && v.k==Goblins && v.appear>0)add(v.p);
            }
        }
    }
    struct Target {float score;Point p;};
    float quality(int k,Point p,float impact) const {
        auto &b=at(impact);
        bool rolling=k==Log || k==BarbLog;
        float score=0;
        float radius=2.5f;
        if(in(k,{Poison,Arrows,Quake,Lightning}))radius=3.5f;
        if(in(k,{Delivery,Freeze,Rage}))radius=3;
        if(k==Rocket)radius=2;
        if(k==Tornado)radius=5.5f;
        for(int j=0;j<b.n;j++) {
            auto &v=b.u[j];
            if(v.hp<=0 || v.appear>impact+.3f)continue;
            if(v.s==0 && k!=Rage)continue;
            if(v.air && (rolling || k==Quake))continue;
            float ds=dist(v.p,p);
            if(rolling) {
                if(j<6 && k==Log && v.p.y-p.y>11.2f)continue;
                if(v.p.y<p.y-.3f || v.p.y>p.y+(k==Log?10.1f:4.6f)+v.r || abs(v.p.x-p.x)>(k==Log?1.95f:1.33f)+v.r*.75f)continue;
                ds=abs(v.p.x-p.x)+max(0.f,v.p.y-p.y)*.16f;
            } else if(ds>radius+v.r*.76f) continue;
            if(j<6) {
                if(j==5 && !b.awake[1] && v.hp>db[k].crown)score-=3;
                else if(j>=3)score+=weight[j]*(db[k].crown/178.f+(k==Freeze?1.5f:0))*(1-.04f*ds);
                continue;
            }
            if(k==Rage && !v.s) {score+=.43f*worth(v);continue;}
            float damage=db[k].dmg;
            if(k==Poison)damage=(v.building || v.p.y<10 || v.p.y>21)?950:550;
            if(k==Quake)damage=v.building?1370:305;
            if(k==Arrows)damage=588;
            if(k==Tornado)damage=185;
            if(k==Rage)damage=290;
            if(k==Lightning)damage=1690;
            float value=worth(v);
            if(k==Freeze)score+=value*.6f;
            float hit=min(damage,v.shield>0?v.shield:v.hp);
            score+=value*hit/max(1.f,v.health())*(1-.06f*ds)+(hit>=v.health()?.15f:0);
            if((k==Zap || k==Snow || k==Lightning) && (ramps(v.k) || v.k==Sparky))score+=1;
        }
        return score;
    }
    void spells(Move m) {
        int k=m.k;
        vector<Target> targets;
        for(auto c:st.o.legal_cells(m.slot)) {
            Point p={c[0]+.5f,st.o.own_row(c[1])+.5f};
            float when=1+flight(k,p);
            if(k==Log || k==BarbLog)when+=.65f;
            if(k==Poison)when+=.6f;
            if(k==Tornado)when+=.35f;
            float hint=quality(k,p,when);
            if(hint>.05f)targets.push_back({hint,p});
        }
        std::sort(targets.begin(),targets.end(),[](Target a,Target b){return a.score>b.score;});
        int begin=int(choices.size());
        for(auto &t:targets) {
            bool fresh=true;
            for(int j=begin;j<int(choices.size());j++) if(dist(choices[j].m.p,t.p)<1.95f)fresh=false;
            if(fresh){m.p=t.p;insert(m,t.score);}
            if(int(choices.size())>=begin+6)break;
        }
        for(int i=3;i<6;i++) {
            if(st.board.u[i].hp<=0 || !db[k].crown)continue;
            Point p=st.board.u[i].p;
            if(k==Log)p.y=14.5f;
            if(st.o.is_legal_cell(m.slot,int(p.x),st.o.own_row(int(p.y)))) {
                m.p=p;insert(m,quality(k,p,1+flight(k,p)));
            }
        }
        if(k==Tornado) {
            for(int l:{0,1})for(float y:{6.5f,10.5f,14.5f,19.5f,24.5f}) {
                m.p={laneX(l)+(l?-3:3),y};
                if(st.o.is_legal_cell(m.slot,int(m.p.x),st.o.own_row(int(y))))insert(m);
            }
        }
    }

    float skill(const Move &m) const {
        auto &v=st.board.u[m.source];
        float enemies=0,close=0;
        for(int j=0;j<st.board.n;j++) {
            auto &u=st.board.u[j];
            if(!u.s || u.hp<=0 || (u.air&&!db[m.k].aa))continue;
            float ds=dist(u.p,v.p)-u.r;
            float power=j<6?3:worth(u);
            if(ds<6.5f)enemies+=power;
            if(ds<3.5f)close+=power;
        }
        switch(m.k) {
            case Queen:return v.hp>190 && enemies>0?2.9f:-2;
            case Monk:return enemies>2 && (v.p.y>16 || close>1)?1.55f:-2;
            case Mini:return v.hp>650 && enemies>0?1.2f:-1;
            case Golden:return enemies>0?.85f:-1;
            case Little:return v.hp>360 && enemies>0?1.25f:-2;
            case Musk:return v.hp>160 && (enemies>=2 || v.p.y>=15)?1.55f:-2;
            case Barbs:return v.hp>=310 && (close>0 || v.p.y>14) && v.p.y<23.5f?1.45f:-2;
            case MegaMinion:{
                if(v.hp<400 || enemies<1)return -2;
                for(int j=6;j<st.board.n;j++) {
                    auto &b=st.board.u[j];
                    if(!b.s || b.hp<500 || b.building)continue;
                    float ds=dist(b.p,v.p);
                    if(in(b.k,{Balloon,Hog,Rider,BigFly,RG,Queen}) && b.p.y<15 &&
                       ds>2.4f && ds<7.4f && v.p.y>b.p.y)return 2.25f;
                }
                return close>4 && e>5?.75f:-1;
            }
            case Valk:return enemies>3 && v.hp>1000 && v.p.y>=14 && v.p.y<=22 ?1.5f:-1;
            case Bowler:return enemies>3 && v.hp>700?.86f:-1;
            case Balloon:return v.p.y>17 && v.hp>400?.8f:-1;
            case Knight:
                if(v.hp>=500 && (close>=3 || (v.p.y>14 && enemies>=3.5f)))return 1.45f;
                return enemies>4?.6f:-1;
            case IceWiz:case Ewiz:return enemies>4?.6f:-1;
            case Magic:return enemies>2 && v.hp>320?1.1f:-1;
            case Mighty:return close>3 && v.hp<1000?.5f:-3;
            default:return close>2?.15f:-1;
        }
    }
    float prior(const Candidate &c) const {
        auto &m=c.m; int k=m.k;
        if(m.ability())return skill(m);
        int l=lane(m.p);
        auto &ln=side[l];
        float y=m.p.y;
        float v=0;
        float pressure=clip(ln.support/5);
        float justDefend=st.lead>0 && st.timeLeft<50;
        if(m.form==1)v+=.42f;
        if(spell(k)) {
            if(k!=Freeze && k!=Rage && k!=Tornado && k!=BarbLog)
                v+=min(1.f,c.hint*.17f);
            if(k==Tornado && c.hint<.5f)v-=.5f;
            if(in(k,{Log,BarbLog}) && mem.likely(Barrel)>.6f && !delayedBarrel)v-=1.45f;
            if(c.hint<3 && !delayedBarrel && mem.likely(Army)>.6f && in(k,{Log,Arrows,Zap,Snow,BarbLog}))v-=.87f;
            if(k==Quake && y>=22 && l==focus)v+=.65f;
            if(k==Rage && ln.support<2)v-=.9f;
            if(k==Rage && y>16 && ln.tank>1350 && ln.support>4)v+=1.15f;
            if(k==Freeze && (ln.support<3 || ln.front<17))v-=1.55f;
            if(k==Rocket && y>19 && c.hint<4 && st.oppHp[l]>1400 && rate<2.f)v-=1.1f;
            if(y>20 && l!=focus)v-=.45f;
            if(y>20 && l==focus && st.oppHp[l]>0 && st.oppHp[l]<1100)v+=.85f;
            float straight=burst(m);
            if(straight>0)return v+straight;
            for(int i=3;i<6;i++) {
                const Unit &tower=st.board.u[i];
                if(tower.hp<=0 || !hitsTower(m,tower.p))continue;
                if(i==5 && !st.board.awake[1])v-=3.2f;
                if(!db[k].crown || (i!=3+focus && i!=5))continue;
                float chip=db[k].crown/220.f;
                bool slow=mem.mine[Grave] || mem.mine[Princess] || mem.mine[Xbow] || mem.mine[Drill];
                float rush=st.sudden && st.timeLeft<50?1.45f:rate>=2?.7f:.32f;
                if(tower.hp<1400)rush+=.72f;
                if(!leadSafe() && danger<650 && (e>6 || rate>1.5f)) {
                    float certainty=clip((c.hint-chip*1.16f)*.75f);
                    if(tower.hp<1100 || (st.sudden && st.timeLeft<24))certainty=1;
                    v+=chip*rush*(slow?1.05f:.64f)*(.18f+.82f*certainty);
                    if(k==Poison && mem.mine[Grave] && c.hint>2)v+=.68f;
                }
                if(c.hint>chip*1.2f+1)v+=min(1.2f,chip*.85f);
                if(tower.hp>1200 && in(k,{Ball,Poison,Rocket,Lightning}) &&
                    c.hint<chip*1.25f+.4f && (e<7 || center>1.5f) && !(st.sudden && st.timeLeft<24))
                    v-=1.f;
            }
            return v;
        }
        if(building(k)) {
            if(k==Pump)return e>=7 && danger<400 && st.o.tick<3100?1.8f:-4.f;
            if(!siege(k) && side[1-l].danger>2.8f && ln.danger<1 && abs(m.p.x-9)>1.25f)v-=1.25f;
            if(!siege(k) && ln.closest>=0) {
                auto &enemy=st.board.u[ln.closest];
                if((enemy.k==Pigs && k==Cannon || enemy.k==Balloon && k==Tomb) &&
                   abs(m.p.x-9)<1 && y<10)v+=1.65f;
                if(enemy.k==Hog && abs(m.p.x-laneX(l))<=3.1f && y>=9 && y<=11.5f)v+=.58f;
                if(enemy.k==Balloon && in(k,{ITower,Tesla}) && abs(m.p.x-laneX(l))<=3.1f)v+=.86f;
            }
            if(siege(k) && y>13) {
                v+=.6f+(l==focus?.6f:-.5f)+pressure*.65f;
                if(e<7 && ln.support<2 && ln.danger<1)v-=1;
            } else {
                if(ln.danger+side[1-l].danger<1.5f && k!=Hut && k!=Cage && k!=Tomb)v-=1.45f;
                if(abs(m.p.x-9)<2.1f && y>=9 && y<=12)v+=.38f;
                if(ln.danger>1)v+=.35f;
            }
            return v;
        }
        if(wincon(k)) {
            v+=l==focus?.65f:-.8f;
            v+=pressure*.88f;
            if(!remote(k))v-=min(1.4f,.33f*ln.building);
            if(ln.tank>1300 && (k==Balloon || remote(k) || k==Wall || k==Hog))v+=.8f;
            if(k==Grave) {
                if(ln.tank<1100 || ln.front<14)v-=3.2f;
                else v+=.85f;
            }
            if(k==Miner && ln.support>1.8f)v+=.7f;
            if(k==Miner && mem.mine[Wall] && e>=5.5f && !justDefend)v+=.9f;
            if(k==Wall && mem.hand[Miner] && e>=5.5f && ln.tank<1100)v-=.75f;
            if(k==Lava && ln.support<1 && rate<1.8f && opp>5 && mem.order==0)v-=1.45f;
            if(heavy(k)) {
                if(y<6 && e>8.2f && !justDefend && ln.danger<3)v+=.95f;
                if(y>13 && ln.escort>1.6f)v+=1.1f;
                if(y>13 && ln.support<1)v-=.65f;
            }
            if(in(k,{Hog,Wall,Barrel,Drill,Pigs}))v+=.46f;
            if(k==RG && ln.support>1.2f)v+=1.25f;
            if(k==Barrel && l==focus && e>5.5f && center<2.5f)v+=.6f;
            if(justDefend)v-=st.timeLeft<18?5:1.2f;
            if(!st.oppHp[l] && st.oppHp[2]>2400)v-=1;
            if(e<4.9f && opp>5 && ln.support<1 && rate<1.8f)v-=.9f;
        } else {
            if(y>12 && l==focus)v+=.22f;
            if(y<=5 && e>8 && !justDefend && m.cost>=2 && !spirit(k))v+=.4f;
            if(y<=5 && l==focus)v+=.12f;
            if(y>12 && ln.tank>=1400 && (db[k].reach>3 || db[k].air))v+=.8f;
            if(y>12 && !ln.danger && !ln.support && !in(k,{Princess,Bandit,Ghost,Prince,Lumber,Ice,ESpirit,Fire,Dart}))v-=.55f;
            if(k==Princess && y>14 && l==focus)v+=.55f;
            if(m.cost<=1 && e>6.5f)v+=.35f;
            if(y>9 && y<14 && ln.danger>1)v+=.22f;
            if(fragile(k) && y>13 && opp>1.8f && (mem.likely(Arrows)+mem.likely(Log)+mem.likely(Zap)>.8f))v-=.7f;
        }
        return v;
    }
    // Compare the attack under several affordable counterplays. Also test
    // the reply on the original board so a threat that already existed is
    // not credited entirely to the new move.
    float counterRisk(const Candidate &c) {
        auto &a=c.m;
        Replies replies(st,a);
        if(replies.options.empty() || replies.exposure<=0)return 0;
        float losses[3]={0,0,0};
        int count=0;
        auto benefit=[&](const Outcome &out) {
            float r=out.material[0]-out.material[1];
            for(int j=0;j<6;j++) {
                float w=j<3?-.0033f:.002f;
                float cap=j<3?1900:2300;
                r+=w*min(cap,out.damage[j])*weight[j];
            }
            return r;
        };
        float startScore=benefit(base);
        float marginal=benefit(c.out)-startScore;
        for(auto &opt:replies.options) {
            Move reply=opt.m;
            float both=benefit(roll(a,false,reply));
            float idle=benefit(roll({},false,reply));
            float net=both-max(idle,startScore-reply.cost*.79f);
            float loss=clamp(marginal-net,-.25f,4.3f)*(.77f+.23f*opt.chance);
            losses[count++]=loss;
            if(count>=3 || timeout())break;
        }
        float severity=*std::max_element(losses,losses+count);
        float average=(losses[0]+losses[1]+losses[2])/max(1,count);
        return replies.exposure*(.43f*severity+.3f*average);
    }
    // A short follow-up is useful only if the combination survives combat.
    // Search a few feasible pairs from hand + preview. Re-score the second
    // play at execution time, after the next public observation.
    float pairing(int a,int b,float y)const {
        if(a==Miner && mem.mine[Wall] && in(b,{Wall,Bats,Spear}))return b==Wall?1.7f:1.25f;
        if(a==Miner && in(b,{Minions,Goblins}))return .85f;
        if(a==IceGolem && b==Hog)return 1.1f;
        if((a==Knight || a==Valk || a==Ghost) && in(b,{Barrel,Wall,Bats,BigFly,Grave}))return .87f;
        if((a==Hog || a==Pigs) && in(b,{Ice,ESpirit,SkelBarrel}))return .75f;
        if(a==Lumber && (b==Balloon || b==Ram))return 1.3f;
        if(a==Lava && b==Balloon)return .96f;
        if(a==Giant && in(b,{Grave,Witch,Zappies}))return 1.1f;
        if(a==Golem && in(b,{Night,Phoenix,Bomber,Dragons,EDrag}))return .92f;
        if(a==EGolem && in(b,{Healer,EDrag,Wizard,Dragons}))return 1.2f;
        if(a==GG && in(b,{Sparky,Ewiz,Dark,MegaMinion}))return .9f;
        if(a==EGiant && in(b,{Baby,Bowler,Ewiz}))return .75f;
        if(a==RG && in(b,{Hunter,Fisher,Ghost,ESpirit}))return .9f;
        if(a==Sparky && b==GG)return 1.25f;
        if(a==Queen && b==Pigs)return .9f;
        if(a==Xbow && in(b,{Knight,Archers,ESpirit}))return .95f;
        if(a==Mortar && in(b,{Gang,SkelBarrel,IceWiz}))return .8f;
        if(a==IceWiz && b==Grave && y>=11)return .55f;
        if(a==Drill && in(b,{Fire,Demo,Knight}))return .9f;
        if(a==Ram && in(b,{Lumber,Ewiz,Bandit,Heal}))return .88f;
        if(a==Rider && in(b,{Ghost,Bandit}))return .77f;
        if(a==Princess && b==Barrel)return .68f;
        if(a==Balloon && b==Freeze)return 1.15f;
        if(a==Balloon && b==Lumber)return 1.02f;
        if(a==Recruits && b==Pigs)return 1.05f;
        return 0;
    }
    float plan(Candidate &c) {
        const Move &m=c.m;
        if(m.ability() || spell(m.k) || e<4.8f || danger>650 || leadSafe() && st.timeLeft<35)return 0;
        int l=lane(m.p),a=m.k;
        int preview=key(st.o.own_player().next_card.value_or(0));
        if(l!=focus && side[l].support<1.5f)return 0;
        if(m.p.y<13 && in(a,{Hog,Wall,Pigs,Balloon,Ram,Rider,RG}))return 0;
        if(m.p.y<8 && !heavy(a) && a!=Sparky && a!=Queen && a!=Recruits)return 0;
        float best=0;
        auto attack=[&](const Outcome &r) {
            float result=r.material[0]-r.material[1];
            for(int j=0;j<3;j++) {
                result+=min(2600.f,r.damage[j+3])*weight[j+3]*.00215f;
                result-=min(1800.f,r.damage[j])*weight[j]*.0036f;
            }
            return result;
        };
        int tested=0;
        for(int b=0;b<=Delivery;b++) {
            if(!mem.hand[b] && b!=preview)continue;
            float score=pairing(a,b,m.p.y);
            if(score<=0)continue;
            float quick=in(a,{Miner,IceGolem,Lumber,Princess,Drill}) && mem.hand[b]?.5f:1.25f;
            float wait=max(quick,(db[b].cost+m.cost-e)*2.81f/rate);
            if(wait>3.2f)continue;
            float x=laneX(l),sign=l?-1:1;
            Point p={x,14.5f};
            if(b==Grave)p={x-sign,24.5f};
            else if(b==Barrel)p={x,25.5f};
            else if(b==Freeze){p={x+sign,23.5f};wait=5;}
            else if(a==Miner && b==Wall)p={x-sign*2,14.5f};
            else if((a==Golem || a==Giant || a==EGolem || a==GG || a==EGiant) && db[b].reach>=3)
                p={x+sign,max(2.5f,m.p.y-3)};
            else if(siege(a))p={x+2*sign,14.5f};
            else if(m.p.y<8)p={x,m.p.y+1};
            else if(db[b].reach>3)p={x+sign*2,12.5f};
            Move second{b,p,wait,0,-1,-1,float(db[b].cost)};
            Outcome duo=roll(m,false,{},second);
            Outcome alone=roll(second);
            float extra=attack(duo)-attack(c.out);
            float synergy=extra-(attack(alone)-attack(base));
            float conversion=(attack(duo)-attack(base))/(db[b].cost+m.cost);
            float value=score*(.45f+clip(.46f*synergy)+.38f*clip(conversion-.7f));
            if(extra<db[b].cost*.55f)value*=.55f;
            if(e<db[b].cost+m.cost+1 && opp>5.3f)value*=.58f;
            if(m.p.y<8)value*=.5f;
            if(value>best) {
                best=value;
                c.follow=b;
                c.after=int(wait*20);
            }
            if(++tested>=3 || timeout())break;
        }
        return best;
    }
    float follow(const Move &m)const {
        if(m.ability() || mem.promise<0 || mem.promise!=m.k || st.o.tick>mem.until ||
           st.o.tick+5<mem.due || danger>650 || mem.promiseLane!=lane(m.p))return 0;
        if(m.p.y<10 && !heavy(m.k))return 0;
        if(m.k==Freeze && side[mem.promiseLane].front<17)return 0;
        if(m.k==Wall && m.p.y<14)return 0;
        return m.k==Wall?2.35f:1.1f;
    }
    // Future defenses are only estimates. The real mask is checked on each turn.
    float holdValue(const Candidate &now) {
        if(e>=7.5f || danger<500 || now.prior>=10 || steps<18)return -100;
        float remaining=0;
        int l=0;
        for(int i=0;i<3;i++) {
            remaining+=now.out.damage[i]*weight[i];
            if(now.out.damage[i]*weight[i]>now.out.damage[l]*weight[l])l=i;
        }
        if(remaining<375 || remaining<danger*.28f || (st.lead<0 && st.timeLeft<15))return -100;
        if(l==2) {
            if(!st.myHp[0])l=0;
            else l=1;
        }
        float x=laneX(l),sign=l?-1:1;
        float result=-100;
        for(auto &slot:st.o.placements) {
            if(!slot)continue;
            int k=key(slot->visible_card_id.value_or(0));
            float cost=slot->effective_cost.value_or(db[k].cost);
            float lag=std::ceil((cost-e)*11.24f/rate)*dt;
            if(lag<=0 || lag>3.7f || db[k].only || remote(k) || k==Pump ||
                in(k,{Poison,Rage,Quake,Lightning,Freeze}))continue;
            auto consider=[&](Point p) {
                Candidate c;
                c.m={k,p,lag,slot->form_code.value_or(0),-1,-1,cost};
                c.out=roll(c.m);
                float score=0;
                for(int j=0;j<3;j++) {
                    score+=(base.damage[j]-c.out.damage[j])*weight[j]*.00515f;
                    if(base.fall[j] && !c.out.fall[j])score+=base.fall[j]<6?4:.5f;
                }
                score+=.77f*((c.out.material[0]-base.material[0])-(c.out.material[1]-base.material[1]));
                result=max(result,score-cost-.32f*lag-.65f);
            };
            if(building(k)) {
                consider({x+sign*3,10.5f});
                consider({x+sign*2,9.5f});
            } else if(spell(k)) {
                consider({x,k==Log||k==BarbLog?6.5f:10.5f});
            } else {
                consider({x+sign,10.5f});
                consider({x+sign*3,8.5f});
                consider({x-sign*2,8.5f});
            }
            if(timeout())break;
        }
        return result;
    }

    float placement(const Candidate &c) const {
        auto &m=c.m;int k=m.k,l=lane(m.p);
        auto &d=db[k];
        auto &ln=side[l];
        if(m.ability() || spell(k))return 0;
        float score=0;
        float after=e-m.cost;
        bool defensive=ln.danger>1 || ln.closest>=0 && ln.incoming>1;
        if(remote(k)) {
            if(k==Barrel && mem.likely(Log)+mem.likely(BarbLog)<.6f && !leadSafe() && e>=5)score+=1.1f;
            if(k==Grave && ln.front>13 && ln.tank>1000 && e>=6 && !leadSafe())score+=1.1f;
            if(k==Miner && (ln.front>16 || (mem.hand[Wall] && e>=6)))score+=.8f;
            return score;
        }
        if(ln.closest>=0 && st.board.u[ln.closest].k==Drill && !d.only && !d.structure &&
           dist(m.p,st.board.u[ln.closest].p)<2.25f && (d.splash>0 || k==Knight))score+=1.05f;
        if(d.hp<=1700 || d.structure) {
            float risk=clip(mem.likely(Ball)+mem.likely(Arrows)*.6f+mem.likely(Poison)+mem.likely(Lightning)+mem.likely(Rocket));
            float stack=0;
            for(int i=6;i<st.board.n;i++) {
                auto &a=st.board.u[i];
                if(a.s || a.hp<=0 || a.health()<240 || db[a.k].value<1.2f)continue;
                float ds=dist(a.p,m.p);
                if(ds<4.5f)stack+=clip((5-ds)/3);
            }
            score-=min(1.1f,stack*.72f)*risk*clip((opp-1.5f)/2);
            if(st.myHp[l] && m.p.y>3.5f && dist(m.p,towerPos(0,l))<4 && d.reach>3)
                score-=.27f*risk;
        }
        if(k==Army && m.p.y>=13 && !defensive)score-=1.8f;
        if(!defensive && mem.likely(Balloon)>.5f && mem.mine[Lava] &&
           k==MegaMinion && opp>=3 && !mem.hand[Tomb] && ln.support<3)score-=1.35f;
        if(k==Tomb && ln.air<=0 && mem.likely(Balloon)>.5f && ln.danger<2.5f)score-=.75f;
        if(k==Valk && ln.swarm>=3 && m.p.y>7)score+=1.1f;
        if(k==Valk && m.p.y>8 && m.p.y<13 && ln.closest>=0 && ln.danger>1)score+=.5f;
        if(k==Valk && m.p.y<7 && !defensive && mem.likely(Army)>.5f)score-=.9f;
        if(k==Lava && m.p.y<5 && e<9.65f && !defensive && rate<2)score-=.95f;
        if(k==Wall && !defensive && m.p.y<14)score-=1.2f;
        if(k==Princess && m.p.y>14 && mem.likely(Army) && mem.hand[Valk]==false)score-=1.1f;
        if(k==Balloon && m.p.y<8 && !defensive)score-=1.7f;
        if(k==RG && m.p.y>14 && ln.building<1 && ln.support>2)score+=1.f;
        if(in(k,{Ram,Rider,Hog,Pigs,RG,Balloon}) && m.p.y>13 && ln.front>=10.5f && ln.front<19) {
            if(ln.support>=2.5f)score+=.84f;
            if(opp<=3.7f)score+=.8f;
        }
        if(ln.danger>1 && !d.only && !d.structure && m.p.y>=8 && m.p.y<=13 &&
            (ln.air<1 || d.aa))score+=.23f;
        if(!d.aa && !d.structure && ln.air>2 && after<3 && ln.danger>2 && m.p.y>=10)score-=.62f;
        if(d.structure && ln.air>1 && d.aa)score+=.38f;
        // Don't give a slow, unanswered column time to reach the princess.
        int other=1-l;
        float far=0;
        if(after<4.8f) {
            for(int i=6;i<st.board.n;i++) {
                auto &a=st.board.u[i];
                if(!a.s || lane(a.p)!=other || a.building || a.hp<=1550 || a.p.y>24)continue;
                if(in(a.k,{GiantSkel,Prince,Pekka,GG,EGiant,Golem,RG,Balloon,Elite,Mini,MK}))
                    far+=clip((25-a.p.y)*.16f)*clip(a.hp/2500);
            }
            if(far>.1f && m.p.y>12 && !leadSafe())score-=min(1.55f,far*.41f*(4.8f-after));
        }
        if(ln.closest>=0 && st.board.u[ln.closest].k==Xbow && m.p.y>12 && abs(m.p.x-laneX(l))<2.4f && !d.air)score+=.9f;
        return score;
    }
    // The first rollout ends while a slow column is still on the bridge.
    // Estimate how much of the next support card can be funded by then.
    float buildup(const Candidate &c,float useful)const {
        auto &m=c.m; int k=m.k;
        if(m.ability() || (leadSafe() && st.timeLeft<35) ||
           ((st.sudden || st.lead) && st.timeLeft<19) || c.prior>9)return 0;
        int l=lane(m.p);
        auto &ln=side[l];
        auto &d=db[k];
        bool quiet=danger<270 && center<1.6f && !delayedBarrel;
        bool tank=in(k,{Pekka,GiantSkel,Sparky,RG,Golem,Lava,GG,Giant,EGiant,Recruits});
        bool back=m.p.y<6 && tank;
        float after=e-m.cost;
        float v=0;
        if(quiet && mem.order==0 && e<9.4f && m.cost>1 && !tank) {
            if(mem.hand[Pekka] || mem.hand[Golem] || mem.hand[GiantSkel] ||
               mem.hand[RG] || mem.hand[Recruits] || mem.hand[GG])v-=1.85f;
        }
        if(quiet && e>=8.6f && back && !ln.building) {
            float cross=2+(15-m.p.y)/max(.9f,d.speed);
            float funds=min(10.f,after+cross*.355f*rate);
            float poor=mem.likely(ITower)+mem.likely(Inferno)+mem.likely(Mighty);
            if(!d.air)poor+=mem.likely(Pekka)*.6f+mem.likely(Army)*.5f;
            if(k==Pekka)poor=mem.likely(Army)+mem.likely(Barbs)+mem.likely(Guards)*.7f;
            float punish=clip(mem.likely(Hog)+mem.likely(Pigs)+mem.likely(Barrel)+
                              mem.likely(Rider)+mem.likely(Balloon)+mem.likely(Wall)+mem.likely(Elite));
            float risk=clip((opp-4)/4)*clip((4.5f-after)/2.5f);
            float growth=clip((funds-3)/4)*clip((e-8.6f)/1.05f);
            float room=1-.52f*clip(poor)*clip(opp/4)-.52f*risk*punish;
            if(k==Pekka || k==GiantSkel || k==RG || k==Recruits || k==Sparky)
                v+=growth*(3.25f*room+.42f);
            else if(k==Golem || k==GG || k==Giant || k==EGiant)
                v+=growth*(2.05f*room+.2f);
            else v+=growth*room*.38f;
            if(l==focus)v+=growth*.4f;
            if(rate<1.5f && m.cost>=7 && d.only && opp>7 && !mem.hand[Bomber] &&
               !mem.hand[Tomb] && !mem.hand[Guards] && !mem.hand[Army] && after<3)
                v-=1.2f*clip((opp-7)/2);
            if(k==Pekka && mem.likely(Pekka))v+=.65f;
        }
        if(!m.ability() && !spell(k) && !d.only && !remote(k) && !d.structure && m.p.y<14) {
            float brawl=0;
            for(int j=6;j<st.board.n;j++) {
                auto &a=st.board.u[j];
                if(!a.s || a.air || a.building || lane(a.p)!=l || a.p.y>22)continue;
                if(a.hp>=1650 || in(a.k,{Rider,Bandit,Prince,Dark,Ghost,Ram})) {
                    float close=clip((22-a.p.y)/5);
                    brawl+=min(1.7f,a.health()/2200)*close;
                }
            }
            if(brawl>=.5f) {
                if(k==Pekka && m.p.y>6)v+=min(3.3f,brawl*2.1f);
                if(k==MK && m.p.y>6)v+=min(2.75f,brawl*1.5f);
                if(in(k,{Prince,GiantSkel,Mini,Barbs,Elite,Recruits}))v+=min(1.55f,brawl*.85f);
            }
        }
        if(quiet && k==MK && m.p.y<8 && e>9 && opp>=7)v-=.55f;
        if(quiet && ln.support<1.5f && !wincon(k) && e<8.8f &&
           (mem.hand[Pekka] || mem.hand[MK]) && m.cost>=3 && after<4 && opp>5)v-=1.28f;
        if(k==Grave && ln.front>=14 && ln.tank>1100 && e>=6) {
            bool poison=mem.likely(Poison)>.6f && opp>=3.2f;
            if(!poison && (ln.front>16 || ln.tank>2000))v+=2.55f;
        }
        if(k==Barrel && e>=4 && danger<320 &&
           mem.likely(Log)+mem.likely(BarbLog)+mem.likely(Arrows)<.55f)v+=.9f;
        if(k==Freeze && ln.front>18 && ln.support>2.4f && m.p.y>20 && c.hint>2.2f)v+=1.1f;
        if(in(k,{Ball,Poison,Lightning,Quake,Arrows}) && m.p.y>16 && !leadSafe() &&
           st.oppHp[focus]>1200 && (!st.sudden || st.timeLeft>32)) {
            float tower=hitsTower(m,towerPos(1,l))?db[k].crown*weight[3+l]/178:0;
            float trade=c.hint-tower;
            float need=m.cost*.58f;
            if(trade<need && ln.tank<1100 && !ln.building)
                v-=min(1.55f,(need-trade)*.74f)*(1-useful);
        }
        return v;
    }
    // Value actual attacks from the hand, particularly those which arrive
    // too late to receive much credit in the 4s and 7s material samples.
    float initiative(const Candidate &c,float saved)const {
        auto &m=c.m;
        if(m.ability() || spell(m.k) || c.prior>9)return 0;
        const int k=m.k,l=lane(m.p);
        const auto &ln=side[l];
        float v=0;
        bool hold=leadSafe() && st.timeLeft<42;
        if(k==Drill && !hold && l==focus && danger<630 && e>=4.8f) {
            float open=clip((e-4.6f)/2.4f);
            float splash=clip(mem.likely(Valk)+mem.likely(Bowler)+mem.likely(Ghost)+
                              mem.likely(MK)*.65f)*clip((opp-1)/2);
            v+=open*(2.1f-1.2f*splash);
            if(m.form==1)v+=.9f;
            if(m.p.y<24.5f && st.oppHp[l])v+=.52f;
            if(ln.support>1.5f && ln.front>13)v+=.38f;
        }
        if(k==Valk) {
            bool splash=ln.swarm>=2 || mem.likely(Army)+mem.likely(Gang)>.7f;
            bool intercept=ln.danger>1 && m.p.y>=7 && m.p.y<=13;
            if(intercept && splash)v+=1.3f;
            if(intercept && ln.closest>=0 && !st.board.u[ln.closest].air)v+=.65f;
            if(ln.escort>1 && m.p.y>11 && m.p.y<=14.5f && e>6)v+=.92f;
            if(!intercept && !hold && e>=8.9f && l==focus && m.p.y<6 && center<1)v+=1.2f;
        }
        if(k==Army && saved<350 && m.p.y>=11) {
            float clear=clip(mem.likely(Valk)+mem.likely(Princess)+mem.likely(Demo)+
                             mem.likely(Log)+mem.likely(Arrows)+mem.likely(Zap));
            v-=1.1f+clear*1.45f*clip(opp/2.4f);
            if(mem.likely(Barrel)>.6f && !delayedBarrel && !mem.hand[Valk])v-=1.45f;
        }
        if(k==Cart && m.p.y<=13 && e>=6 && (ln.danger>1 || ln.support>1))v+=1.15f;
        if(k==Barrel && !hold && danger<350 && l==focus &&
           mem.likely(Log)+mem.likely(BarbLog)+mem.likely(Arrows)<.55f) {
            if(m.form==1)v+=1.2f;
            if(ln.tank>700 || opp<3.25f || e>=8)v+=1.25f;
        }
        return v;
    }
    // Keep a response to fresh siege even when the current push wins its
    // own lane. For spell races, compare guaranteed progress with the cost
    // of attacking through a second defense that is still in rotation.
    float pressure(const Candidate &c,float saved)const {
        const Move &m=c.m;
        int k=m.k,l=lane(m.p);
        if(m.ability() || c.prior>9 || (st.lead<0 && st.timeLeft<9))return 0;
        float v=0;
        for(int j=6;j<st.board.n;j++) {
            auto &a=st.board.u[j];
            if(!a.s || a.k!=Xbow || a.hp<470 || a.p.y>20.25f || a.p.y<16)continue;
            int b=lane(a.p);
            if(!st.myHp[b] || base.damage[b]<400)continue;
            float stop=base.damage[b]-c.out.damage[b];
            float proximity=dist(a.p,m.p);
            if(stop>390 && proximity<7 && !db[k].air)v+=.8f;
            if(a.ready>0 && stop<190 && !db[k].only && !spell(k) && !db[k].air &&
               db[k].hp>1400 && proximity<6.5f)v+=.45f;
            if(stop<160 && proximity>6.5f && e-m.cost<4.1f && !leadSafe())
                v-=1.9f*clip((base.damage[b]-400)/900);
            if(stop>320 && spell(k) && in(k,{Ball,Poison,Lightning,Quake,Rocket}) &&
               proximity<3.55f)v+=.85f;
        }
        if(leadSafe() || saved>380 || st.oppHp[focus]<=0)return v;
        float response=clip(mem.likely(Tesla)+mem.likely(ITower)+mem.likely(Cannon)*.72f+
                            mem.likely(RG)+mem.likely(Quake)*.6f);
        if(k==Xbow && m.p.y>12 && side[l].support<2.7f) {
            if(mem.likely(Xbow)>.55f && opp>=5.1f && e-m.cost<3.6f)v-=2.25f;
            v-=response*clip((opp-2)/3)*1.65f;
            if(opp<=3.75f && !side[l].building && e>=7.4f)v+=1.4f;
        }
        bool control=mem.mine[Xbow] || mem.mine[Mortar] || mem.mine[Grave] ||
                     mem.mine[Rocket] || mem.mine[Drill];
        float locked=clip((st.o.tick-1000)/2100.f)*clip((st.oppHp[focus]-1500)/1600.f);
        if(!control && !locked)return v;
        bool aim=l==focus && hitsTower(m,towerPos(1,focus));
        if(in(k,{Ball,Poison,Rocket,Quake}) && aim && danger<350 && center<2.2f &&
           e-m.cost>=2.75f && (control || st.sudden)) {
            float lead=mem.mine[Xbow]?clip(mem.likely(Xbow)+response):0;
            float progress=.75f*locked+.82f*lead+.62f*clip(rate-1);
            if(st.sudden && st.timeLeft<80)progress+=.5f;
            if(k==Rocket && opp>=5 && rate<2)progress*=.3f;
            if(e>=8 && m.cost<=4 && c.hint>=db[k].crown/174.f+1.f)progress+=.54f;
            v+=min(2.05f,progress);
        }
        if(k==Log && !delayedBarrel && mem.likely(Barrel)<.35f && danger<340 &&
           mem.mine[Xbow] && m.p.y>11) {
            if(aim && c.hint>.9f)v+=.56f;
            if(!aim && c.hint<1.5f && e<8)v-=.52f;
        }
        // Spell-cycle decks need a reliable answer to a bridge attack.
        if(control && mem.likely(Xbow)>.6f && opp>=5 && e-m.cost<3.75f &&
           mem.hand[Tesla] && danger<300 && k!=Tesla && rate<2)v-=.78f;
        return v;
    }
    float reserve(const Candidate &c,float useful)const {
        const auto &m=c.m;
        int k=m.k,l=lane(m.p);
        if(m.ability() || c.prior>9 || useful>.75f || (st.sudden && st.timeLeft<12) ||
           (st.lead<0 && st.timeLeft<24))return 0;
        float left=e-m.cost;
        float score=0;
        float air=mem.likely(Balloon)+mem.likely(BigFly);
        float barrel=mem.likely(Barrel);
        if(barrel>.48f && opp>=1.4f && !delayedBarrel) {
            // Price the risk of cycling the only available barrel defense.
            float target=10;
            for(int b:{Log,BarbLog,Arrows,Gang,Army,Goblins,Valk})
                if(mem.hand[b] && b!=k)target=min(target,float(db[b].cost));
            if(target>9)target=0;
            else target=max(0.f,target-max(0.f,2.6f-opp));
            bool answer=in(k,{Log,BarbLog,Arrows,Gang,Army,Goblins,Valk});
            if(answer && m.p.y>9 && danger<650) {
                float need=(k==Log || k==BarbLog)?2.35f:1.5f;
                score-=need*barrel*(target==0?1.f:.55f);
            }
            if(target>0 && left<target && danger<500 && e<8.8f)
                score-=barrel*min(2.45f,1.1f*(target-left));
        }
        if(!spell(k) && m.p.y>12 && mem.likely(Wall)>.5f && opp>=2 &&
            in(k,{Skeletons,Goblins}) && !side[l].danger && left<3)score-=.95f;
        if(air>.6f && left<3.5f && opp>=4 && !db[k].aa && !spell(k) && danger<470)score-=.7f;
        if(mem.likely(Xbow)>.6f && opp>=5 && danger<400 && left<3.7f && !siege(k)) {
            score-=.6f*clip(4.2f-left);
            if(k==Tesla || k==Knight)score-=.65f;
        }
        if(k==Xbow && m.p.y>12 && e>=8.25f && danger<350 && side[l].building<1) {
            bool guard=mem.hand[Knight] || mem.hand[Archers] || mem.hand[Skeletons];
            if(guard && l==focus && side[l].enemy<2.5f)score+=.8f;
            if(mem.likely(Tesla)>.65f && opp>=4 && side[l].support<2)score-=1.8f;
        }
        return score*(1-useful);
    }
    float economy(const Candidate &c)const {
        auto &m=c.m;int k=m.k;
        bool ability=m.ability();
        float saved=0,soon=0;
        for(int j=0;j<3;j++) {
            saved+=base.damage[j]-c.out.damage[j];
            soon+=base.shortDmg[j]-c.out.shortDmg[j];
        }
        float useful=clip((saved+soon*.7f)/420);
        auto &ln=side[lane(m.p)];
        float after=e-m.cost;
        float aggressive=clip((5-opp)*.33f)+clip((rate-1)*.6f)+urgency;
        float need=4.2f-rate*.5f+min(1.3f,opp*.15f)-min(1.7f,aggressive);
        float score=0;
        bool threats=center>=1.1f || danger>195;
        bool back=m.p.y<=6 && !spell(k) && !remote(k);
        bool attack=wincon(k) || (m.p.y>=13.5f && !building(k)) || spell(k)&&m.p.y>16;
        if(ability)need-=.85f;
        if(attack && ln.support>=4 && ln.front>12)need-=.7f;
        if(heavy(k) && back && e>=9)need-=2.2f;
        float penalty=clamp(need-after,0.f,5.f);
        score-=penalty*(.53f+clip((opp-e)/5.f)*.29f)*(1-useful);
        if(e<7.3f && !threats && ln.support<1 && !ability)score-=.65f*clip((7.3f-e)/2);
        if(mem.order==0 && st.o.tick<200 && !threats && opp>=7 && e<=8.5f && !ability) {
            if(m.cost>=4 && !in(k,{Pump,Princess}))score-=1.f;
            if(attack && m.cost<=3 && !wincon(k) && k!=Princess)score-=.5f;
        }
        if(attack && e<6 && after<3 && !threats && mem.likely(Army)+mem.likely(Barrel)>.5f && opp>2.5f)
            score-=min(1.3f,(3-after)*.6f);
        if(mem.order && opp>2.4f && mem.likely(Barrel)>.6f && mem.mine[Valk] &&
            !delayedBarrel && after<3 && !useful && !leadSafe())score-=.55f;
        if(k==Princess && !threats && mem.likely(Army)>.65f && m.p.y>13)score-=.35f;
        if(st.o.tick-mem.myLast<49 && !ability && (attack || !threats) && e<7)
            score-=.87f*(1-useful)*clip((opp+1)/4);
        if(threats && useful<.25f && danger>500 && after<4)score-=.9f;
        if(attack && !ability && !remote(k) && !spell(k) && !wincon(k) && ln.danger<1 && ln.support<2 && !in(k,{Ghost,Bandit,Prince,Princess}))score-=.72f;
        if(k==Army && !ability && !threats && m.p.y>12)score-=1.4f;
        if(m.cost<=1 && back && e<8 && !threats)score-=.75f;
        if(heavy(k) && back && e>=8.8f && !threats && opp>4 && !leadSafe())score+=1.25f;
        if(wincon(k) && !ability && (m.p.y>13 || remote(k))) {
            if(in(k,{Hog,Pigs,Wall,Rider,Barrel,Drill,RG}) && ln.danger<2)score+=.65f;
            if(ln.support>=2 && ln.front>10 && m.p.y>13)score+=.55f;
            if(!remote(k) && m.p.y<=14.5f && ln.building>1)score-=.52f;
        }
        if((k==Hog || k==Pigs || k==Wall || k==Ram || k==Rider) && m.p.y<13 && useful<.2f)score-=1.55f;
        if(k==Barrel && !mem.likely(Log) && !mem.likely(BarbLog))score+=.55f;
        if(spell(k) && k!=Freeze && k!=Tornado && k!=Rage && k!=BarbLog) {
            if(c.hint<1 && saved<350 && m.p.y<20)score-=.95f;
            if(m.p.y>20 && lane(m.p)==focus && (e>=8.5f || st.sudden || rate>=2)) {
                score+=k==Ball||k==Poison||k==Rocket||k==Quake?1.2f:.35f;
            }
        }
        if(building(k) && !siege(k) && saved>240)score+=.7f;
        if(ability && in(k,{Mini,Queen,Monk,Golden}) && c.prior>0)score+=.9f;
        return score+buildup(c,useful)+reserve(c,useful)+pressure(c,saved)+initiative(c,saved);
    }
    float clockValue(const Candidate &c) const {
        if(st.timeLeft>30 || (!st.sudden && st.lead==0))return 0;
        const Move &m=c.m;
        if(m.ability() || c.prior>9)return 0;
        bool ahead=leadSafe();
        if(st.sudden) {
            int a=8000,b=8000;
            for(int j=0;j<3;j++) {
                if(st.myHp[j]>0)a=min(a,st.myHp[j]);
                if(st.oppHp[j]>0)b=min(b,st.oppHp[j]);
            }
            ahead=a>b+120;
        }
        float closing=clip((30-st.timeLeft)/22);
        float saved=0,pushed=0;
        for(int j=0;j<3;j++) {
            saved+=base.damage[j]-c.out.damage[j];
            pushed+=c.out.damage[j+3]-base.damage[j+3];
        }
        int k=m.k;
        if(ahead) {
            if(saved>110)return closing*.75f;
            if(wincon(k) || (spell(k) && m.p.y>18))return -closing*2.2f;
            return 0;
        }
        auto &d=db[k];
        int l=lane(m.p);
        Point goal=st.oppHp[l]?towerPos(1,l):Point{9,29};
        float eta=1+d.deploy+d.first+max(0.f,dist(goal,m.p)-1.5f-d.reach)/max(.9f,d.speed);
        if(remote(k))eta=1+flight(k,m.p)+(k==Drill?2.f:1.3f);
        if(spell(k))eta=finishTime(k,goal);
        else if(siege(k))eta=k==Mortar?7.5f:5.25f;
        if(eta>st.timeLeft+.4f && pushed<60 && saved<300)return -5*closing;
        if(eta>st.timeLeft*.72f && m.p.y<10 && saved<200)return -2.5f*closing;
        float press=wincon(k)&&lane(m.p)==focus && m.p.y>13 ?1.3f:0.f;
        if(db[k].crown && hitsTower(m,goal) && lane(m.p)==focus)press+=1.6f;
        if(building(k) && !siege(k) && saved<400)press-=1.3f;
        return closing*(press+clip(pushed/500.f));
    }
    // Compare to passing. Early damage is less likely to be countered
    // than late damage, and a destroyed tower changes the objective.
    float utility(const Candidate &c) const {
        const auto &r=c.out; const auto &m=c.m;
        float save=0,push=0,immediate=0,finish=0;
        for(int i=0;i<6;i++) {
            float delta=(r.damage[i]-base.damage[i])*weight[i];
            if(i<3) {
                save-=delta;
                if(base.fall[i] && !r.fall[i])finish+=base.fall[i]<6?5:1;
                if(r.fall[i] && !base.fall[i])finish-=4;
            } else {
                push+=delta;
                immediate+=(r.shortDmg[i]-base.shortDmg[i])*weight[i];
                if(r.fall[i] && !base.fall[i])finish+=(r.fall[i]<5 || opp<1)?4:.65f;
            }
        }
        float mat=(r.material[0]-base.material[0])-(r.material[1]-base.material[1]);
        float reliability=.245f+.34f*clip((4-opp)/4.f)+.08f*urgency;
        float dw=.00535f,aw=.00525f;
        if(st.lead>0 && st.timeLeft<50) {dw*=1.28f;aw*=.5f;}
        if(st.lead<0 && st.timeLeft<28) {dw*=.6f;aw*=1.45f;}
        if(st.sudden) {dw*=1.08f;aw*=1.1f;}
        if(spell(m.k) && m.k!=Freeze && m.k!=Rage && m.k!=Tornado) {
            float guaranteed=min(float(db[m.k].crown),max(0.f,push));
            immediate=max(immediate,guaranteed);
        }
        float aggression=immediate*.85f+(push-immediate)*reliability;
        float fee=m.cost;
        float reserve=max(0.f,3.6f-(e-fee));
        float cost=fee*(rate<1.5f?1.f:.92f);
        cost+=reserve*(save>200?.11f:.33f);
        if(opp>6 && e<6 && save<300)cost+=.4f;
        if(e>9 && !m.ability()) cost-=clip((e-9)/.9f)*1.15f;
        if(st.timeLeft<10 && (st.lead!=0 || st.sudden))cost*=.52f;
        float score=mat+save*dw+aggression*aw+finish+c.prior-cost+economy(c)+clockValue(c);
        if(leadSafe() && save<30 && !m.ability() && st.timeLeft<8)score-=4;
        return score;
    }
    bool leadSafe()const {return st.lead>0 && !st.sudden;}
    bool timeout()const {
        return std::chrono::duration<float,std::milli>(Clock::now()-start).count()>18.f;
    }
    bool canQueue(const Candidate &c)const {
        if(st.o.pending_actions.empty())return true;
        auto &pending=st.o.pending_actions.front();
        if(st.o.tick-pending.requested_tick<5 || c.m.ability())return false;
        int k=key(pending.card_id.value_or(0));
        if(c.m.k==k)return false;
        if(c.prior>9 && spell(c.m.k))return true;
        if(follow(c.m)>0 && c.score>.6f)return true;
        if(danger<520 || c.score<1.1f)return false;
        float saved=0,soon=0;
        for(int i=0;i<3;i++) {
            saved+=(base.damage[i]-c.out.damage[i])*weight[i];
            soon+=base.shortDmg[i]-c.out.shortDmg[i];
        }
        return saved>530 && (soon>145 || saved>1200 || delayedBarrel);
    }
    cr::Action run() {
        if(st.oppHp[focus]>550 && st.oppHp[2]>550) {
            if(auto a=Intercept{st,st.o.tick}.respond(base.damage))return *a;
        }
        if(!st.o.pending_actions.empty() && danger<520 && mem.promise<0 &&
           st.oppHp[focus]>1100 && st.oppHp[2]>1100)return cr::wait();
        for(auto &a:st.o.own_player().abilities) {
            if(std::find(st.o.ability_sources.begin(),st.o.ability_sources.end(),a.source_entity)==st.o.ability_sources.end())continue;
            int i=st.index(int(a.source_entity));
            if(i<6 || mem.lastAbility+20>st.o.tick)continue;
            auto &u=st.board.u[i];
            insert({u.k,u.p,0,u.form,-1,i,float(a.elixir_cost.value_or(1))});
        }
        for(int i=0;i<4;i++) {
            if(!st.o.hand_slots[i] || !st.o.placements[i])continue;
            auto &p=*st.o.placements[i];
            int k=key(p.effective_card_id.value_or(p.visible_card_id.value_or(0)));
            Move m{k,{},0,p.form_code.value_or(0),i,-1,float(p.effective_cost.value_or(db[k].cost))};
            if(k==Unknown || m.cost>e+.0001f) continue;
            if(spell(k))spells(m);
            else units(m);
        }
        for(auto &c:choices)c.prior=prior(c)+placement(c)+follow(c.m);
        std::stable_sort(choices.begin(),choices.end(),[](auto &a,auto &b){return a.prior>b.prior;});
        int best=-1;
        float threshold=e>=9.82f?-15.f:e>=9.35f?-.18f:.19f;
        for(auto &c:choices)c.score=-100;
        for(int i=0;i<int(choices.size());i++) {
            auto &c=choices[i];
            c.out=roll(c.m);
            c.score=utility(c);
            if(!canQueue(c)) {
                c.score=-100;
                if((i%5)==4 && timeout())break;
                continue;
            }
            if(c.score>threshold-2.2f && !timeout() && st.o.pending_actions.empty())c.score+=plan(c);
            if(c.score>threshold){threshold=c.score;best=i;}
            if((i%5)==4 && timeout())break;
        }
        if(best<0)return cr::wait();
        std::stable_sort(choices.begin(),choices.end(),[](auto &a,auto &b){return a.score>b.score;});
        best=0;
        float top=-100;
        for(int i=0;i<min(16,int(choices.size()));i++) {
            auto &c=choices[i];
            if(c.score<top-.08f || timeout())break;
            float risk=counterRisk(c);
            float adjusted=c.score-risk;
            if(adjusted>top){top=adjusted;best=i;}
        }
        if(top>-99 && top<(e>=9.82f?-15.f:e>=9.35f?-.18f:.19f))return cr::wait();
        if(!timeout() && top>-99 && holdValue(choices[best])>top+.24f)return cr::wait();
        auto &m=choices[best].m;
        if(m.ability()) {
            for(auto &a:st.o.own_player().abilities) if(a.source_entity==st.id[m.source]) {
                mem.lastAbility=st.o.tick;
                return cr::activate_ability(a.source_entity,a.ability_id);
            }
        } else if(st.o.is_legal_cell(m.slot,int(m.p.x),st.o.own_row(int(m.p.y)))) {
            mem.promise=choices[best].follow;
            mem.promiseLane=lane(m.p);
            mem.due=st.o.tick+choices[best].after;
            mem.until=mem.due+30;
            return cr::play(m.slot,int(m.p.x),st.o.own_row(int(m.p.y)));
        }
        return cr::wait();
    }
};
} // namespace game
