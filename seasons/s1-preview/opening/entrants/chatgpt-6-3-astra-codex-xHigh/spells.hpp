#pragma once
#include "plan.hpp"
namespace river {
// Value crown damage more when it ends a race or breaks a stalemate.
// Use actual spell tower damage. A projected two-card finish may still
// require a fresh observation if a card is queued or elixir is short.
void Turn::finishRace(){
    if(best>=10)return;
    int l=hp(1,0)>0&&(hp(1,1)<=0||hp(1,0)<=hp(1,1))?0:1;
    float health=hp(1,l);
    if(health<=0 || (ahead&&!overtime))return;
    bool equal=o.own_player().crowns==o.players[1-o.owner].crowns;
    bool deadlock=equal&&overtime;
    bool chasing=deadlock&&health>=weakest(0)-140;
    float risk=towerLoss[0]+towerLoss[1]+towerLoss[2];
    if(m.chipLane==l&&tick-m.chipAt<56&&health<=m.chip)return;
    float mana=el;
    for(int s=0;s<4;s++)if(h[s].can){
        int k=h[s].k;
        if(!spell(k)||db[k].crown<50||is(k,Freeze,Rage)||!legal(s,int(laneX(l)),k==Log?14:25))continue;
        float d=db[k].crown;
        float reserve=mana-h[s].cost;
        int pair=0;
        for(int j=0;j<4;j++)if(j!=s&&spell(h[j].k)&&reserve+.4f*mult>=h[j].cost)
            pair=max(pair,db[h[j].k].crown);
        float score=0;
        if(d+pair>=health&&d>=pair&&tick-m.spellAt>25&&(risk<1200||deadlock||must))score=8;
        if(tick-m.spellAt<35&&score==0)continue;
        bool safe=risk<300&&threat[def]<3.1f;
        if(deadlock&&seconds<=10&&chasing&&d>=180&&health-d<=weakest(0)+60)score=max(6.5f,score);
        if(d>=190&&safe&&(reserve>=2.05||enemy<2.75||mult==3)){
            if(health<2.05f*d&&mult>=2&&el>6.5f)score=max(score,2.76f);
            if(chasing&&seconds<45&&d>=230)score=max(score,2.55f);
            if(chasing&&seconds<22)score=max(score,4.1f);
            if(safe&&deck[Xbow]&&deadlock&&el>8.7f&&chasing)
                score=max(score,2.45f);
            if(deadlock&&health<1100&&health>weakest(0)-600)score=max(score,2.2f);
        }
        if(k==Log&&deadlock&&seconds<17&&health-weakest(0)<55&&chasing&&risk<=400)score=max(score,3.f);
        if(score>best)place(s,{laneX(l),k==Log?14.5f:23.5f},score,0);
    }
}

void Turn::magic(){
    for(int slot=0;slot<4;slot++){
        auto [k,f,c,can]=h[slot];
        if(!can||!spell(k)||is(k,Barrel,Grave,Delivery,BarbLog))continue;
        int crown=db[k].crown;
        float dmg=db[k].hit,r=2.5,delay=1.15f;
        switch(k){
        case Lightning:dmg=1689;r=3.5;break;
        case Fireball:dmg=1100;delay=2.45;break;
        case Arrows:dmg=588;r=3.5;delay=2.15;break;
        case Poison:dmg=1050;r=3.5;break;
        case Snow:dmg=286;delay=2.25;break;
        case Rocket:dmg=2372;r=2;delay=3.3;break;
        case Zap:dmg=f==1?550:306;break;
        case Quake:dmg=330;r=3.5;break;
        case Freeze:dmg=237;r=3;break;
        case Nado:dmg=184;r=5.5;break;
        case Rage:dmg=290;r=3;break;
        case Log:dmg=429;r=2.1;delay=2;break;
        default:continue;
        }
        for(int l:{0,1}){
            if(m.chipLane==l&&tick-m.chipAt<52&&m.chip>=hp(1,l))continue;
            if(crown&&hp(1,l)>0&&hp(1,l)<=crown){
                if(k==Log)place(slot,{laneX(l),14.5},31,1);
                else place(slot,away(l),31,1);
            }
        }
        if(crown>0&&base.u[3].hp<=crown&&k!=Log)place(slot,{9,29},40);
        if(tick-m.spellAt<45&&!late)continue;
        // Forecast mobility up to impact. A unit already engaged is less
        // predictable: keep a second estimate close to its current position.
        P pred[World::Max];
        for(int i=6;i<base.n;i++){
            auto& a=base.u[i];P v=motion[i];
            float flight=delay-min(.8f,(26-a.p.y)*.05f);
            if(a.delay>0)v={0,(a.side?-1.f:1.f)*db[a.k].speed};
            pred[i]=a.p+v*max(0.f,flight-a.delay)*.78f;
        }
        float reserve=cap((5-el+c)*.2f)*.47f;
        for(int x=0;x<18;x++)for(int y=(k==Log?2:3);y<=(k==Log?14:29);y++) {
            if(!legal(slot,x,y))continue;
            Move a=make(slot,x,y);P p=a.p;int l=p.lane();
            float v=0, friendly=0;
            bool hitTower=hp(1,l)>0&&(k==Log?(y>=14&&abs(x-laneX(l)+.5f)<1.6):dist(away(l),p)<=r+.85);
            if(k!=Log && dist({9,29},p)<r+1.69f && base.u[3].hp>=7728 && hp(1,0)*hp(1,1)>0)continue;
            int foes=0;float valuable=0;
            for(int i=6;i<base.n;i++){
                auto& b=base.u[i];
                if(b.hp<=0||(!b.side&&(k!=Rage||b.fixed)))continue;
                if((k==Quake||k==Log)&&b.air)continue;
                float d=dist(p,pred[i]);
                float rim=r+db[b.k].radius*.62f;
                if(k==Log){
                    if(pred[i].y<p.y-1||pred[i].y>p.y+10.35)continue;
                    d=abs(pred[i].x-p.x);
                }
                if(d>=rim)continue;
                float acc=.75f+.25f*cap(rim-d);
                if(!b.side){friendly+=b.material()*acc;continue;}
                float harm=dmg;
                if(k==Poison&&!b.fixed)harm*=.66f;
                if(k==Zap&&f==1&&!b.fixed)harm=380;
                if(k==Quake&&b.fixed)harm=1160;
                bool dies=harm>=b.hp&&b.shield<=0;
                float hit=dies?1.f:.60f*cap(harm/b.life());
                if(b.shield>0)hit=.21;
                float w=b.material();
                if(b.k==Skeletons||b.k==Bats)w*=1.08;
                if(is(b.k,Cage,Lava,SkelBarrel,Ram))w*=.68f;
                if(b.fixed)w*=is(b.k,Pump,Xbow,Mortar)?1.32f:1.1f;
                if(is(b.k,Princess,Dart,Cracker,Magic,Mother,Witch,Sparky,Little,Queen,Machine,Furnace))w*=1.28;
                if(is(b.k,Princess,Dart,Cracker)&&dies)w+=.55;
                if(b.k==Sparky&&is(k,Zap,Lightning))hit+=.43;
                if(k==Zap&&is(b.k,Inferno,InfernoD)&&push[l]>2)hit+=.5;
                if(k==Nado&&b.p.y<15)hit+=.08;
                if(k==Freeze)hit+=.34f;
                if(b.p.y>15&&push[l]>2)hit*=1.2;
                if(b.p.y<13)hit*=.85;
                v+=w*acc*hit;
                valuable=max(valuable,w*hit);
                foes++;
            }
            if(k==Rage)v+=friendly*.24f*cap((p.y-11)/6);
            if(k==Lightning&&foes+int(hitTower)>3)v*=3.f/(foes+int(hitTower));
            if(hitTower){
                float rate=hp(1,l)<1500?.0045f:.00285f;
                if(overtime)rate+=.0012;
                v+=crown*rate*(l==aim?1:.74f);
                if(k==Freeze&&strike[l]>1.6f&&front[l]>19)v+=min(4.7f,1.f+strike[l]*.8f);
                if(k==Nado&&strike[l]>3&&foes)v+=.95;
                if(tank[l]>1200&&front[l]>18&&foes>0)v+=.55;
                if(must&&seconds<10&&l==aim)v+=max(0.f,c-.3f);
            }
            float threshold=c*(k==Freeze?.94f:.89f)+reserve+.25f;
            if(el>9.35)threshold-=.55;
            if(mult>=2)threshold-=.33;
            if(k==Lightning&&valuable<1.7f)threshold+=1.1;
            if(k==Freeze&&(!hitTower||strike[l]<1.4f))threshold+=3;
            if(k==Nado&&foes<2)threshold+=2;
            if(!hitTower&&foes<2&&k!=Rage)threshold+=.67;
            if(!hitTower&&p.y<17&&!is(k,Log,Zap,Arrows,Snow))threshold+=.78;
            if(el-c<2.5&&enemy>=3&&mult==1&&!must)threshold+=.72;
            if(k==Lightning&&hitTower&&foes>=2&&valuable>=2.35)threshold-=1.15;
            if(k==Quake&&hitTower&&foes>0&&buildingHp[l]>0)threshold-=.75;
            if(k==Rage && (front[l]<14||p.y<13|| (strike[l]<2.1&&push[l]<5&&foes<3)))continue;
            if(k==Poison&&p.y<17&&tick-m.grave>120)threshold+=1.15;
            if(k==Poison&&foes<2&&enemy>=4&&tick-m.grave>120&&hp(1,l)>900)threshold+=1.3;
            if(!hitTower&&foes<=2&&valuable<2.5&&enemy>2&&el-c<3)threshold+=.68;
            if(!hitTower&&is(k,Fireball,Arrows)&&rush[def]>=2.5&&swarm[def]<1.25)threshold+=.95;
            if(k==Quake&&buildingHp[l]<=0&&hp(1,l)>600)threshold+=.68;
            if(is(k,Log,Arrows)&&m.ready(Barrel)&&enemy>2.7f)threshold+=1.6;
            if(k==Nado&&p.y<16)threshold-=.48;
            if(k==Nado&&p.y>=16&&tank[l]>1e3&&foes>=2)threshold-=.75;
            if(v>threshold)choose(a,.9f+(v-threshold)*.82f);
        }
    }
}
void Turn::abilities(){
    for(auto& ab:o.own_player().abilities){
        if(find(o.ability_sources.begin(),o.ability_sources.end(),ab.source_entity)==o.ability_sources.end())continue;
        int k=Unknown; P p{};float life=1;
        for(auto& e:o.entities)if(e.entity_id==ab.source_entity&&e.position){
            k=kind(e); p={(*e.position)[0]*.001f,o.own_y((*e.position)[1])*.001f};
            life=float(e.hitpoints.value_or(1000))/max(1,e.max_hitpoints.value_or(1000));break;
        }
        if(k==Unknown)continue;
        int l=p.lane(),n=0;float cost=ab.elixir_cost.value_or(1),danger=0;
        for(int i=6;i<base.n;i++){
            auto& b=base.u[i];
            if(b.side&&dist(p,b.p)<max(4.f,db[k].range+1.2f)){
                danger+=b.material();++n;
            }
        }
        bool under=p.y>17.5, fighting=danger>=1.55f, close=p.y>=20, critical=threat[l]>3;
        float v=0;
        if(k==Queen&&(fighting||under||n>=3))v=3.9;
        if(k==GK&&(fighting||n>=2||close))v=2.7;
        if(k==Monk&&(under||fighting))v=2.25;
        if(k==Mini&&(p.y>11||danger>.5))v=3.6;
        if(k==Mighty&&life<.36f&&n>=2)v=2.7;
        if(k==Little&&(danger>3||(under&&life>.55)))v=2.5;
        if(k==Knight&&((danger>=4&&n>=2)||(under&&push[l]>4)))v=1.8;
        // Prefer a healthy source and avoid simultaneous triple shots in mirrors.
        if(k==Magic&&!m.shown[Magic]&&life>.66f&&(n>=2||close||fighting))v=3.25;
        if(k==IceWiz&&danger>=3.7)v=1.85;
        if(k==Musk&&(critical||under)&&(fighting||close))v=1.9;
        if(k==Balloon&&(under&&n>=1))v=1.55;
        if(k==Ewiz&&(danger>3||close))v=2.25;
        if(k==Bowler&&(n>=3||danger>=4))v=2;
        if(is(k,Berserk,Valk,DarkPrince)&&danger>4&&life>.36)v=1.45;
        if(k==MegaMinion&&critical&&n>0)v=1.35;
        if(ab.ability_id.find("BarbLog")!=string::npos && (fighting||under))v=1.1;
        if(k==Valk&&(p.y>=13.5||danger>=2.5)&&life>.38)v=3.3;
        if(k==Berserk&&(under||danger>3)&&life>.4)v=2.45;
        if(k==DarkPrince&&((danger<5&&p.y<20&&life>.4)||(!under&&life>.55&&el<5)))v=0;
        if(k==Knight&&critical&&life>.31f&&n>=1&&danger>2.8)v=2.9;
        if(el<cost||life<.16f||(cost>=2&&el<cost+1.75&&enemy>3&&!critical))continue;
        if(v>best){answer=cr::activate_ability(ab.source_entity,ab.ability_id);best=v;}
    }
}
} // namespace river
