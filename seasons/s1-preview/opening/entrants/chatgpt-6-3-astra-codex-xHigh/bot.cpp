// Entry point and proactive planning. Each Turn is a fresh PUBLIC view.
// plan.hpp tracks the match, guard.hpp tests interventions in the fight.hpp
// simulator, and spells.hpp scores spell geometry, tower races and abilities.
#include "guard.hpp"
#include "spells.hpp"
namespace river {
void Turn::attack(){
    // Prefer to defend with live troops, then use the survivors to cover
    // a fresh win condition. Do not keep sending cards down a won lane.
    float danger=towerLoss[0]+towerLoss[1]+towerLoss[2];
    int l=aim,dir=l?-1:1;
    float line=laneX(l);
    float support=push[l],force=support+back[l]*.63f;
    bool money=el>=9.48f, lead=el>enemy+1.8f, cheap=enemy<3.4f;
    bool open=!dangerous||danger<300;
    bool finish=late&&must;
    bool lock=ahead&&(seconds<57&&!overtime);
    bool chain=(support>1.7f||tank[l]>1350)&&front[l]<23;
    bool tankLead=tank[l]>1300&&front[l]>12.5;
    float budget=clamp(enemy*.54f+.6f-.6f*(mult-1),1.35f,4.7f);
    if(pressure[1-l]>2.2f)budget+=1;
    if(m.ready(Barrel)&&!hand(Log)&&!hand(BarbLog)&&enemy>=2.7)budget=max(3.1f,budget);
    if(finish)budget=0;
    bool recent=tick-m.played<62;
    bool buildingUp=buildingHp[l]>630;
    if(lock&&el<9.45)return;
    if(tick-m.played<33&&!money&&!finish&&mult<2.5)return;
    if(!money&&!finish&&!open&&danger>=900)return;
    if(!money&&!finish&&el<4&&enemy>2.5&&mult==1&&!tankLead)return;
    if(dangerous&&danger>320&&!money&&!finish)return;
    float threshold=money?0.f:el>8.6f?.38f:1.05f;
    if(finish)threshold=.15;
    // After a tower falls a pocket near the river becomes legal. Search the
    // mask directly to account for unit footprints and occupied tiles.
    bool pocket=hp(1,1-l)<=0&&hp(1,l)>0;
    auto send=[&](int s,float score,float y,float dx=0,int tolerance=2){
        if(score<=threshold)return;
        float v=score-threshold;
        if(!money&&!finish&&dangerous)v-=min(.8f,danger*.001f);
        int k=h[s].k;
        if(pocket&&y>=13.4f&&!building(k)&&!direct(k)&&!spell(k)
            &&(primary(k)||db[k].range>3.7f||is(k,Mini,Bandit,Prince,Elites,Lumber,Ghost,Queen))){
            int col=l?8:9;
            for(int j=22;j>=18;j--)if(legal(s,col,j)){
                choose(make(s,col,j),v+.47f);
                break;
            }
        }
        place(s,{line+dir*dx,y},v,tolerance);
    };
    bool charging=false;
    for(auto t:h)if(primary(t.k)&&t.can)charging=true;
    for(int s=0;s<4;s++){
        auto [k,f,c,can]=h[s];if(!can)continue;
        float rest=el-c, evo=f==1?.48f:0.f;
        bool commit=money||finish||lead||cheap||el>=8.45||chain;
        bool response=rest>1.45||enemy<3||finish||support>=3.2||mult>=2;
        if(!response&&!money&&!finish&&c>=3)continue;
        if(!finish&&enemy>2.75&&hand(Log)&&m.ready(Barrel)&&k==Log)continue;
        if(!finish&&!money&&enemy>3&&m.ready(Barrel)&&is(k,Army,Gang,Arrows,BarbLog)&&!hand(Log))continue;
        if(!money&&!finish&&rest<budget-.45f&&mult==1&&!tankLead&&!cheap)continue;
        if(dangerous&&!finish&&rest<2.7&&!money&&threat[def]>1.5)continue;
        if(recent&&primary(m.last)&&!finish&&rest<max(3.f,budget)&&!tankLead)continue;
        if(recent&&spell(m.last)&&!finish&&rest<3.1&&enemy>=2.3&&mult<2)continue;
        if(!finish&&!money&&threat[def]>1.55f&&def!=aim&&rest<3.2f&&enemy>=1.8)continue;
        if(!finish&&recent&&c>=3&&pressure[l]>=3.2&&rest<2.8&&mult<2)continue;
        float score=0;
        if(direct(k)){
            float tanking=tank[l];
            bool protectedPush=(tanking>950&&front[l]>14.2)||strike[l]>1.8;
            if(k==Grave){
                if(!protectedPush&&!finish&&(!money||force>0))continue;
                if(!finish&&front[l]<13&&force>0)continue;
                score=protectedPush?3.6f:1.05f;
                if(front[l]>23)score-=1.4;
                send(s,score,25.5,-1);
            }else{
                if(!commit&&el<7)continue;
                score=1.15f+evo+(.75f*protectedPush)+.68f*cheap+.35f*lead+.38f*money;
                if(k==Barrel&&m.ready(Log)&&!protectedPush&&!money)score-=.45;
                if(k==Miner&&hand(Wall))score+=1.25;
                if(k==Miner&&!chain&&!cheap&&hp(1,l)>1100)score-=hand(Wall)?.6f:1.1f;
                if(k==Miner&&chain&&front[l]>12&&active[l]>=2.5)score+=1;
                if(k==Drill)score+=.46;
                if(k==Barrel)score+=.63;
                if(finish||hp(1,l)<800)score+=.6;
                if(k==Barrel)send(s,score,25.5,(m.ready(Log)&&!cheap&&tick%3==0)?-1:0);
                if(k==Miner)send(s,score,tick%20?25.5:26.5,-2);
                if(k==Drill)send(s,score,26.5,-2);
            }
            continue;
        }
        if(spell(k)){
            if(!money)continue;
            if(k==BarbLog)send(s,.81,14.5);
            if(k==Log)send(s,.71,14.5);
            if(db[k].crown>0&&!is(k,Log,Freeze,Nado,Rage)){
                score=hp(1,l)<2.2f*db[k].crown&&mult>=2?1.85f:(hp(1,l)<1100||overtime)?.94f:.18f;
                send(s,score,25.5);
            }
            continue;
        }
        if(siege(k)){
            if(k==Xbow&&el<9.55&&enemy>5.5&&!chain&&!finish)continue;
            if(el>=9||finish||lead||chain){
                score=2.22f+evo+(support>2?.86f:0.f)-min(1.05f,pressure[l]*.35f);
                if(buildingUp)score-=.64;
                if(k==Xbow&&enemy>=5&&force<1&&!lead&&!finish)score-=.66;
                send(s,score,13.5,1);
            }
            continue;
        }
        if(building(k)){
            if(k==Pump&&el>9.1&&seconds>50&&!dangerous)place(s,{8.5,4.5},1.74);
            if(money&&k!=Pump)send(s,is(k,Hut,Tomb,Cage)?.83f:.32f,10.5,4);
            continue;
        }
        if(primary(k)){
            bool slow=is(k,Golem,EGiant,GG,Giant,Lava);
            bool pair=(k==Balloon&&(hand(Lumber)||deck[Lava]))||
                      (k==GG&&hand(Sparky))||(k==EGolem&&hand(Healer));
            if(!commit&&!finish&&el<7.95)continue;
            if(slow&&!money&&el<8.6&&!chain&&!lead&&!finish)continue;
            if(slow&&pressure[1-l]>2&&mult==1&&!chain&&!finish)continue;
            if(!slow&&rest<2&&!lead&&!cheap&&!finish&&!chain&&mult==1)continue;
            score=1.54f+evo+lead*.45f+cheap*.42f+min(1.32f,support*.42f);
            if(k==Balloon&&!chain&&!cheap&&pair)score-=.86;
            if(k==Balloon&&tankLead)score+=1.2;
            if(k==GG&&hand(Sparky)&&!chain)score-=.36;
            if(k==GG&&force>1)score+=.6;
            if(k==Golem&&hand(NightWitch)&&!chain)score-=.56;
            if(k==EGolem&&hand(Healer)&&!chain)score-=.7;
            if(k==Hog&&hand(IceGolem)&&!chain&&el>=8.9f)score-=.65;
            if(is(k,Wall,Hog,Pigs,Ram,SkelBarrel,MinionG)&&enemy<3.4&&rest>1.5&&pressure[l]<2.8)score+=1;
            if(k==Wall&&hand(Miner)&&!chain)score-=.45;
            if(k==MinionG&&hand(Bats)&&el>8)score+=.77;
            if(k==Wall&&m.last==Miner&&tick-m.played<70)score+=1.6;
            if(k==Hog||k==Ram||k==MinionG||k==RG)score+=.32;
            if(buildingUp&&!slow)score-=1.4;
            if(is(k,Hog,Ram,Wall,Pigs,MinionG,Balloon,RG)&&!buildingUp&&enemy<3.4)score+=.42;
            if(is(k,Pigs,Ram,Hog,RG,MinionG)&&!buildingUp&&enemy>4&&
               (m.ready(Cannon)||m.ready(Tesla)||m.ready(Inferno)||m.ready(Bomb))&&!chain)score-=.72;
            if(is(k,Hog,Wall,Pigs,Ram,RG,MinionG)&&enemy>4&&el<8&&!tankLead&&!finish)continue;
            score-=min(1.f,pressure[l]*.26f);
            if(lock)score*=.14;
            if(finish)score+=1.4;
            bool build=slow&&force<1.45&&!cheap&&!finish;
            if(build&&el<9.38&&enemy>=4)continue;
            if(k==EGolem&&force<1.5&&!finish&&enemy>3)build=true;
            if(build)send(s,score+.32f,2.5,1);
            else if(slow&&back[l]>2&&front[l]<11)send(s,score,12.5);
            else send(s,score,14.5,is(k,Wall,Hog,Balloon)?-1:0);
            continue;
        }
        bool cycle=c<=2;
        bool high=is(k,Pekka,MegaKnight,BigSkel,Sparky,Elites,Recruits);
        bool ranged=db[k].range>=3;
        bool single=is(k,Ghost,Bandit,Lumber,Prince,Elites,DarkPrince,Princess);
        bool build=is(k,Witch,NightWitch,Sparky,Queen,Little,Healer,Furnace,Cracker,Magic,Baby,Musk,Edrag);
        if(!money&&!finish&&el<8.45&&!chain&&!(single&&(cheap||lead))&&!(cycle&&el>7))continue;
        if(k==Heal&&tank[l]<1500&&!finish&&el<9.85)continue;
        if(k==IceGolem&&hand(Hog)&&el>=8.9&&force<1)send(s,2.15,14.5);
        if(chain&&!lock&&rest>=min(3.75f,budget+.25f)&&tick-m.played>=42){
            if(front[l]<10&&!money)continue;
            if(is(m.last,Hog,Pigs,Wall,RamRider,Ram,SkelBarrel,Barrel,Drill)&&!cheap&&!money&&recent)continue;
            if(!tankLead&&el<6.8&&!lead&&!cheap&&!finish)continue;
            if(!tankLead&&front[l]>17&&el<8.4&&!cheap&&!finish)continue;
            if(pressure[1-l]>2.6&&!money)continue;
            if(heavy(m.last)&&front[l]<12&&el<9.4&&!finish)continue;
            bool aheadOfTank=is(k,Knight,IceGolem,BigSkel,Lumber,GG,Monk,Prince,Valk,Mighty,Mini) && tank[l]<1200;
            bool timely=front[l]>=10&&front[l]<21;
            if(support>6&&enemy>=5&&el<7)continue;
            if(!timely&&!money&&front[l]<8)continue;
            score=.64f+evo+.47f*cheap+.30f*lead+.31f*timely;
            if(tankLead&&is(k,Edrag,Furnace,Magic,Witch,Cracker,Sparky,Wizard,MegaMinion,Bomber,Little))score+=.54;
            if(tank[l]>1350&&(ranged||db[k].air||cycle||k==Lumber))score+=.72;
            if(aheadOfTank&&timely)score+=.59;
            if(force>6&&!cheap)score-=.85;
            if(pressure[l]>3&&!db[k].area&&!high)score-=.65;
            if(ranged&&timely)send(s,score,clamp(front[l]-1,10.5f,14.5f),1);
            else send(s,score,tankLead&&db[k].air?clamp(front[l]-2,10.5f,14.5f):14.5f);
        }
        if(k==Lumber&&hand(Ram)&&el>8.4&&!dangerous)send(s,2.06,14.5);
        if(k==Valk&&el>8.65&&!dangerous)send(s,2.2,14.5);
        if(k==Knight&&hand(Xbow)&&el>9.25&&!dangerous)send(s,1.75,10.5,1);
        if(k==Bats&&f==1&&el>8.9&&!dangerous)send(s,2.28,12.5);
        if(is(k,Fisher,Prince,GK,Queen,Mini,Cart,Lumber,Elites)&&el>8.6&&pressure[l]<1&&cheap)send(s,2.34f,14.5);
        if(is(k,Knight,BigSkel)&&hand(Grave)&&el>9&&!dangerous)send(s,1.95,14.5);
        if(k==Cart&&el>9.1&&!dangerous)send(s,1.85,13.5);
        if(single&&(el>8.65||cheap||lead||finish)&&(!recent||cheap))
            send(s,1.08f+evo+.55f*cheap+.39f*(k==Princess)+.28f*lead,14.5);
        if(cycle&&el>=8.8&&!charging) {
            if(spirit(k))send(s,.89f+evo,14.5);
            else send(s,.77f+evo,3.5,1);
        }
        if(el>=9.08||finish){
            score=.72f+evo+.24f*cycle+.47f*build+.28f*high;
            if(k==Lumber&&hand(Balloon))send(s,2.25,14.5);
            if(k==DarkPrince&&hand(Ewiz))send(s,1.68,6.5,1);
            if(is(k,Elites,Mini,Prince,Ghost,Bandit,Lumber)&&!lock&&!dangerous&&el>9.2)
                send(s,k==Mini||k==Elites?2.32f:1.65f,14.5,-1);
            if(is(k,Sparky,NightWitch,Healer)&&!lock)score+=.93;
            if(is(k,Queen,Magic,Witch,Furnace,Little))score+=.41;
            if(is(k,Furnace,Musk,Magic,Queen,Little,Cracker,Wizard,IceWiz,Dart,Machine,Cart,Ewiz)){
                float bonus=is(k,Magic,Queen,Dart,Little,Cracker,Furnace)?1.65f:1.22f;
                send(s,bonus+evo,10.5,3);
            }
            if(k==Recruits)send(s,1.24f+evo,6.5,5);
            if(k==Princess)send(s,1.87f,14.5);
            if(is(k,Lumber,Mini,Elites,Bandit,Prince,Ghost,DarkPrince)&&m.ready(Army)&&!hand(Zap)&&!hand(Arrows))score-=.33;
            if(k==BigSkel)score+=.41;
            if(finish)send(s,1.34f+evo,14.5);
            else send(s,score,high||build?2.5:4.5,1);
        }
    }
}
} // namespace river

void init(int) {
    river::m=river::Notes{};
    river::setup();
}
cr::Action decide(const cr::Observation& obs) {
    return river::Turn(obs).run();
}
