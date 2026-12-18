#pragma once
#include "plan.hpp"
namespace river {
void Turn::defend(){
    struct Candidate{ Move a;float gain;};
    vector<Candidate> pool;
    float harm[3]{};
    float initial=project(base,{},0,harm);
    float initial2=project(base,{},1);
    float worst=harm[0]+harm[1]+harm[2];
    for(int l:{0,1})towerLoss[l]=harm[1+l];
    float urgency=cap(worst*.00065f);
    if(harm[0]>0)urgency=max(.75f,urgency);
    float price=1.02f-.09f*urgency-.08f*cap((el-8)/2)-.085f*(mult-1);
    if(ahead&&seconds<30)price-=.23;
    if(must)price+=.20;
    if(worst<125 && el<8.8 && rush[def]<2.5f)return;
    if(worst<390 && el<4.8 && enemy>2.5 && !late && threat[def]<2.2f)return;
    vector<Move> options[4];
    for(int slot=0;slot<4;slot++){
        auto [k,f,c,can]=h[slot];
        // Compare a short wait for an affordable counter against instant
        // responses. Speculative placements are never issued to the referee.
        bool future=!can && c>el && c-el<=.56f*mult && !spell(k) && k!=Unknown;
        if((!can&&!future)||is(k,Pump,Grave,Barrel,Drill,Quake,Poison,Rocket,Lightning,Nado,Freeze,Rage))continue;
        if(spell(k)&&tick-m.spellAt<44)continue;
        if(spell(k)&&!is(k,BarbLog,Delivery)&&swarm[def]<1.15f
            &&!ranged[def]&&worst<2400&&el<7)continue;
        if(db[k].win && !is(k,IceGolem,Giant,EGiant,GG,EGolem,Golem,RamRider)&&!spell(k))continue;
        auto& list=options[slot];
        auto at=[&](int x,int y){
            if(x<0||x>17||y<0||y>16)return;
            if(future){
                if(y>(building(k)?13:14)||y<4)return;
                for(int i=0;i<3;i++)if(base.u[i].hp>0&&dist({x+.5f,y+.5f},base.u[i].p)<(building(k)?2.8f:1.8f))return;
            }else if(!legal(slot,x,y))return;
            for(auto& b:list)if(int(b.p.x)==x&&int(b.p.y)==y)return;
            list.push_back(make(slot,x,y));
        };
        for(int di:{0,1}) {
            int l=def^di;
            if(threat[l]<.12&&!(harm[0]&&di==0))continue;
            int x=l?14:3,dir=l?-1:1;
            auto pos=[&](int dx,int y){at(x+dir*dx,y);};
            if(building(k)){
                pos(4,11);pos(5,10);pos(3,10);pos(4,9);pos(2,12);pos(1,11);pos(5,12);
                pos(3,7);pos(2,13);pos(0,10);pos(5,8);pos(0,13);
            }else if(is(k,Log,BarbLog)){
                for(int y:{5,9,12,2})for(int a:{0,1,-1})pos(a,y);
            }else if(spell(k)){
                for(int y:{7,11,14,9,5})pos(0,y);
            }else if(db[k].range>=3 && k!=Hunter){
                pos(3,9);pos(4,7);pos(-2,9);pos(-2,6);pos(1,10);pos(0,4);
                pos(5,10);pos(3,11);pos(-1,11);pos(2,6);pos(0,12);pos(1,13);
            }else{
                pos(3,11);pos(2,10);pos(0,11);pos(4,12);pos(1,13);pos(5,9);
                pos(0,9);pos(-1,12);pos(0,14);pos(2,8);pos(1,11);pos(-1,8);pos(3,13);
                if(k==Recruits){pos(5,10);pos(5,13);}
            }
        }
        int count=0;
        for(int i=6;i<base.n&&count<5;i++){
            auto& b=base.u[i];if(!b.side||b.p.y>21)continue;
            ++count;
            int x=int(b.p.x),y=int(b.p.y);
            if(spell(k)){
                at(x,y);at(x,y-2);at(x,y-4);at(x,y+1);
            }else if(!building(k)){
                at(x,min(14,y));at(x,min(14,y-2));at(x,min(14,y-4));
                at(x+(x<9?1:-1),min(14,y-1));
            }
        }
    }
    // Interleave cards so unusually crowded battles still see several choices.
    for(unsigned i=0;i<36&&!busy();i++)for(int s=0;s<4;s++)if(i<options[s].size()) {
        auto a=options[s][i];
        float gain=initial-project(base,a,0)-price*a.cost;
        pool.push_back({a,gain});
    }
    sort(pool.begin(),pool.end(),[](auto& a,auto& b){return a.gain>b.gain;});
    int tested[4]{},n=0;
    for(auto& c:pool){
        auto a=c.a;int k=a.k;
        if(n>=20 || tested[a.slot]++>=6)continue;
        n++;
        float b=busy()?c.gain-.25f:initial2-project(base,a,1)-price*a.cost;
        float gain=(b+c.gain)*.5f-.14f*abs(b-c.gain);
        if(a.form==1)gain+=.3;
        if(is(k,Witch,NightWitch,Phoenix,MegaKnight,Furnace,Little,Queen,Mighty,Cracker,IceWiz))gain+=.32;
        if(is(k,Tomb,Hut,Cage))gain+=.45;
        if(spell(k)){
            if(k==BarbLog)gain+=.12;
            else if(k==Delivery)gain-=.28;
            else gain-=swarm[def]>=1.2?.48f:1.38f;
            if(rush[def]>=2.5&&swarm[def]<1.3&&!is(k,Delivery,BarbLog)&&worst<2700)gain-=1.45;
            if(!is(k,Delivery,BarbLog,Log)&&swarm[def]<1.8&&ranged[def]<4.5&&el<5&&worst>750)gain-=.98;
            if(tick-m.played<44)gain-=.50;
            if(!is(k,BarbLog,Delivery)){
                float kills=0;
                bool roll=k==Log;
                float radius=k==Arrows?3.55f:roll?2.2f:2.55f;
                float damage=k==Arrows?588:roll?429:db[k].hit;
                for(int j=6;j<base.n;++j){
                    auto& u=base.u[j];
                    if(!u.side||(roll&&u.air))continue;
                    P q=u.p+motion[j]*1.35f;
                    if(roll?(abs(q.x-a.p.x)>radius||q.y<a.p.y-2||q.y>a.p.y+10):dist(q,a.p)>radius+.45f)continue;
                    if(u.shield<=0&&u.hp<=damage+173)kills+=u.material();
                    if(is(u.k,Sparky,InfernoD,Inferno,Wall,Bats,SkelBarrel))kills+=.64;
                }
                if(kills<.8f&&active[def]<1.35f&&worst<2800)gain-=3.15;
            }
        }else{
            if(building(k)&&rush[def]>1)gain+=is(k,Cannon,Tesla,Inferno,Bomb,Cage)?1.f:.55f;
            if(air[def]>1.1 && db[k].aa && db[k].hit>140)gain+=.75f;
            if(is(k,Magic,Musk,Machine,Queen,Cracker,Cart,Dart,Furnace,Ewiz)&&a.p.y<11.5)gain+=.38;
            if(db[k].fixed&&rush[def]>.5){
                if(a.p.y<8.8f)gain-=.6;
                if(a.p.y>12.4f)gain-=.65;
                if(abs(a.p.x-9)<2.2f&&a.p.y>=9&&a.p.y<=12)gain+=.29;
            }
            if(k==Heal&&active[def]<1.5)gain-=1.6;
            if(k==IceGolem&&active[def]<1.2&&rush[def]>1.9)gain-=.6;
            if(is(k,Goblins,Gang,Army,Skeletons,Spears,Archers,Bats)&&enemy>=2){
                if(m.ready(Arrows)||(m.ready(Log)&&!db[k].air)||((m.ready(Zap)||m.ready(Snow))&&db[k].hp<290))
                    gain-=.27f*a.cost;
            }
            if(is(k,Mini,Hunter,Elites,Guards,Valk,Army,Barbarians,Gang,Prince,Lumber,Little,GK))gain+=.34;
            if(air[def]>1.8 && !db[k].aa&&!building(k))gain-=1.f;
            if(db[k].range>3&&a.p.y>11 && !is(k,Hunter,Ewiz))gain-=.48f;
            if(!building(k)&&a.p.y>12&&minY[def]>16)gain-=.52f;
            if(rush[def]>2.5&&is(k,Elites,Mini,Hunter,Pekka,InfernoD,Army,Barbarians,Lumber))gain+=.65;
            if(is(k,IceGolem,Knight,Valk,Guards)&&rush[def]>1&&minY[def]>12)gain+=.32;
        }
        if(k==Miner)gain-=.7;
        if(m.ready(Barrel)&&is(k,Log,BarbLog,Arrows,Army,Gang)&&enemy>2.75&&worst<950)gain-=.92;
        if(m.ready(Hog)&&is(k,Tesla,Cannon,Bomb,Hut,Inferno)&&enemy>3&&worst<550)gain-=.76;
        if(db[k].win && k!=IceGolem)gain-=.6;
        float reload=el-a.cost;
        if(reload<1.9f&&enemy>4&&worst<900)gain-=.28f*(2-reload);
        if(worst<375 && el<8 && a.cost>=4)gain-=.8;
        if(tick-m.played<44 && worst<1250)gain-=.8;
        if(tick-m.played<50&&spell(k)&&worst<1500&&swarm[def]<2)gain-=.7;
        if(reload<2.5f&&enemy>=3&&worst<950)gain-=.52;
        if(minY[def]>17.9&&worst<1350&&el<8.5&&!building(k))gain-=.6;
        float wait=.08f+.28f*cap((7-el)/4);
        if(urgency>.45)wait-=.24;
        if(el>9.4)wait-=.24;
        if(worst>1000&&k==Cannon)gain+=.25;
        if(gain>wait){
            float score=(gain-wait)*.87f+.32f+urgency*.86f;
            if(h[a.slot].can)choose(a,score);
            else saving=max(saving,score-.48f-(a.cost-el)*.72f/mult);
        }
    }
}
} // namespace river
