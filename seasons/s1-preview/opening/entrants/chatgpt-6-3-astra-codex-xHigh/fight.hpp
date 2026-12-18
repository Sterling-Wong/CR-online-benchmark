#pragma once
#include "units.hpp"

namespace river {
// Time is in seconds, positions in tiles, south is always our end.
// The model is intentionally short-range. It compares trades, not full matches.
struct Unit {
    int k, side, target=-1;
    P p;
    float hp,maxhp,shield,delay=0,cool=0,stun=0,walk=0,power=1,focus=0;
    bool air=false, fixed=false, gone=false;
    bool tower()const{return is(k,Tower,King);}
    float life()const{return hp+shield;}
    float material()const{
        if(hp<=0||tower())return 0;
        return value(k)*(.25f+.75f*cap(life()/(maxhp+db[k].shield)))*min(1.4f,power);
    }
    void hurt(float amount) {
        if(shield>0)shield=max(0.f,shield-amount);
        else hp-=amount;
    }
};
struct Move {
    int k=Unknown,slot=-1,form=0;
    P p;
    float cost=0;
};
struct World {
    static constexpr int Max=68;
    Unit u[Max]{};
    int n=0;
    Unit& add(int k,int side,P p,float delay=0) {
        auto& t=db[k];
        int j=n<Max?n++:Max-1;
        return u[j]=Unit{k,side,-1,p,t.hp,t.hp,t.shield,delay,0,0,0,1,0,t.air,t.fixed};
    }
    // Spawn a formation. Keep separated targets for area damage.
    void group(int k,int count,int side,P p,float delay,float gap=.68f,float power=1) {
        int cols=min(5,count);
        for(int i=0;i<count && n<Max;i++) {
            P v=p+P{(i%cols-(cols-1)*.5f)*gap,(i/cols-((count-1)/cols)*.5f)*gap};
            v.x=clamp(v.x,.35f,17.65f);
            add(k,side,v,delay+.05f*i).power=power;
        }
    }
    void burst(P p,float range,float dmg,int side,bool air=true,float stun=0,bool towers=true){
        for(int i=towers?0:6;i<n;i++){
            Unit& b=u[i];
            if(b.side==side || b.hp<=0 || (!air&&b.air)) continue;
            if(d2(p,b.p)>sq(range+db[b.k].radius*.78f)) continue;
            b.hurt(dmg*(b.tower()?.25f:1));
            if(stun>0){b.stun=max(b.stun,stun); b.walk=0;b.focus=0;}
        }
    }
    void deploy(Move a,int s=0){
        const int k=a.k; const P p=a.p;
        if(k==Unknown||n>=Max-1)return;
        if(k==Delivery){burst(p,3,613,s);add(Recruits,s,p,.3);return;}
        if(k==BarbLog||k==Log){
            for(int i=6;i<n;i++){
                auto& b=u[i];
                float dy=(b.p.y-p.y)*(s?-1:1);
                if(b.side!=s&&!b.air&&dy>=-1&&dy<(k==Log?10.5:5)&&abs(p.x-b.p.x)<(k==Log?2.2:1.6)){
                    b.hurt(k==Log?429:343);
                    if(!b.fixed){b.p.y+=s?-.75:.75;b.stun=.42;b.walk=0;}
                }
            }
            if(k==BarbLog)add(Barbarians,s,p+P{0,s?-4.f:4.f},.55);
            return;
        }
        if(spell(k)){
            switch(k){
            case Zap:burst(p,2.5,306,s,true,.5);break;
            case Snow:burst(p,2.5,286,s,true,1);break;
            case Fireball:burst(p,2.5,1100,s,true,.5);break;
            case Arrows:burst(p,3.5,588,s);break;
            case Nado:burst(p,5.5,190,s,true,.6);break;
            case Freeze:burst(p,3,237,s,true,3.8);break;
            case Rocket:burst(p,2,2372,s);break;
            case Lightning:burst(p,3.5,1689,s,true,.5);break;
            case Poison:burst(p,3.5,570,s);break;
            default:break;
            }
            return;
        }
        if(k==MegaKnight)burst(p,2,690,s,false,.4);
        if(k==Ewiz)burst(p,2.5,306,s,true,.5);
        if(k==Cannon&&a.form==1)burst(p,3.5,420,s,true,.25);
        float wait=siege(k)?3:1;
        float power=a.form==1?1.22f:1;
        if(k==Recruits) {
            for(int i=0;i<6&&n<Max;i++)add(k,s,{clamp(p.x+2.7f*(i-2.5f),.6f,17.4f),p.y},wait).power=power;
        } else {
            group(k,db[k].count,s,p,wait,db[k].count==2?1.4f:.78f,power);
            P back=p+P{0,s?1.1f:-1.1f};
            if(k==Gang)group(Spears,3,s,back,wait);
            if(k==Rascals)group(Ranger,2,s,back,wait);
            if(k==Witch)group(Skeletons,4,s,p,wait+1.2);
            if(k==NightWitch)group(Bats,2,s,p,wait+1);
            if(k==Tomb)group(Skeletons,2,s,p,wait+1);
            if(k==Hut)group(Spears,3,s,p,wait+1);
        }
    }
    void death(Unit& a){
        int k=a.k,s=a.side;P p=a.p;
        a.gone=true;
        if(k==Golem){burst(p,1.9,356,s,false);group(Golemite,2,s,p,.5);}
        if(k==BigSkel)burst(p,2.8,980,s,false);
        if(k==Balloon)burst(p,2.5,385,s,false);
        if(k==Bomb)burst(p,2.5,360,s,false);
        if(k==Lava)group(Pup,6,s,p,.65);
        if(k==Ram)group(Barbarians,2,s,p,.55);
        if(k==SkelBarrel){burst(p,1.8,180,s,false);group(Skeletons,7,s,p,.6);}
        if(k==IceGolem)burst(p,2.5,138,s,true,.65);
        if(k==Drill)group(Goblins,2,s,p,.55);
        if(k==Cage)group(Brawler,1,s,p,.25);
        if(k==Tomb)group(Skeletons,4,s,p,.3);
        if(k==GG)group(Spears,2,s,p,.3);
        if(k==EGolem)group(Blob,2,s,p,.3);
    }
    // The primary lock survives within attack range. Before contact we
    // permit closer troops and buildings to draw a moving unit off course.
    int acquire(int idx,float reach){
        Unit& a=u[idx]; auto& t=db[a.k];
        int old=a.target;
        if(old>=0 && u[old].hp>0 && d2(a.p,u[old].p)<sq(reach+db[u[old].k].radius+.22f) &&
            !(a.k==Mortar && d2(a.p,u[old].p)<12))return old;
        float best=1e4;int chosen=-1;
        for(int j=0;j<n;j++){
            auto& b=u[j];
            if(b.side==a.side||b.hp<=0||(b.air&&!t.aa)||(t.win&&!b.fixed))continue;
            const float dd=d2(a.p,b.p);
            if((a.k==Mortar&&dd<12.25f)|| (dd>100&&!b.tower()&&t.range<9))continue;
            float gap=sqrt(dd)-db[b.k].radius;
            if(a.fixed && gap>reach)continue;
            if(!b.tower()&&gap>max(t.range,t.win?6.f:5.5f))continue;
            if(a.k==Tower||a.k==King)gap+=.08f;
            if(!a.air&&!a.fixed && !b.tower() && (a.p.y-16)*(b.p.y-16)<0 && gap>reach && abs(a.p.x-b.p.x)>4)gap+=2;
            if(j==old)gap-=.48;
            if(gap<best){best=gap;chosen=j;}
        }
        return chosen;
    }
    void advance(float dt){
        int initial=n;
        for(int i=0;i<initial;i++){
            Unit& a=u[i];
            if(a.hp<=0)continue;
            int k=a.k;auto& t=db[k];
            if(a.delay>0){a.delay-=dt;continue;}
            if(a.fixed&&!a.tower()){
                a.hp-=a.maxhp*dt/(k==Drill?8.f:32.f);
                if(k==Drill&&a.hp>0){
                    if(a.cool<=0&&n<Max){
                        add(Goblins,a.side,a.p,.55);
                        a.cool=2.5;
                    }
                    a.cool-=dt;
                }
            }
            if(a.stun>0){a.stun-=dt;continue;}
            if(k==King && a.hp>=a.maxhp&&u[a.side*3+1].hp>0&&u[a.side*3+2].hp>0)continue;
            if(t.hit<=0&&a.fixed)continue;
            a.cool=max(-.1f,a.cool-dt);
            float reach=t.range+(a.fixed?0.f:t.radius);
            int j=acquire(i,reach);
            if(j!=a.target){a.target=j;a.focus=0;}
            if(j<0)continue;
            Unit& b=u[j];
            float radius=db[b.k].radius;
            float d=dist(a.p,b.p);
            if(d>reach+radius+.06f){
                if(a.fixed)continue;
                a.focus=0;
                P goal=b.p;
                if(!a.air && (a.p.y-16)*(goal.y-16)<0 && abs(a.p.y-16)>1.05f){
                    goal={laneX(a.p.lane()),16};
                }
                float step=dt*t.speed;
                if(k==GG&&d<=5.2f && a.cool<=0){
                    b.hurt(285);a.cool=1.6;
                }
                if(is(k,Prince,Ram,RamRider,DarkPrince))step*=a.walk>2?.999f:.68f;
                if((k==Bandit || k==MegaKnight)&&d>=3.6f&&d<6.2f)step*=2.1;
                auto v=goal-a.p;
                a.p=a.p+v*min(1.f,step/max(.02f,sqrt(v.norm())));a.walk+=step;
                continue;
            }
            a.focus+=dt;
            if(a.focus<t.first || a.cool>0)continue;
            float damage=t.hit*a.power;
            if(a.walk>2.3f&&is(k,Prince,DarkPrince,RamRider,Bandit,MegaKnight))damage*=1.85;
            a.walk=0;
            if(k==Hunter)damage*=clamp(1.55f-d*.21f,.34f,1.f);
            if(is(k,InfernoD,Inferno,Mighty))damage*=a.focus>3.3f?3.6f:a.focus>1.6f?1.1f:.34f;
            if(k==Miner&&b.tower())damage*=.25;
            if(k==GG)damage+=200;
            if(k==Healer)for(int j=6;j<n;j++){
                auto& c=u[j];if(!c.fixed&&c.side==a.side&&c.hp>0&&d2(a.p,c.p)<16)c.hp=min(c.maxhp,c.hp+232);
            }
            if(b.k==EGiant&&d<3.6&&!a.tower()){a.hurt(188);a.stun=.35;}
            if(k==RamRider||k==IceWiz)b.stun=max(.46f,b.stun);
            if(is(k,Ewiz,Edrag,Zappies,Spirit,Ice,IceWiz)){b.stun=k==Ice?1.1f:k==IceWiz?.32f:.5f;b.walk=0;}
            if(t.area>0 && !b.tower())burst(k==Valk?a.p:b.p,t.area,damage,a.side,t.aa,k==Ice?1:0,false);
            else if(k!=Ram||b.fixed)b.hurt(damage);
            a.cool=max(-.1f,a.cool)+t.period;
            if(spirit(k)||is(k,Wall,Ram,SkelBarrel))a.hp=0;
        }
        for(int i=6;i<initial;i++)if(u[i].hp<=0&&!u[i].gone)death(u[i]);
    }
};
} // namespace river
