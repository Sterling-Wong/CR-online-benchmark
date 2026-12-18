#pragma once
#include "sim.hpp"

namespace game {
struct Trace {
    Point p{},vel{};
    int seen=-1000,born=-1000,fired=-1000,still=0,id=-1,lock=-1;
    float health=0,loss=0;
};
struct Cast {
    int k,s,tick,form;
    Point p;
    bool positioned,arrived=false;
};
struct Memory {
    int last=-1,order=0,myLast=-100,lastAbility=-100,ourLane=0;
    int played[Limit]={},when[Limit]={};
    int promise=-1,promiseLane=0,due=0,until=0;
    int lastBlock=-500;
    float pool=6,possible[Limit]={};
    bool mine[Limit]={};
    std::map<cr::Id,Trace> tracks;
    vector<Cast> casts;
    bool hand[Limit]={};
    float mana=0,speed=1;
    int tick=0;
    bool cycled(int k) const {return played[k]==0 || order-played[k]>=4;}
    float likely(int k) const {return cycled(k)?possible[k]:0;}
    void infer() {
        int options=0;
        std::fill(possible,possible+Limit,0.f);
        int known=0;
        for(int x:played)known+=x>0;
        for(auto &deck:decks) {
            int used=0;
            for(int k:deck)used+=played[k]>0;
            if(used!=known)continue;
            ++options;
            for(int k:deck)possible[k]++;
        }
        for(int i=0;i<Limit;i++)
            possible[i]=played[i]?1.f:possible[i]/max(1,options);
    }
    void update(const cr::Observation &o) {
        tick=o.tick;
        mana=float(o.effective_elixir.value_or(0));
        speed=float(o.elixir_multiplier.value_or(1));
        if(last<0) {
            for(auto id:o.own_player().deck)mine[key(id)]=true;
            infer();
        } else pool=min(10.f,pool+(tick-last)*speed*.0178f);
        last=tick;
        std::fill(hand,hand+Limit,false);
        for(auto &p:o.placements)if(p)hand[key(p->visible_card_id.value_or(-1))]=true;
        for(auto &e:o.events) {
            int side=e.owner.value_or(o.owner)!=o.owner;
            if(!e.card_id)continue;
            int k=key(*e.card_id);
            Point p={};
            if(e.position) p={(*e.position)[0]*.001f,o.own_y((*e.position)[1])*.001f};
            if(e.event_type=="action_position_revealed") {
                for(auto it=casts.rbegin();it!=casts.rend();++it)if(it->s==side && it->k==k && !it->positioned) {
                    it->positioned=true; it->p=p;break;
                }
                continue;
            }
            if(e.event_type!="action_executed" && e.event_type!="card_revealed") continue;
            int form=e.data.get("form_code").is_null()?0:int(e.data.get("form_code").number());
            casts.push_back({k,side,tick-5,form,p,bool(e.position)});
            if(side) {
                pool=clamp(pool-db[k].cost,0.f,10.f);
                played[k]=++order;
                when[k]=tick;
                infer();
            } else {
                myLast=tick-25;
                if(wincon(k) && e.position)ourLane=lane(p);
            }
        }
        while(!casts.empty() && casts.front().tick<tick-250)casts.erase(casts.begin());
        for(auto &tower:o.towers) {
            Trace &h=tracks[tower.entity_id];
            float hp=tower.hitpoints.value_or(0);
            h.loss=max(0.f,h.health-hp);
            h.health=hp;
        }
        for(auto &e:o.entities) {
            if(!e.position) continue;
            Point p={(*e.position)[0]*.001f,o.own_y((*e.position)[1])*.001f};
            Trace &h=tracks[e.entity_id];
            if(h.seen<tick-5) {h=Trace{};h.born=tick-5;h.p=p;}
            h.seen=tick;h.id=int(e.entity_id);
            Point diff=p-h.p;
            h.still=diff.norm2()>.005f?0:h.still+5;
            h.vel=h.vel*.34f+diff*2.64f;
            h.p=p;
            float hp=e.hitpoints.value_or(e.max_hitpoints.value_or(0))+e.shield.value_or(0);
            h.loss=max(0.f,h.health-hp); h.health=hp;
            // The EV1 decoy has a different public projectile name.
            // Only project the lane of the real barrel.
            if((e.name=="GoblinBarrelSpell" || e.name=="GoblinBarrelSpell_EV1") && e.owner!=o.owner) {
                for(auto it=casts.rbegin();it!=casts.rend();++it) if(it->k==Barrel && it->s && !it->positioned) {
                    float fraction=(29-p.y)/22.5f;
                    it->p={clamp(9+(p.x-9)/max(.01f,fraction),1.f,17.f),6.5f};
                    break;
                }
            }
        }
    }
};
inline Memory mem;

struct State {
    const cr::Observation &o;
    Board board;
    int id[capacity]={};
    int myHp[3]={4858,4858,7728},oppHp[3]={4858,4858,7728};
    int lead,focus=0;
    float timeLeft,rate,mana,opp;
    bool sudden;
    Point position(const cr::Point &p) const {return {p[0]*.001f,o.own_y(p[1])*.001f};}
    int index(int entity) const {
        for(int i=0;i<board.n;i++) if(id[i]==entity)return i;
        return -1;
    }
    explicit State(const cr::Observation &obs):o(obs) {
        mem.update(o);
        mana=mem.mana; rate=mem.speed;opp=mem.pool;
        timeLeft=o.remaining_ms.value_or(180000)*.001f;
        lead=o.own_player().crowns-o.players[1-o.owner].crowns;
        sudden=o.phase=="overtime";
        for(int s=0;s<2;s++) {
            for(int l=0;l<3;l++) {
                Point p=l==2?orient({9,3},s):towerPos(s,l);
                int i=board.add(l==2?King:Tower,s,p);
                board.u[i].hp=0;
                id[i]=-10-i;
            }
        }
        for(auto &v:o.towers) if(v.position) {
            int s=v.owner!=o.owner;
            Point p=position(*v.position);
            int l=v.tower_kind=="king"?2:lane(p),i=l+3*s;
            Unit &a=board.u[i];
            id[i]=int(v.entity_id);
            a.p=p;a.hp=v.hitpoints.value_or(int(db[a.k].hp));
            a.dead=a.hp<=0;
            if(a.hp<=0 || (l==2 && a.hp<7728))board.awake[s]=true;
        }
        for(int i=0;i<3;i++) {
            myHp[i]=int(board.u[i].hp);
            oppHp[i]=int(board.u[i+3].hp);
        }
        focus=mem.ourLane;
        if(!oppHp[0] || oppHp[1]>0 && oppHp[1]+100<oppHp[0])focus=1;
        if(!oppHp[1] || oppHp[0]>0 && oppHp[0]+100<oppHp[1])focus=0;
        for(auto &e:o.entities) {
            if(!e.position || e.entity_kind=="projectile" || e.entity_kind=="area")continue;
            int s=e.owner!=o.owner;
            Point p=position(*e.position);
            auto &h=mem.tracks[e.entity_id];
            if(e.name=="RamRider" || e.name=="IceWizardHeroFloatingCube" || e.name.starts_with("SpearGoblinGiant") || e.name=="GoblinDrillDig")continue;
            if(e.name=="GiantSkeletonBomb" || e.name=="BalloonBomb" || e.name=="BalloonHero_Bomb" || e.name=="SkeletonContainerNew" || e.name=="BombTowerBomb") {
                int k=e.name=="GiantSkeletonBomb"?GiantSkel:e.name=="BombTowerBomb"?Bomb:e.name=="SkeletonContainerNew"?SkelBarrel:Balloon;
                board.effect(k,s,p,max(0.f,(k==SkelBarrel?.65f:3.f)-(o.tick-h.born)*.05f));continue;
            }
            if(e.hitpoints.value_or(1)<=0)continue;
            int k=lookup(e.name);
            float deploy=e.deployment_runtime?e.deployment_runtime->remaining_native_ms.value_or(0)*.001f:0;
            int form=e.name.find("EV1")!=e.name.npos || e.name.find("ev1")!=e.name.npos ?1:
                     e.name.find("Hero")!=e.name.npos?2:0;
            if(k==Miner && !s && deploy<=0) {
                // Our miner is visible while tunnelling. Model it at the
                // destination via delayed(), never as a second surface unit.
                bool traveling=false;
                for(auto it=mem.casts.rbegin();it!=mem.casts.rend();++it) {
                    if(it->s || it->k!=Miner)continue;
                    traveling=!it->arrived && o.tick-it->tick<65 &&
                              h.born>=it->tick-5 && dist(p,it->p)>.5f;
                    break;
                }
                if(traveling)continue;
            }
            int i=board.add(k,s,p,0,deploy,form);
            if(i<0)break;
            id[i]=int(e.entity_id);
            Unit &v=board.u[i]; const Type &d=db[k];
            v.air=cr::cards::airborne(e.name) || d.air;
            v.building=e.entity_kind=="building" || d.structure;
            v.hp=e.hitpoints.value_or(e.max_hitpoints.value_or(int(d.hp)));
            v.shield=e.shield.value_or(int(v.shield));
            if(k==Cart && v.hp>1320)v.hp-=1320;
            if(k==Knight && form==1 && h.vel.norm2()>.3f)v.armor=max(.6f,deploy+.65f);
            if(e.name=="PhoenixNoRespawn")v.form=3;
            float age=max(0.f,(o.tick-h.born)*.05f-d.deploy);
            if(k==Sparky) v.cd=max(0.f,3.7f-age);
            if(k==Ghost && s)v.hidden=0;
            if(charging(k)) {
                v.run=min(age*d.speed,4.f);
                v.charged=h.vel.norm2()>sq(d.speed*1.22f);
            }
            if(in(k,{Witch,Night,Furnace,Drill,Tomb}) && age>0) {
                float interval=k==Witch?6.5f:k==Drill?3.f:k==Tomb?3.5f:5.f;
                v.spawn=std::fmod(1+interval*20-age,interval);
            }
            if(k==Egg)v.spawn=max(.1f,3.5f-age);
        }
        locks();
        projectiles();
        delayed();
    }

    // Assign locks only after both armies have been collected. Near-contact
    // damage can reveal the phase of a melee attack even without a projectile.
    void locks() {
        for(int i=6;i<board.n;i++) {
            Unit &v=board.u[i];const Type &d=db[v.k];
            auto &h=mem.tracks[id[i]];
            if(v.ready>0 || d.dmg<=0)continue;
            int j=index(h.lock);
            if(j<0 || board.u[j].hp<=0 || dist(v.p,board.u[j].p)>d.reach+board.u[j].r+.45f)
                j=board.target(i);
            if(j<0)continue;
            Unit &b=board.u[j];
            if(dist(v.p,b.p)>d.reach+b.r+.25f)continue;
            float hit=mem.tracks[id[j]].loss;
            if(d.reach<3 && hit>0 && (abs(hit-d.dmg)<4 || abs(hit-2*d.dmg)<5)) {
                h.lock=id[j]; h.fired=o.tick-2;
            }
            float age=max(0.f,(o.tick-h.born)*.05f-d.deploy);
            if(age>.18f && h.still>=10) {
                v.lock=j;
                v.hits=int(min(age,h.still*.05f)/d.period);
                v.cd=d.period*.4f;
                if(v.k==Sparky && age<3.75f)v.cd=max(v.cd,3.75f-age);
            }
        }
    }
    void projectiles() {
        for(auto &e:o.entities) {
            if(e.entity_kind!="projectile" || !e.position || !e.visible_aim)continue;
            int s=e.owner!=o.owner;
            Point p=position(*e.position),q=position(*e.visible_aim);
            int source=-1,b=-1;
            float best=2;
            for(int j=0;j<board.n;j++) if(board.u[j].s!=s && board.u[j].hp>0) {
                float d=(q-board.u[j].p).norm2();
                if(d<best) {best=d;b=j;}
            }
            if(b<0)continue;
            if(e.name.find("TowerPrincessProjectile")!=e.name.npos)source=3*s+lane(q);
            else if(e.name.find("King")!=e.name.npos)source=3*s+2;
            else if(e.name.ends_with("Spell") || e.name.find("Log")!=e.name.npos)continue;
            else {
                float score=8;
                for(int j=6;j<board.n;j++) {
                    auto &a=board.u[j];auto &d=db[a.k];
                    if(a.s!=s || d.reach<3 || d.dmg<=0 || dist(q,a.p)>d.reach+3)continue;
                    float du=dist(p,a.p);
                    if(du<score) {source=j;score=du;}
                }
            }
            if(source<0)continue;
            Unit &a=board.u[source];
            auto &h=mem.tracks[id[source]];
            if(mem.tracks[e.entity_id].born+5==o.tick) {
                h.fired=o.tick-int(20*dist(a.p,p)/12);
                h.lock=id[b];
            }
            if(board.ns<capacity) {
                board.shot[board.ns++]={source,b,dist(p,q)/12,q,db[a.k].dmg};
            }
        }
        for(int i=0;i<board.n;i++) {
            Unit &a=board.u[i];auto &h=mem.tracks[id[i]];
            const auto &d=db[a.k];
            int b=index(h.lock);
            if(b>=0 && o.tick-h.fired<d.period*20+12 && dist(a.p,board.u[b].p)<d.reach+board.u[b].r+.3f) {
                a.lock=b; a.cd=max(.01f,d.period-(o.tick-h.fired)*.05f);
            }
        }
    }
    void delayed() {
        for(auto &p:o.pending_actions) {
            if(!p.card_id || !p.target_grid || p.kind!="play_card")continue;
            int k=key(*p.card_id);
            Point q={(*p.target_grid)[0]+.5f,o.own_row((*p.target_grid)[1])+.5f};
            board.play({k,q,(p.requested_tick-o.tick)*.05f},0);
        }
        for(auto &c:mem.casts) {
            int k=c.k,s=c.s;
            // A revealed miner or drill may already be present even if a
            // distance-based travel estimate still predicts a future spawn.
            if(k==Drill || k==Miner) {
                if(s || c.arrived)continue;
                for(int i=6;i<board.n;i++) {
                    auto &v=board.u[i];
                    if(v.k==k && v.s==s && mem.tracks[id[i]].born>=c.tick-5)c.arrived=true;
                }
                if(c.arrived)continue;
            }
            float age=(o.tick-c.tick)*.05f;
            Point p=c.p;
            if(k==Ghost && s && age<9 && !c.arrived) {
                bool found=false;
                for(int i=6;i<board.n;i++)if(board.u[i].k==Ghost && board.u[i].s==s)found=true;
                if(found)c.arrived=true;
                if(!found) {
                    p.y-=max(0.f,age-1)*1.55f;
                    if(p.y>8.6f && c.positioned)board.add(Ghost,s,p,0,max(0.f,1-age));
                }
            }
            if(!spell(k) && !remote(k))continue;
            if(k==Barrel && s && c.positioned)continue;
            if(!c.positioned && k!=Barrel && k!=Miner && k!=Drill)continue;
            if(!c.positioned && p.x==0)p=towerPos(0,myHp[0]<=myHp[1]?0:1);
            float wait=flight(k,orient(p,s))-age;
            if(wait>-.05f)board.play({k,p,-1-age,c.form},s);
            else if(k==Grave && age<9) {
                int next=max(1,int((age-2)*2)+2);
                if(next<15)board.effect(k,s,p,2+.5f*(next-1)-age,0,next);
            } else if(k==Poison && age<8) {
                board.effect(k,s,p,1+int(age)-age,0,int(age));
            } else if(k==Quake && age<2.9f) {
                int r=int(age+.1f);
                board.effect(k,s,p,.9f+r-age,0,r);
            } else if((k==Log || k==BarbLog) && wait>-(k==Log?2.6f:1.1f)) {
                int start=int(-wait*4)+1;
                board.effect(k,s,p,wait+start*.25f,c.form,start);
            } else if(k==Freeze && age<3.8f) {
                board.blast(s,p,3,0,0,true,3.8f-age);
            } else if(k==Rage && age<5.f) board.effect(k,s,p,0,0,int(age/.75f)+1);
        }
    }
};
} // namespace game

