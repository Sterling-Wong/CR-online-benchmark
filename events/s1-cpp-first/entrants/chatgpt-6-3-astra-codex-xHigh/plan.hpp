#pragma once
#include "fight.hpp"
#include <chrono>

namespace river {
struct Sight {
    int tick=-100;
    P p;
    float hp=0;
    P vel;
};
struct Notes {
    int chipAt=-200, chipLane=-1,chip=0;
    int combo=-100,focus=-1, focused=-500, then=0, plays=0, played=-200, spellAt=-200, last=Unknown, lane=-1;
    float opp=6;
    int answered=-500, barrel=-300, ghost=-300, grave=-300;
    P barrelP, ghostP, graveP;
    float previous[2]{4858,4858}; int locked[2]{-100,-100};
    float ghostHP=1840; int fade=0,drill=-500;
    P drillP{};
    array<int,Types> shown{}, order{};
    map<cr::Id,Sight> old;
    bool ready(int k)const{return order[k]>0&&plays-order[k]>=4;}
    void update(const cr::Observation& o){
        opp=min(10.f,opp+(o.tick-then)*.0178f*float(o.elixir_multiplier.value_or(1)));
        then=o.tick;
        for(auto& e:o.events){
            if(e.owner!=1-o.owner||!e.card_id)continue;
            int k=key(*e.card_id);
            bool pay=e.event_type=="action_executed"||e.event_type=="card_revealed";
            if(pay){
                opp=max(0.f,opp-db[k].cost);
                shown[k]++; order[k]=++plays;
                if(k==Barrel){barrel=o.tick;barrelP={0,0};}
                if(k==Grave){grave=o.tick;graveP={0,0};}
            }
            if(!e.position)continue;
            P p={(*e.position)[0]*.001f,o.own_y((*e.position)[1])*.001f};
            if(k==Barrel)barrelP=p;
            if(k==Grave)graveP=p;
            if(k==Ghost){ghost=o.tick;ghostP=p;ghostHP=1840;fade=15;}
            if(k==Drill){drill=o.tick;drillP=p;}
        }
    }
};
Notes m;
struct Hand {
    int k=Unknown, form=0;
    float cost=0;
    bool can=false;
};
struct Turn {
    const cr::Observation& o;
    int tick,def=0,aim=0;
    float el,mult,seconds,enemy;
    Hand h[4];
    bool deck[Types]{}, late, overtime, must, ahead, dangerous=false;
    float rush[2]{}, swarm[2]{}, ranged[2]{}, active[2]{}, minY[2]{32,32};
    float push[2]{}, tank[2]{}, threat[2]{}, front[2]{}, pressure[2]{}, towerLoss[2]{};
    float buildingHp[2]{}, air[2]{}, strike[2]{}, back[2]{}, need[2]{};
    World base;
    P motion[World::Max]{};
    float best=0, saving=0;
    cr::Action answer=cr::wait();
    int playK=Unknown,playLane=-1;
    using Clock=chrono::steady_clock;
    Clock::time_point start=Clock::now();
    bool busy()const{return Clock::now()-start>chrono::milliseconds(10);}
    float hp(int side,int lane)const{return base.u[side*3+lane+1].hp;}
    float weakest(int side)const{
        float low=base.u[side*3].hp;
        for(int l:{0,1})if(hp(side,l)>0)low=min(low,hp(side,l));
        return low;
    }
    bool hand(int k)const{for(auto t:h)if(t.k==k)return true;return false;}
    bool legal(int slot,int x,int y)const{return o.is_legal_cell(slot,x,o.own_row(y));}
    Move make(int slot,int x,int y)const{
        auto& t=h[slot];
        return {t.k,slot,t.form,{x+.5f,y+.5f},t.cost};
    }
    void choose(Move a,float score) {
        if(score>best && legal(a.slot,int(a.p.x),int(a.p.y))){
            best=score;answer=cr::play(a.slot,int(a.p.x),o.own_row(int(a.p.y)));
            playK=a.k;playLane=a.p.lane();
        }
    }
    void place(int slot,P p,float score,int tol=2) {
        if(score<=best)return;
        int x=int(p.x),y=int(p.y);
        for(int i=x-tol;i<=x+tol;i++)for(int j=y-tol;j<=y+tol;j++)
            if(i>=0&&j>=0&&i<18&&j<32)choose(make(slot,i,j),score-.11f*((i-x)*(i-x)+(j-y)*(j-y)));
    }
    Turn(const cr::Observation& obs):o(obs),tick(o.tick) {
        m.update(o);enemy=m.opp;
        el=o.effective_elixir.value_or(0);
        mult=o.elixir_multiplier.value_or(1);
        seconds=o.remaining_ms.value_or(180000)*.001f;
        overtime=o.phase!="normal";
        int lead=o.own_player().crowns-o.players[1-o.owner].crowns;
        for(auto id:o.own_player().deck)deck[key(id)]=true;
        for(int i=0;i<4;i++)if(o.placements[i]) {
            auto& t=*o.placements[i];
            h[i]={key(t.effective_card_id.value_or(t.visible_card_id.value_or(0))),t.form_code.value_or(0),
                  float(t.effective_cost.value_or(0)),o.hand_slots[i]};
        }
        for(int s:{0,1}) {
            base.add(King,s,{9,s?29.f:3.f});
            for(int l:{0,1})base.add(Tower,s,s?away(l):home(l));
        }
        // Destroyed towers can disappear entirely from PUBLIC. Keep their
        // geometry, but an absent tower must neither fire nor attract a push.
        for(int j=0;j<6;j++)base.u[j].hp=0;
        for(auto& t:o.towers)if(t.position){
            auto& a=base.u[(t.owner!=o.owner)*3+(t.tower_kind=="king"?0:1+((*t.position)[0]>9000))];
            a.maxhp=t.max_hitpoints.value_or(a.k==Tower?4858:7728);
            a.hp=t.active.value_or(true)?t.hitpoints.value_or(int(a.maxhp)):0;
        }
        for(int l:{0,1}){
            float d=m.previous[l]-hp(0,l);
            if(abs(d-98)<.5||abs(d-425)<.5)m.locked[l]=tick;
            m.previous[l]=hp(0,l);
        }
        for(auto& e:o.entities) {
            if(!e.position||!(e.entity_kind=="character"||e.entity_kind=="building")||base.n>53)continue;
            if(e.max_hitpoints.value_or(99)<=4 || e.name.starts_with("SpearGoblinGiant") || e.name=="IceWizardHeroFloatingCube"||e.name=="RamRider"||e.name=="EliteArcherHero_Dummy")continue;
            int s=e.owner!=o.owner,k=kind(e);
            P p{(*e.position)[0]*.001f,o.own_y((*e.position)[1])*.001f};
            float wait=e.deployment_runtime?e.deployment_runtime->remaining_native_ms.value_or(0)*.001f:0;
            Unit& a=base.add(k,s,p,wait);
            a.hp=e.hitpoints.value_or(e.max_hitpoints.value_or(db[k].hp));a.maxhp=max(1,e.max_hitpoints.value_or(db[k].hp));
            if(s&&siege(k)&&tick-m.locked[p.lane()]<=20)a.target=1+p.lane();
            a.air=cr::cards::airborne(e.name);a.fixed=e.entity_kind=="building";
            if(k==Unknown && a.maxhp<360){a.k=k=Skeletons;}
            a.shield=e.shield.value_or(db[k].shield);
            if(e.name.find("EV1")!=string::npos)a.power=1.16;
            if(e.name.find("Hero")!=string::npos)a.power=1.06;
            auto& prev=m.old[e.entity_id];
            if(tick>prev.tick&&tick-prev.tick<=10){
                auto v=(p-prev.p)*(20.f/(tick-prev.tick));
                if(v.norm()<18)motion[base.n-1]=v*.75f+prev.vel*.25f;
                if(v.norm()<.04&&wait==0)a.cool=.23;
            }
            prev={tick,p,a.hp,motion[base.n-1]};
        }
        // Public hints about incoming delayed summons.
        int age=tick-m.barrel;
        if(age>=0&&age<55){
            for(auto& e:o.entities)if(e.owner!=o.owner&&e.position&&e.name.starts_with("GoblinBarrel")){
                float x=(*e.position)[0]*.001f,y=o.own_y((*e.position)[1])*.001f;
                if(y<28){
                    float guess=clamp(9+(x-9)*22.5f/(29-y),1.5f,16.5f);
                    m.barrelP=home(guess>9);
                    if(age>20)m.barrelP.x=round(guess-.5f)+.5f;
                }
            }
        }
        if(age>=0&&age<53&&m.barrelP.x>0&&m.barrelP.y<14&&m.answered<m.barrel){
            auto p=m.barrelP;
            base.add(Goblins,1,p+P{0,-1.65},(72-age)*.05f);
            base.add(Goblins,1,p+P{1.35f,1.f},(72-age)*.05f);
            base.add(Goblins,1,p+P{-1.35f,1.f},(72-age)*.05f);
        }
        if(tick-m.grave<144&&m.graveP.x>0){
            P p=m.graveP;
            for(int i=0;i<5;i++)base.add(Skeletons,1,p+P{(i%3-1)*2.f,(i%2?2.f:-2.f)},i*.5f+.6f);
        }
        bool ghostVisible=false;
        for(int j=6;j<base.n;j++){
            auto& a=base.u[j];
            if(a.side&&a.k==Ghost){
                m.ghost=tick;m.ghostP=a.p;m.ghostHP=a.hp;m.fade=0;ghostVisible=true;
            }
        }
        // A previously visible ghost may cloak after an engagement. Forget
        // it quickly if it was nearly dead, or we already met it at our tower.
        float travel=max(0,tick-m.ghost-m.fade)*.087f;
        if(!ghostVisible&&m.ghostHP>490&&m.ghostP.y-travel>6.5&&m.ghostP.y>=11){
            float x=laneX(m.ghostP.lane());
            auto& a=base.add(Ghost,1,{x,max(8.6f,m.ghostP.y-travel)});
            a.hp=m.ghostHP;
        }
        ahead=lead>0;
        late=(overtime&&seconds<28)||(lead!=0&&!overtime&&seconds<28);
        must=late&&(lead<0||(overtime&&weakest(0)<weakest(1)));
        for(int i=6;i<base.n;i++){
            const Unit& a=base.u[i];int l=a.p.lane(),k=a.k;
            float v=a.material(),y=a.p.y;
            if(a.side){
                if(a.fixed) {
                    for(int x:{0,1}) if(abs(laneX(x)-a.p.x)<7&&y<24)buildingHp[x]+=a.hp;
                    if(!siege(k)&&k!=Drill)continue;
                }
                float limit=siege(k)?24: k==Princess?19: (db[k].speed>=2?23:20);
                if(y<limit){
                    minY[l]=min(minY[l],y);
                    if(a.hp<540)swarm[l]+=v;
                    if(db[k].range>=3&&!a.fixed)ranged[l]+=v;
                    if(db[k].win||is(k,Prince,Bandit,Elites,Mini,Pekka,Lumber,DarkPrince,Ghost))rush[l]+=v;
                    threat[l]+=v*(db[k].win?1.4f:1.f)*cap((limit+2-y)/5);
                    if(a.air)air[l]+=v;
                    if(y<limit-1||siege(k))dangerous=true;
                }
                pressure[l]+=v*cap((29-y)/7);
            }else if(!a.fixed){
                active[l]+=v*cap((y-5)/5);
                push[l]+=v*cap((y-8)/6);
                if(a.hp>1000 || db[k].win)tank[l]+=a.hp*cap((y-8)/7);
                if(y>16)strike[l]+=v*cap((y-16)/4);
                front[l]=max(front[l],y);
                if(y<=13)back[l]+=v;
            }
        }
        def=threat[1]>threat[0];
        for(int l:{0,1}){
            float life=hp(1,l);
            need[l]=life<=0?-7:(4858-life)*.00245f;
            need[l]+=min(1.7f,push[l]*.42f)+min(.8f,back[l]*.14f);
            need[l]-=min(1.7f,buildingHp[l]*.0008f)+min(1.25f,pressure[l]*.24f);
            if(m.lane==l)need[l]+=.56;
            if(m.focus==l&&tick-m.focused<660)need[l]+=1.25;
            if(life>0&&life<1200)need[l]+=2.8;
            if(hp(0,l)<=0)need[l]-=.5;
        }
        aim=need[1]>need[0];
    }
    float loss(const World& w)const{
        float score=0;
        for(int j=0;j<3;j++){
            float before=base.u[j].hp, after=max(0.f,w.u[j].hp);
            if(before<=0)continue;
            float d=before-after;
            float importance=j==0&&before>4500?.58f:before<2100?1.35f:1.f;
            score+=d*.00245f*importance;
            if(!after)score+=j==0||overtime?11:2.5;
        }
        for(int i=6;i<w.n;i++){
            auto& a=w.u[i];if(a.hp<=0)continue;
            float v=a.material();
            if(a.side){
                score+=v*(a.fixed&&!siege(a.k)?.52f:cap((24-a.p.y)*.16f)*.86f);
            }else {
                float val=a.fixed?.58f:.79f;
                if(a.p.y>17.5f)val*=max(.22f,1-(a.p.y-17.5f)*.105f);
                score-=v*val;
            }
        }
        return score;
    }
    // A mid-point sample rewards timely saves. Two integration steps
    // reduce sensitivity to a single favorable ordering of attacks.
    float project(World w,Move a,int trial,float* dmg=nullptr){
        const float dt=trial?.2f:.25f;
        float total=0;
        int due=trial?6:4;
        if(a.slot>=0 && !h[a.slot].can)
            due+=int(ceil((a.cost-el)*2.81f/(mult*dt)));
        if(is(a.k,Log,BarbLog,Arrows,Fireball,Snow))due+=trial?4:2;
        if(a.k==Delivery)due+=trial?10:8;
        int end=trial?48:38;
        for(int i=0;i<end;i++){
            if(i==due)w.deploy(a);
            w.advance(dt);
            if(i==end/2)total+=loss(w)*.31f;
        }
        if(dmg)for(int j:{0,1,2})dmg[j]=base.u[j].hp-max(0.f,w.u[j].hp);
        return total+loss(w)*.69f;
    }
    void dealWithSiege(){
        for(int i=6;i<base.n;i++){
            Unit& b=base.u[i];
            if(!b.side||!siege(b.k)||b.hp<335||!hp(0,b.p.lane())||dist(b.p,home(b.p.lane()))>13.75)continue;
            int l=b.p.lane();
            bool locked=b.target>=0;
            float defense=0;
            for(int j=6;j<base.n;j++){
                auto& a=base.u[j];
                if(!a.side&&!a.fixed&&dist(a.p,b.p)<8)defense+=a.material();
            }
            if(!locked&&defense>3.5)continue;
            if(tick-m.played<36&&defense>1)continue;
            for(int j=0;j<4;j++)if(h[j].can){
                int k=h[j].k;
                if(is(k,Fireball,Rocket,Poison,Lightning,Quake)){
                    float score=k==Quake?5.1f:k==Rocket?4.55f:k==Fireball?3.1f:2.5f;
                    if(hp(1,l)<=0)score-=.7;
                    if(locked)score+=2;
                    P p=b.p+(away(l)-b.p)*((k==Quake||k==Poison||k==Lightning)?.5f:.38f);
                    place(j,p,score,1);
                }
                if(!spell(k)&&!is(k,Pump,Drill,Tomb,Cage,Hut)){
                    float score=is(k,Hog,RG,Ram,Pigs,RamRider,Mini,Prince,Lumber,Cart,Elites,Musk,Balloon,Magic,Queen)?4:
                                is(k,Knight,IceGolem,Giant,InfernoD,GG,EGiant,Pekka,Mighty,MegaKnight,MinionG,DarkPrince,Barbarians,Valk,Tesla,Cannon)?3.35f:
                                is(k,Miner,Guards,Archers,Minions,Machine,Bandit,Gang,Ghost,GK,Recruits)?2.5f:0;
                    if(score<=0)continue;
                    if(locked&&db[k].hit<=200&&!db[k].win)score-=1.8;
                    P p={laneX(l),14.5f};
                    if(building(k))p.y=13.5;
                    if(k==Miner)p=b.p+P{0,2};
                    place(j,p,score,1);
                }
            }
        }
    }
    void defendDrill(){
        if(tick-m.drill>68 || tick-m.drill<0 || m.drillP.y>11 || tick-m.answered<55)return;
        P target=m.drillP; int l=target.lane();
        if(!hp(0,l))return;
        float nearby=0;
        for(int j=6;j<base.n;j++){
            auto& a=base.u[j];
            if(!a.side && !a.fixed && dist(a.p,target)<2.5f+db[a.k].range*.6f)nearby+=a.material();
        }
        if(nearby>1.9)return;
        for(int s=0;s<4;s++)if(h[s].can){
            int k=h[s].k;
            float bonus=is(k,Valk,DarkPrince,Ghost,Bomber,Demo,Bowler,MegaKnight)?3.3f:
                        is(k,Knight,Gang,Guards,Army,Goblins,Barbarians,Mini,Elites,Lumber,Prince,Mighty,Recruits)?2.7f:
                        is(k,Minions,Bats,Archers,Spears,Hunter,Witch,IceWiz,Fire,Wizard,Cracker,Dragons,Ewiz)?2.25f:0;
            if(!bonus)continue;
            P p=target;
            if(db[k].range>3)p.y+=2;
            place(s,p,bonus+.65f-.09f*h[s].cost);
        }
    }
    bool catchBarrel(){
        int age=tick-m.barrel;
        if(age<0||age>=61||m.answered>=m.barrel)return false;
        if(m.barrelP.x<=0)return age<30;
        int l=m.barrelP.lane();
        if(hp(0,l)<=0)return false;
        int x=clamp(int(m.barrelP.x),2,15);
        for(int k:{Log,Arrows,BarbLog,Delivery,Army,Gang,Guards,Goblins,Fireball,Valk,MegaKnight,Bats,DarkPrince,
                     Recruits,Bomber,Fire,Ice,Spirit,Knight,Lumber,Dart,Princess,Ewiz,Skeletons,Snow,Zap}){
            for(int s=0;s<4;s++)if(h[s].k==k && h[s].can){
                int at=k==Log?25:k==BarbLog?30:k==Arrows?32:k==Fireball?25:k==Delivery?0:spell(k)?35:10;
                if(age<at)return true;
                int y=k==Log?2:k==BarbLog?3:spell(k)?6:is(k,Dart,Princess)?4:8;
                place(s,{x+.5f,y+.5f},10,2);
                if(playK==k){m.answered=tick;return true;}
            }
        }
        return age<40&&el<3;
    }
    void defend();
    void attack();
    // Only pair a bridge attack with a different slot. The first play has
    // already reserved its elixir. Never replay an order still in flight.
    cr::Action follow(){
        if(o.pending_actions.size()!=1||tick-m.combo<60||tick-m.played>22||
           tick-m.played<5||threat[0]+threat[1]>1.3f||ahead)return cr::wait();
        const auto& q=o.pending_actions.front();
        if(q.kind!="play_card"||!q.hand_slot||!q.card_id||!q.target_grid)return cr::wait();
        int k=key(*q.card_id),x=(*q.target_grid)[0],y=o.own_row((*q.target_grid)[1]),l=x>=9;
        if(k!=m.last||y<13||hp(1,l)<=0||pressure[l]>3.1f||buildingHp[l]>700)return cr::wait();
        bool gas=enemy<=3.25||el>enemy+.9;
        float reserve=clamp(enemy*.44f+(mult==1?.42f:-.4f),1.15f,3.45f);
        if(must)reserve=.25;
        for(int s=0;s<4;s++){
            int next=h[s].k;
            if(!h[s].can||s==*q.hand_slot||next==k||el<h[s].cost+reserve)continue;
            bool fit=(k==IceGolem&&next==Hog)||(k==Miner&&next==Wall)
                ||(is(k,Hog,Pigs,Wall,Ram,RG)&&is(next,Ice,Spirit))
                ||(is(k,Ram,Lumber)&&next==Heal&&gas)
                ||(is(k,MinionG,SkelBarrel,Valk)&&next==Bats&&!m.ready(Arrows))
                ||(k==Wall&&next==Barrel&&gas)
                ||(k==Lumber&&is(next,Balloon,Ram)&&gas)
                ||(is(k,Hog,Pigs)&&next==Skeletons&&gas)
                ||(k==GG&&next==Heal&&gas);
            if(!fit)continue;
            if(is(next,Heal,Spirit,Ice)&&tick-q.requested_tick<10)continue;
            int col=l?14:3;
            if(is(next,Hog,Wall,Balloon))col+=l?1:-1;
            int row=next==Barrel?25:next==Bats?13:14;
            if(!legal(s,col,row))continue;
            m.played=m.combo=tick;m.last=next;
            if(spell(next))m.spellAt=tick;
            return cr::play(s,col,o.own_row(row));
        }
        return cr::wait();
    }
    void magic();
    void finishRace();
    void abilities();
    cr::Action run(){
        if(tick<85)return cr::wait();
        if(!o.pending_actions.empty())return follow();
        abilities();
        bool any=false; for(auto t:h)any|=t.can;
        if(any&& !catchBarrel()){
            magic();
            if(dangerous)defend();
            defendDrill();
            dealWithSiege();
            attack();
            finishRace();
            if(saving>best&&best<9)return cr::wait();
        }
        if(best>0){
            m.played=tick;m.last=playK;
            if(tick-m.drill<65&&playLane==m.drillP.lane()&&!spell(playK))m.answered=tick;
            if(spell(playK)){
                m.spellAt=tick;
                if(auto action=get_if<cr::Play>(&answer);action&&playLane>=0){
                    P p={action->cell[0]+.5f,o.own_row(action->cell[1])+.5f};
                    if(db[playK].crown>0 && ((playK==Log&&p.y>=14&&abs(p.x-laneX(playLane))<1.6f)
                            ||dist(p,away(playLane))<=3.0f)){
                        m.chipLane=playLane;m.chip=db[playK].crown;m.chipAt=tick;
                    }
                }
            }
            if(playLane>=0&&primary(playK)){
                m.lane=playLane;
                if(hp(1,playLane)>0){m.focus=playLane;m.focused=tick;}
            }
        }
        return answer;
    }
};
} // namespace river
