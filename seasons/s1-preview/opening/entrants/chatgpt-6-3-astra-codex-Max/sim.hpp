#pragma once
#include "rules.hpp"

namespace game {
constexpr float dt=.25f;
constexpr int capacity=88;
struct Move {
    int k=-1;
    Point p={};
    float delay=0;
    int form=0,slot=-1,source=-1;
    float cost=0;
    bool ability() const {return source>=0;}
};

struct Unit {
    Point p{};
    int k=0,s=0,lock=-1,form=0;
    float hp=0,shield=0,r=.4f,appear=0,ready=0,cd=0;
    float stun=0,slow=0,haste=0,hidden=0,armor=0,buff=0;
    float run=0,spawn=0;
    int hits=0;
    bool air=false,building=false,dead=false,charged=false;
    bool tower()const {return k==Tower || k==King;}
    bool alive(float t)const {return hp>0 && t>=appear;}
    float health() const {return hp+shield;}
};
struct Zone {
    int k,s;
    Point p;
    float start;
    int form=0,n=0,source=-1;
    std::uint64_t struck[2]={0,0};
};
struct Impact {
    int source,target;
    float due; Point p; float damage;
};
inline float flight(int k,Point p) {
    float d=dist(p,{9,3});
    switch(k) {
        case Ball:return d/12;
        case Rocket:return d/7;
        case Snow:return d/16;
        case Arrows:return .65f+d/45;
        case Barrel:return d/8;
        case Drill:return d/5.5f;
        case Miner:return d/12.8f;
        case Log:case BarbLog:return .45f;
        case Delivery:return 2.25f;
        case Lightning:return .55f;
        case Quake:return .9f;
        case Poison:return 1;
        case Rage:return .55f;
        default:return .1f;
    }
}

struct Board {
    static constexpr int zoneCap=48;
    Unit u[capacity];
    Zone zone[zoneCap];
    Impact shot[capacity];
    int n=0,nz=0,ns=0;
    float t=0;
    bool awake[2]={false,false};
    float dealt[6]={}; // tower damage discounted by time of impact
    float falls[6]={};
    int add(int k,int s,Point p,float start=0,float prep=0,int form=0) {
        if(n==capacity) return -1;
        Unit &v=u[n]; v=Unit{};
        const Type &d=db[k];
        v.k=k; v.p=p; v.s=s; v.form=form;
        v.r=d.radius; v.hp=d.hp; v.shield=d.shield;
        v.building=d.structure; v.air=d.air;
        v.appear=start; v.ready=start+prep; v.spawn=v.ready+1.f;
        if(k==Ghost) v.hidden=100;
        if(k==Sparky) v.cd=3.6f;
        if(k==Drill) v.spawn=v.ready+.7f;
        if(k==Egg) v.spawn=v.ready+3.5f;
        if(k==SkelBarrel && form==1)v.hp=1063;
        if(k==Tomb || k==Hut) v.spawn=v.ready;
        if(form==1 && k==Wizard)v.shield=380;
        return n++;
    }
    void effect(int k,int s,Point p,float when,int form=0,int rep=0,int src=-1) {
        if(nz<zoneCap) zone[nz++]={k,s,p,when,form,rep,src};
    }
    void group(int k,int s,Point p,float start,int count,float radius,float prep,int form=0) {
        static constexpr Point dirs[]={{1,0},{.707f,.707f},{0,1},{-.707f,.707f},{-1,0},{-.707f,-.707f},{0,-1},{.707f,-.707f}};
        for(int a=0;a<count;a++) {
            Point q=p;
            if(count==2) q.x+=(a?1:-1)*radius;
            else if(count==3) q=q+Point{a==0?0.f:a==1?.866f:-.866f,dir(s)*(a==0?.9f:-.5f)}*radius;
            else if(count>3) q=q+dirs[(a*8/count)%8]*radius;
            q.x=clamp(q.x,.4f,17.6f);
            add(k,s,q,start,prep,form);
        }
    }
    void play(const Move &a,int s) {
        int k=a.k;
        if(k<0) return;
        Point p=a.p;
        float f=a.delay+1.0f;
        int form=a.form;
        if(a.ability()) {
            effect(k,s,p,f,form,0,a.source);
            return;
        }
        if(spell(k) || remote(k)) {
            f+=flight(k,orient(p,s));
            if(k==Miner) add(k,s,p,f,1.f);
            else if(k==Drill) {
                add(k,s,p,f,1,form);
                effect(Drill,s,p,f+.2f);
            } else if(k==Barrel) group(Goblins,s,p,f,3,1.65f,1);
            else effect(k,s,p,f,form);
            return;
        }
        float g=dir(s);
        if(k==Gang) {
            group(Goblins,s,p+Point{0,.46f*g},f,3,1,1);
            group(Spear,s,p-Point{0,.55f*g},f,3,1,1);
        } else if(k==Army) {
            group(Skeletons,s,p,f,7,.9f,1,form);
            group(Skeletons,s,p,f,8,1.62f,1.25f,form);
        } else if(k==Recruits) {
            for(int i=0;i<6;i++) add(k,s,{clamp(p.x+(i-2.5f)*2.52f,.5f,17.5f),p.y},f,1,form);
        } else {
            int count=db[k].count;
            if(in(k,{Rascals,Rider,GG,Drill})) count=1;
            group(k,s,p,f,count,count==2?.8f:1.1f,db[k].deploy,form);
            if(k==Rascals) group(Girl,s,p-Point{0,1.25f*g},f,2,1,1.1f);
            if(k==MK || k==IceWiz || k==Ewiz || (k==Tesla && form==1))effect(k,s,p,f+.2f);
            if(k==Cannon && form==1)effect(Cannon,s,p+Point{0,2*g},f+.6f);
        }
    }
    void hurt(int i,float dmg) {
        Unit &v=u[i];
        if(v.hp<=0 || dmg<=0) return;
        if(v.armor>t) dmg*=.32f;
        if(v.shield>0) {v.shield=max(0.f,v.shield-dmg); return;}
        if(i<6) {
            awake[v.s]|=v.k==King || dmg>=v.hp;
            dealt[i]+=min(v.hp,dmg)*max(.48f,1.06f-.041f*t);
            if(dmg>=v.hp) falls[i]=t+.01f;
        }
        v.hp-=dmg;
    }
    void stun(Unit &v,float duration) {
        v.stun=max(v.stun,t+duration);
        v.lock=-1; v.run=0; v.charged=false; v.hits=0;
        if(v.k==Sparky)v.cd=3.75f;
    }
    void blast(int s,Point p,float radius,float power,float crown,bool aa,float zap=0,float slow=0,float push=0) {
        for(int i=0;i<n;i++) {
            Unit &v=u[i];
            if(v.s==s || !v.alive(t) || (v.air&&!aa) || (v.p-p).norm2()>sq(radius+v.r*.87f)) continue;
            hurt(i,i<6?crown:power);
            if(zap>0)stun(v,zap);
            if(slow>0)v.slow=max(v.slow,t+slow);
            if(push>0 && !v.building && !heavy(v.k)) {
                v.p=v.p+(v.p-p).unit()*push;
                v.run=0; v.charged=false;
            }
        }
    }
    void power(const Zone &z) {
        Unit &a=u[z.source];
        if(a.hp<=0)return;
        int k=a.k,s=a.s;
        Point p=a.p;
        switch(k) {
            case Knight:a.shield+=1350;
                for(int i=6;i<n;i++)if(u[i].s!=s && dist(p,u[i].p)<5) u[i].lock=z.source;
                break;
            case Queen:a.hidden=t+3.25f; a.buff=t+3.25f; break;
            case Monk:a.armor=t+4;break;
            case Little:blast(s,p+Point{0,dir(s)*2},2.5f,385,105,false,.25f,0,1.2f);
                add(Guardian,s,p+Point{0,dir(s)*3},t,.2f);break;
            case Musk:add(Turret,s,p+Point{0,dir(s)*2.5f},t+.75f,.5f);break;
            case Balloon:group(Skeletons,s,p,t,6,1,.3f);break;
            case Dark:add(Mount,s,p,t+.25f);break;
            case Mighty:blast(s,p,2.5f,500,150,true);a.p.x=18-p.x;a.lock=-1;break;
            case Golden:blast(s,p,4,420,220,false);break;
            case IceWiz:blast(s,p,5,180,45,true,2.6f);break;
            case Ewiz:blast(s,p,4,365,90,true,1);a.buff=t+4;break;
            case Magic:a.buff=t+5;break;
            case Valk:blast(s,p,3.5f,900,290,false,.5f);break;
            case Bowler:blast(s,p+Point{0,dir(s)*3},3,680,310,false,.25f);break;
            case Berserker:a.hp+=1900;a.buff=t+5;break;
            case Barbs:{
                float shift=orient(p,s).y>20?1.6f:3.1f;
                blast(s,p+Point{0,dir(s)*shift*.5f},1.7f,342,0,false);
                a.p.y+=shift*dir(s); a.ready=t+.8f; a.hp=min(1145.f,a.hp+320);
                a.lock=-1;break;
            }
            case MegaMinion:{
                int best=-1;float score=0;
                for(int j=6;j<n;j++) {
                    auto &b=u[j]; if(b.s==s || b.building || !b.alive(t) || dist(p,b.p)>7.25f)continue;
                    float w=db[b.k].value+.1f*b.hp/1000;
                    if(w>score){score=w;best=j;}
                }
                if(best>=0) {
                    Point q=u[best].p;
                    a.p=q+(p-q).unit();
                    a.lock=best;a.cd=.45f;
                }
                break;
            }
            case Mini:a.hp+=420;a.buff=t+10;break;
            default:a.haste=t+3;
        }
    }
    void resolve(Zone z) {
        if(z.source>=0){power(z);return;}
        int k=z.k,s=z.s,r=z.n;
        float g=dir(s);
        Point p=z.p;
        auto again=[&](float sec,int total) {
            if(r+1<total)effect(k,s,p,z.start+sec,z.form,r+1);
        };
        switch(k) {
            case Ball:blast(s,p,2.5f,1100,253,true,.15f,0,1);break;
            case Snow:blast(s,p,2.5f,286,72,true,z.form==1?1:.15f,2.5f,1.8f);break;
            case Arrows:blast(s,p,3.5f,196,40,true);again(.2f,3);break;
            case Rocket:blast(s,p,2,2372,546,true,.25f);break;
            case Delivery:blast(s,p,3,613,0,true);add(Recruits,s,p,t,.1f);break;
            case Zap:blast(s,p,2.5f,r?155:306,r?39:77,true,.5f);if(z.form==1)again(.65f,3);break;
            case Poison:blast(s,p,3.5f,132,33,true,0,1);again(1,8);break;
            case Freeze:blast(s,p,3,237,61,true,3.75f);break;
            case Tornado:
                for(int i=6;i<n;i++) {
                    Unit &a=u[i];
                    if(a.s!=s && !a.building && a.alive(t) && dist(a.p,p)<5.7f)
                        a.p=a.p+(p-a.p)*(a.r>.65f?.35f:.58f);
                }
                blast(s,p,5.5f,84,20,true);again(.5f,2);break;
            case Quake:
                for(int i=0;i<n;i++) {
                    Unit &a=u[i];
                    if(a.s==s || a.air || !a.alive(t) || dist(a.p,p)>3.5f+a.r)continue;
                    hurt(i,i<6?78:a.building?450:120);
                    a.slow=t+.85f;
                }
                again(1,3);break;
            case Lightning:{
                int best[3]={-1,-1,-1};
                for(int i=0;i<n;i++) {
                    Unit &a=u[i];
                    if(a.s==s || !a.alive(t) || dist(a.p,p)>3.5f+a.r)continue;
                    int id=i;
                    for(int j=0;j<3 && id>=0;j++) if(best[j]<0 || u[id].hp>u[best[j]].hp)std::swap(id,best[j]);
                }
                for(int i:best)if(i>=0){hurt(i,i<6?423:1689);stun(u[i],.5f);}
                break;
            }
            case Rage:
                if(!r) blast(s,p,3,290,73,true);
                for(int i=0;i<n;i++) if(u[i].s==s && u[i].alive(t) && dist(p,u[i].p)<3.25f+u[i].r)u[i].haste=t+1;
                again(.75f,7);break;
            case Log:case BarbLog:{
                // Keep a swept interval, including motion between steps.
                // Even a stunned or pushed body is only hit once per roll.
                float y=p.y+g*r;
                for(int i=0;i<n;i++) {
                    Unit &a=u[i];
                    if(a.s==s || a.air || !a.alive(t) || abs(a.p.x-p.x)>(k==Log?1.95f:1.33f)+a.r)continue;
                    float dy=(a.p.y-y)*g;
                    if(dy < -1.2f || dy > .55f+(r==(k==Log?10:4)?a.r:0))continue;
                    if(i<6 && k==Log && (a.p.y-p.y)*g>11.2f)continue;
                    auto bit=std::uint64_t(1)<<(i%64);
                    if(z.struck[i/64]&bit)continue;
                    z.struck[i/64]|=bit;
                    hurt(i,i<6?56:k==Log?429:343);
                    if(k==Log && !a.building)stun(a,.4f);
                }
                if(k==BarbLog && r==4)add(Barbs,s,{p.x,p.y+4.5f*g},t,.7f,z.form);
                if(r+1<(k==Log?11:5) && nz<zoneCap) {
                    z.start+=.25f;
                    ++z.n;
                    zone[nz++]=z;
                }
                break;
            }
            case Grave:{
                constexpr Point offsets[]={{1,-3.3f},{-3,1},{2.6f,1.6f},{-1.4f,-3.3f},{-2.9f,-1},{3,-.8f},{0,3.1f}};
                Point d=offsets[r%7];d.y*=g;
                if(r>0)add(Skeletons,s,p+d,t,.5f);
                again(r==0?2:.5f,15);break;
            }
            case Drill:blast(s,p,2,125,32,false);break;
            case Ewiz:blast(s,p,2.5f,305,77,true,.5f);break;
            case IceWiz:blast(s,p,2.5f,143,36,true,0,2.5f);break;
            case Tesla:blast(s,p,3,240,60,true,.8f);break;
            case MK:blast(s,p,2.2f,860,860,false,.25f,0,1);break;
            case Cannon:blast(s,p,3.3f,380,90,true);break;
            case GiantSkel:blast(s,p,3.2f,850,1700,false);break;
            case Balloon:blast(s,p,3,384,384,false);break;
            case Bomb:blast(s,p,2.5f,360,360,true);break;
            case SkelBarrel:blast(s,p,2.5f,261,261,false);group(Skeletons,s,p,t,7,1.2f,.45f);break;
            case Lumber:effect(Rage,s,p,t,0,1);break;
            default:break;
        }
    }

    void death(int i) {
        Unit &v=u[i];
        v.dead=true;
        int k=v.k,s=v.s;
        Point p=v.p;
        switch(k) {
            case Ram:group(Barbs,s,p,t,2,.8f,.85f,v.form);break;
            case Cage:add(Brawler,s,p,t,.3f);break;
            case Grave:case Tomb:group(Skeletons,s,p,t,4,1,.5f);break;
            case Drill:group(Goblins,s,p,t,v.form==1?3:2,.7f,.35f);break;
            case GiantSkel:case Balloon:effect(k,s,p,t+3);break;
            case SkelBarrel:case Lumber:effect(k,s,p,t+.65f);break;
            case Bomb:effect(k,s,p,t+2);break;
            case Cart:add(Broken,s,p,t);break;
            case Lava:group(Pup,s,p,t,6,1.3f,.55f);break;
            case Golem:blast(s,p,2.5f,480,260,false);group(Golemite,s,p,t,2,.86f,.25f);break;
            case IceGolem:blast(s,p,2.9f,145,40,true,0,2);break;
            case EGolem:case SmallGolem:group(k==EGolem?SmallGolem:Blob,s,p,t,2,.8f,.2f);break;
            case GG:group(Spear,s,p,t,2,.8f,.5f);break;
            case Phoenix:if(v.form!=3)add(Egg,s,p,t);break;
            case Demo:add(Suicide,s,p,t);break;
            default:break;
        }
    }
    void spawner(Unit &a) {
        int k=a.k,s=a.s;
        Point p=a.p;
        if(k==Hut) {
            bool found=false;
            for(int j=6;j<n;j++) if(u[j].s!=s && u[j].alive(t) && (u[j].p-p).norm2()<49){found=true;break;}
            if(found){group(Spear,s,p,t,2,.5f,.2f);a.spawn=t+2;}
            else a.spawn=t+.5f;
        } else if(k==Egg) {
            add(Phoenix,s,p,t,.35f,3);a.hp=0;a.dead=true;
        } else if(k==Witch || k==Tomb) {
            group(Skeletons,s,p,t,k==Witch?4:2,1,.35f);a.spawn=t+(k==Witch?6.5f:3.5f);
        } else if(k==Night) {
            group(Bats,s,p,t,2,1,.3f);a.spawn=t+5;
        } else if(k==Furnace) {
            add(Fire,s,p+Point{0,dir(s)},t,.4f);a.spawn=t+5;
        } else if(k==Drill) {
            add(Goblins,s,p+Point{0,dir(s)},t,.2f);a.spawn=t+3;
        } else if(k==GG || k==Rider) {
            int j=-1;
            float best=30;
            for(int b=0;b<n;b++) if(u[b].s!=s && u[b].alive(t) && !(k==Rider && u[b].building)) {
                float ds=(u[b].p-p).norm2();
                if(ds<best){best=ds;j=b;}
            }
            if(j>=0) {
                hurt(j,k==GG?260:125);
                if(k==Rider)u[j].slow=t+1.6f;
                a.spawn=t+(k==GG?1.6f:1);
            } else a.spawn=t+.4f;
        } else a.spawn=100;
    }
    // Edge distance to the target. Buildings and towers have a larger
    // footprint than mobile troops, which matters especially at the river.
    int target(int i) const {
        auto &a=u[i]; auto &d=db[a.k];
        int other=(1-a.s)*3;
        int focus=lane(a.p)+other;
        if(u[focus].hp<=0) focus=other+2;
        float sight=max(d.reach,a.building?d.reach:5.5f);
        if(a.k==Tower)sight+=.78f;
        if(a.k==Fisher || a.k==Bandit)sight=7;
        float best=sight+.05f;
        int choice=-1;
        for(int b=0;b<n;b++) {
            auto &v=u[b];
            if(v.s==a.s || !v.alive(t) || v.hidden>t || (v.air&&!d.aa) || (d.only&&!v.building))continue;
            if(b==other+2 && !awake[v.s] && focus!=b && a.p.y>6 && a.p.y<26)continue;
            float dd=(v.p-a.p).norm2();
            if(dd>sq(best+v.r))continue;
            if(a.k==Mortar && dd<sq(3.5f+v.r))continue;
            float ds=std::sqrt(dd)-v.r;
            if(a.k==Tower && ds>d.reach && !in(v.k,{Dart,Magic}))continue;
            if(ds<best){choice=b;best=ds;}
        }
        if(choice<0 && !a.building)choice=focus;
        return choice;
    }
    void strike(int i,int b,Point p,float damage) {
        Unit &a=u[i],&v=u[b]; int k=a.k;
        if(k==Ewiz || k==EDrag || k==ESpirit) {
            bool split=false;
            int count=k==Ewiz?1:k==ESpirit?7:2;
            Point center=k==Ewiz?a.p:p;
            float rad=k==Ewiz?5.5f:3.8f;
            for(int j=0;j<n && count>0;j++) {
                Unit &w=u[j];
                if(j==b || w.s==a.s || !w.alive(t) || (w.p-center).norm2()>sq(rad))continue;
                if(w.k==King&&!awake[w.s])continue;
                split=true;
                hurt(j,damage); stun(w,k==EDrag?.5f:.4f);
                if(k!=Ewiz)center=w.p;
                --count;
            }
            if(k==Ewiz && !split)damage*=2;
            hurt(b,damage);stun(v,.5f);
        } else if(k==Magic || k==Bowler || k==Cracker) {
            Point normal=(p-a.p).unit();
            float len=k==Bowler?7.5f:k==Magic?11:dist(p,a.p)+5.5f;
            for(int j=0;j<n;j++) {
                Unit &w=u[j];
                if(w.s==a.s || !w.alive(t) || (w.air&&k==Bowler))continue;
                Point r=w.p-a.p;
                float along=r.x*normal.x+r.y*normal.y;
                float cross=abs(r.x*normal.y-r.y*normal.x);
                if(j!=b && (along<0 || along>len+w.r || cross>w.r+(k==Magic?.27f:k==Bowler?.95f:1.4f)))continue;
                if(k==Cracker && j!=b && along<dist(p,a.p)-.4f) continue;
                hurt(j,k==Cracker?damage*(j==b?4:2.35f):damage);
                if(k==Bowler && !w.building && w.r<.7f){w.p=w.p+normal*1.25f;stun(w,.35f);}
            }
            if(k==Cracker)a.p=a.p-normal*1.75f;
        } else if(db[k].splash>0) {
            Point center=k==Valk?a.p:p;
            blast(a.s,center,db[k].splash,damage,damage,db[k].aa,k==Ice?1.2f:0,k==IceWiz?2.5f:0);
        } else {
            hurt(b,damage);
            if(k==Zappies) stun(v,.5f);
            if(k==Mother && v.hp<=0 && !v.building) add(CursePig,a.s,p,t,.3f);
            if(k==Skeletons && a.form==1 && a.hp>0 && n<50)add(Skeletons,a.s,a.p,t,.5f,1);
            if(k==Pekka && a.form==1 && v.hp<=0)a.hp+=460;
            if(k==GG && a.form==1 && a.hp<2450)add(Goblins,a.s,a.p,t,.45f);
        }
        if(k==Healer || k==Heal) {
            for(int j=6;j<n;j++) {
                Unit &w=u[j];
                if(w.s==a.s && w.alive(t) && !w.building && (w.p-a.p).norm2()<sq(4))
                    w.hp=min(db[w.k].hp,w.hp+(k==Heal?650:130));
            }
        }
        if(v.k==EGiant && (v.p-a.p).norm2()<sq(3.6f+v.r)) {hurt(i,i<6?155:300);stun(a,.4f);}
    }
    void attack(int i,int b) {
        Unit &a=u[i],&v=u[b]; int k=a.k;
        const Type &d=db[k];
        float damage=d.dmg,period=d.period;
        if(k==Hunter) damage*=clamp(13-2*dist(v.p,a.p)+v.r*1.6f,3.f,10.f);
        if(k==Monk && a.hits%3==2) damage*=3;
        if(ramps(k))damage*=a.hits>=10?13:a.hits>=4?4.2f:1;
        if(k==Little && a.hits>=2) period=a.hits>=5?.45f:.65f;
        if(k==Miner && b<6)damage*=.2f;
        if(k==IceGolem && b<6)damage=134;
        if(k==Ghost)a.hidden=0;
        if(a.charged && charging(k))damage*=2;
        if(a.form==1) {
            if(k==Archers && dist(v.p,a.p)>4)damage*=1.8f;
            if(k==Elite && a.hits==0)damage+=240;
            if(k==Bats)a.hp=min(250.f,a.hp+100);
            if(k==RG)blast(a.s,a.p,2,220,50,false,.2f);
        }
        if(a.buff>t && k!=Queen)damage*=k==Magic?2.f:1.4f;
        if(k==Ram || k==Wall || k==Suicide || k==SkelBarrel || spirit(k))a.hp=0;
        if(k==SkelBarrel)return;
        if(d.reach>=3 && !ramps(k) && k!=Ewiz && k!=Zappies && ns<capacity) {
            float velocity=k==Mortar?6:k==Xbow?32:k==Dart?16:k==Bowler?6:12;
            float delay=dist(a.p,v.p)/velocity;
            shot[ns++]={i,b,t+delay,v.p,damage};
        } else strike(i,b,v.p,damage);
        a.hits++;
        a.charged=false; a.run=0; a.cd+=period;
    }
    void walk(Unit &a,Point to,float speed) {
        bool crossing=(a.p.y<16)!=(to.y<16);
        if(crossing && !a.air && !in(a.k,{Hog,Pigs,Prince,Rider,Ghost,Fisher,Healer})) {
            float x=laneX(lane(a.p));
            if(abs(a.p.y-16)>1.1f && abs(a.p.x-x)>1.3f)to={x,16-dir(a.s)};
            else if(abs(a.p.y-16)>1.5f || abs(to.x-x)>2)to={x,16+dir(a.s)*1.5f};
        }
        Point q=to-a.p;
        float step=min(q.norm(),speed*dt);
        a.p=a.p+q.unit()*step;
        a.run+=step;
        if(charging(a.k) && a.run>2.1f)a.charged=true;
        if(a.k==Ghost && a.run>1.8f)a.hidden=t+1;
    }
    void act(int i) {
        Unit &a=u[i]; int k=a.k;
        if(!a.alive(t) || a.ready>t || a.stun>t || (k==King && !awake[a.s]))return;
        const Type &d=db[k];
        if(a.building && i>=6) {
            float life=(k==Drill?10:k==Turret?10:k==Cage?20:k==Tesla?25:k==Pump?72:30);
            a.hp-=dt*d.hp/life;
            if(a.hp<=0)return;
        }
        if(a.spawn<=t) spawner(a);
        if(d.dmg<=0 || a.hp<=0)return;
        float rate=(a.slow>t?.68f:1)*(a.haste>t?1.35f:1);
        float atkRate=rate*(k==Queen && a.buff>t?2.8f:1.f);
        a.cd=max(-.23f,a.cd-atkRate*dt);
        int b=a.lock;
        if(b<0 || !u[b].alive(t) || u[b].hidden>t || (k==Mortar && dist(a.p,u[b].p)<3.5f)) {
            a.lock=-1; a.hits=0;
            b=target(i);
        }
        if(b<0)return;
        Unit &v=u[b];
        float range=d.reach+v.r;
        if(k==Tower && in(v.k,{Dart,Magic}))range=max(range,8.65f);
        if(k==Archers && a.form==1)range+=1.2f;
        if(k==Elite && a.form==1 && !a.hits)range+=1.2f;
        float ds=dist(a.p,v.p);
        if(ds<=range+.075f) {
            if(a.lock!=b) {
                a.lock=b;
                a.cd=max(a.cd,d.first);
                if(k==Hog && v.building && v.k!=Tower && v.k!=King)a.cd=min(a.cd,.25f);
            }
            if(a.cd<.001f)attack(i,b);
        } else if(a.building) {
            a.lock=-1;
        } else {
            a.lock=-1;
            if(k==Fisher && a.cd<=0 && ds<=7.5f && ds>=3.2f) {
                Point q=(v.p-a.p).unit();
                if(v.building)a.p=v.p-q*2;
                else {v.p=a.p+q*1.4f;v.slow=t+2;stun(v,.65f);}
                a.cd=1.25f;
            } else if((k==MK || k==Bandit) && ds<=5.5f+v.r && ds>=3.25f && a.cd<=0) {
                a.p=v.p-(v.p-a.p).unit()*(v.r+.6f);
                strike(i,b,v.p,d.dmg*2);
                a.cd=d.period+.35f;
            } else {
                float speed=d.speed*(a.charged?1.8f:1.f)*rate;
                walk(a,v.p,speed);
            }
        }
    }
    void advance() {
        for(int i=nz-1;i>=0;i--) if(zone[i].start<=t+.08f) {
            Zone z=zone[i];zone[i]=zone[--nz];
            resolve(z);
        }
        for(int j=ns-1;j>=0;j--) if(shot[j].due<=t+.1f) {
            Impact a=shot[j];shot[j]=shot[--ns];
            auto &v=u[a.target];
            if(v.hp>0 || db[u[a.source].k].splash>0)
                strike(a.source,a.target,v.hp>0?v.p:a.p,a.damage);
        }
        int end=n;
        for(int i=0;i<end;i++)act(i);
        for(int i=6;i<n;i++) if(u[i].hp<=0 && !u[i].dead)death(i);
        t+=dt;
    }
};
} // namespace game

