#pragma once
#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string_view>
#include <vector>

namespace game {
using std::min;
using std::max;
using std::clamp;
using std::abs;
using std::array;
using std::vector;
using std::string_view;

struct Point {
    float x, y;
    Point operator+(Point p) const { return {x+p.x,y+p.y}; }
    Point operator-(Point p) const { return {x-p.x,y-p.y}; }
    Point operator*(float s) const { return {x*s,y*s}; }
    float norm2() const { return x*x+y*y; }
    float norm() const { return std::sqrt(norm2()); }
    Point unit() const { return *this*(1.f/max(.01f,norm())); }
};
inline float sq(float a) { return a*a; }
inline float dist(Point a,Point b) { return (a-b).norm(); }
inline float clip(float x) { return clamp(x,0.f,1.f); }
inline float laneX(int l) { return l?14.5f:3.5f; }
inline float dir(int s) { return s?-1.f:1.f; }
inline Point towerPos(int s,int l) { return {laneX(l),s?25.5f:6.5f}; }
inline int lane(Point p) {return p.x>9;}
inline Point orient(Point p,int s) {return {p.x,s?32-p.y:p.y};}
inline bool in(int k,std::initializer_list<int> a) {
    return std::find(a.begin(),a.end(),k)!=a.end();
}

// Small internal indices keep deployed and derived unit types in one table.
// Only base cards are mapped to/from the SDK's card ids.
enum Card {
    Knight=0,Archers,Goblins,Giant,Pekka,Minions,Balloon,Witch,Barbs,Golem,
    Skeletons,Valk,Army,Bomber,Musk,Baby,Prince,Wizard,Mini,Spear,
    GiantSkel,Hog,IceWiz=23,RG,Guards,Princess,Dark,Lava=29,
    Ice,Fire,Miner,Sparky,Bowler,Lumber,Ram,Inferno,IceGolem,MegaMinion,
    Dart,Gang,Ewiz,Elite,Hunter,Bandit=46,Recruits,Night,Bats,
    Ghost,Rider,Zappies,Rascals,Cart,MK,SkelBarrel,Flying,Wall,Pigs,
    GG,Fisher,Magic,Mother=83,EDrag=63,Cracker,Mighty,
    EGolem=67,Healer,Queen=72,Golden=74,Monk=77,Dragons=80,
    ESpirit=84,EGiant,Phoenix=87,Little=93,Demo=95,Berserker=102,BigFly=107,
    Cannon=200,Hut,Mortar,ITower,Bomb,Tesla=206,Pump,Xbow,Tomb,Furnace,Cage=212,Drill,
    Ball=400,Arrows,Rage,Rocket,Barrel,Freeze,Lightning=407,Zap,Poison,
    Grave,Log,Tornado,Quake=414,BarbLog,Heal,Snow,Delivery,
    Tower=450,King,Girl,Brawler,Golemite,Pup,SmallGolem,Blob,Guardian,Turret,
    Broken,CursePig,Suicide,Egg,Mount,Decoy,Unknown,Limit
};
static_assert(Drill==213 && Heal==416 && BigFly==107 && Mighty==65);
inline int key(cr::Id id) {
    if(id<26000000 || id>=29000000 || id%1000000>=200) return Unknown;
    return int((id/1000000-26)*200+id%1000000);
}
inline int official(int k) { return 26000000+k/200*1000000+k%200; }
inline bool siege(int k) { return k==Xbow || k==Mortar; }
inline bool building(int k) { return k>=Cannon && k<=Cage && k!=Furnace; }
inline bool spell(int k) { return k>=Ball && k<=Delivery && k!=Heal && k!=Grave && k!=Barrel; }
inline bool remote(int k) { return k==Miner || k==Drill || k==Grave || k==Barrel; }
inline bool spirit(int k) { return in(k,{Ice,Fire,Heal,ESpirit}); }
inline bool wincon(int k) {
    return remote(k)||siege(k)||in(k,{Ram,Hog,Giant,RG,Wall,Balloon,Golem,Rider,
        SkelBarrel,Pigs,Lava,EGolem,EGiant,GG,BigFly});
}
inline bool heavy(int k) {return in(k,{Golem,Giant,Lava,EGolem,EGiant,GG,GiantSkel,Pekka});}
inline bool charging(int k) {return in(k,{Prince,Dark,Ram,Rider});}
inline bool ramps(int k) {return k==Inferno||k==ITower||k==Mighty;}
inline bool antiTank(int k) {return ramps(k)||in(k,{Pekka,Mini,Elite,Barbs,Hunter,Army,Bats,Sparky,Prince});}
inline bool fragile(int k) {
    return in(k,{Dart,Princess,Bats,Gang,Army,Goblins,Spear,Skeletons,Archers,Cracker,Minions});
}

// Public S1 deck lists. Used only to infer a distribution from revealed cards.
constexpr int decks[24][8] = {
    {Arrows,Bandit,Ram,Ewiz,Furnace,GiantSkel,Heal,Lumber},
    {Arrows,Bomber,Elite,Golem,Mini,Night,Phoenix,Zap},
    {Cannon,Ball,Hog,IceGolem,Ice,Musk,Skeletons,Log},
    {Cannon,Dart,Barrel,Ice,Princess,Army,Valk,Wall},
    {Arrows,Bowler,Giant,Snow,Grave,Guards,Witch,Zappies},
    {Baby,Balloon,Barbs,Ball,Lava,MegaMinion,Tomb,Zap},
    {BarbLog,Bats,Cannon,Ball,IceWiz,Knight,BigFly,Skeletons},
    {Queen,Cannon,Quake,Ice,Delivery,Pigs,Skeletons,Log},
    {Recruits,Golden,Cage,Pigs,Arrows,BarbLog,Flying,Zappies},
    {BarbLog,Cart,Ball,Gang,IceWiz,Mortar,Rascals,SkelBarrel},
    {BarbLog,Furnace,Hut,Grave,IceWiz,Knight,Poison,Skeletons},
    {Archers,ESpirit,Ball,Knight,Skeletons,Tesla,Log,Xbow},
    {Pekka,Ghost,Magic,Rider,Bandit,Mother,Snow,Lightning},
    {BarbLog,Cannon,Quake,ESpirit,Cracker,Hog,Mighty,Skeletons},
    {Fire,Snow,Demo,Drill,Knight,Poison,Skeletons,Tesla},
    {Miner,Wall,Bats,Valk,Bomb,Poison,Log,Spear},
    {BarbLog,ESpirit,Ball,Fisher,Hunter,Ghost,RG,Skeletons},
    {BarbLog,Berserker,EDrag,Elite,Pump,Golem,Dragons,Tornado},
    {GG,Sparky,Dark,Ewiz,MegaMinion,Zap,Rage,Heal},
    {Baby,BarbLog,Bowler,EGiant,Ewiz,Hut,Lightning,Tornado},
    {MK,Zap,Prince,Little,Miner,Minions,Goblins,Arrows},
    {Barrel,Ice,Knight,Princess,Gang,ITower,Rocket,Log},
    {Lumber,Inferno,Balloon,Bowler,Baby,Freeze,Tornado,Snow},
    {EGolem,Healer,EDrag,Wizard,Monk,Dragons,Rage,Tornado}
};

struct Type {
    float hp=700,dmg=160,period=1.2f,speed=1.2f,reach=1.1f,radius=.45f;
    float splash=0,first=.4f,shield=0,value=2,deploy=1;
    int cost=0,crown=0,count=1;
    bool air=false,aa=false,structure=false,only=false;
    float dps() const {return dmg/period;}
};
inline array<Type,Limit> db;
inline std::map<string_view,int> names;
inline void setup() {
    if(!names.empty()) return;
    for(auto &deck:decks) for(int k:deck) {
        auto c=cr::cards::find(official(k));
        if(!c) continue;
        Type &u=db[k];
        auto &s=c->stats;
        u.cost=c->base_cost;
        u.crown=c->ranked_crown_damage;
        u.count=clamp(s.count.value_or(1),1,16);
        u.value=float(u.cost)/u.count;
        u.hp=s.ranked_hitpoints.value_or(500);
        u.dmg=s.ranked_damage.value_or(0);
        u.period=max(.25f,s.hit_speed_ms.value_or(1200)*.001f);
        u.reach=s.range.value_or(1000)*.001f;
        u.speed=s.move_speed.value_or(0)*.02f;
        u.aa=s.targets_air.value_or(false);
        u.air=s.flying.value_or(false);
        u.only=s.buildings_only.value_or(false);
        u.structure=building(k)||k==Drill;
        if(u.structure) { u.speed=0; u.radius=1.25f; }
        else u.radius=u.hp>4000?.78f:u.hp>1800?.57f:u.hp<550?.31f:.45f;
        if(!u.structure && !spell(k) && !remote(k)) u.speed=max(.9f,u.speed);
        if(s.splash.value_or(false)) u.splash=1.22f;
        if(siege(k)) u.deploy=3.5f;
        for(int f=0;f<=2;f++) {
            auto v=cr::cards::find_stats(official(k),f);
            if(v && !v->unit.empty()) names[v->unit]=k;
        }
    }
    auto set=[&](int k,float hp,float dmg,float period,float speed,float range,float value,bool air,bool aa) {
        Type &u=db[k];
        u.hp=hp; u.dmg=dmg; u.period=period; u.speed=speed; u.reach=range;
        u.value=value; u.air=air; u.aa=aa;
    };
    set(Tower,4858,173,.8f,0,7.5f,0,false,true);
    set(King,7728,183,1,0,7,0,false,true);
    set(Girl,417,200,1,1.2f,5,1.3f,false,true);
    set(Brawler,1791,539,1.1f,1.8f,.8f,2.8f,false,false);
    set(Golemite,1660,100,2.5f,.9f,.75f,1.4f,false,false);
    set(Pup,343,82,1,1.8f,2.3f,.6f,true,true);
    set(SmallGolem,1218,204,1.1f,1.2f,.8f,1.25f,false,false);
    set(Blob,576,102,1.1f,1.8f,.8f,.65f,false,false);
    set(Guardian,2556,310,1.2f,1.8f,1.2f,3,false,false);
    set(Turret,2454,237,.5f,0,5.5f,3.3f,false,true);
    set(Mount,2167,286,1.2f,2.4f,.8f,2.6f,false,false);
    set(Decoy,433,0,1,0,0,.1f,false,false);
    set(Broken,1320,323,.9f,0,5.5f,1.8f,false,false);
    set(CursePig,1006,85,1.2f,2.4f,.8f,1.f,false,false);
    set(Suicide,856,646,1,2.4f,.5f,1.6f,false,false);
    set(Egg,507,0,1,0,0,.5f,false,false);
    for(int k:{Tower,King,Broken,Turret}) db[k].structure=true;
    db[Tower].radius=1.5f; db[King].radius=2.f;
    db[Tower].first=.2f; db[King].first=.35f;
    for(int k:{SmallGolem,Golemite,Blob,CursePig,Suicide,Ram,Rider,Balloon,Wall,SkelBarrel,BigFly,Pigs,EGolem,GG,EGiant}) db[k].only=true;
    for(int k:{Baby,Minions,Flying,Bats,BigFly,SkelBarrel,MegaMinion,Dragons,Phoenix,Balloon,Inferno,EDrag,Lava}) db[k].air=true;
    for(int k:{Bats,Spear,Minions,ESpirit,Ice,Fire,Heal,Magic,Hunter,Zappies,IceWiz,EDrag,Ewiz}) db[k].aa=true;
    for(int k:{Pump,Cage,Hut,Tomb,Drill}) db[k].dmg=0;
    for(int k:{Valk,Dark,MK,Bowler,Sparky,Baby,Ghost,Wizard,Bomber,IceWiz,Dragons,Cracker,Demo,Fire,Ice,Suicide,Wall,Bomb,Mortar}) db[k].splash=1.4f;
    db[Wizard].splash=1.6f; db[Valk].splash=2; db[Sparky].splash=1.8f;
    for(int k:{Hunter,Magic}) db[k].splash=0;
    for(int k:{Bats,Goblins,Skeletons,Minions,Archers,Barbs,Elite,Pigs,Guards,Recruits,Zappies,Spear,Dragons,Wall})
        db[k].count= (k==Bats||k==Barbs)?5:k==Recruits?6:(k==Goblins||k==Pigs)?4:in(k,{Archers,Dragons,Elite,Wall})?2:3;
    for(int k:{Bats,Goblins,Skeletons,Minions,Archers,Barbs,Elite,Pigs,Guards,Recruits,Zappies,Spear,Dragons,Wall})
        db[k].value=float(db[k].cost)/db[k].count;
    db[Army].count=15;
    db[Skeletons].value=.26f; db[Spear].value=.55f;
    db[Guards].shield=355; db[Dark].shield=355; db[Recruits].shield=355;
    db[Cart].hp=1571; db[Rascals].value=2.5f;
    db[Golem].deploy=3;
    db[Princess].deploy=1.2f;
    db[Drill].hp=2098; db[Drill].radius=1;
    db[Drill].speed=0;
    names["GoblinDrill"]=Drill;
    names["GoblinCage"]=Cage;
    db[Arrows].crown=120;
    db[Tower].reach=7.62f;
    db[Tower].first=.15f;
    db[EGolem].value=4;
    db[Tesla].radius=1;
    db[Sparky].first=.55f;
    db[Hunter].first=.75f;
    db[Cracker].first=1;
    db[Bowler].first=.85f;
    db[Musk].first=.6f;
    db[Mortar].first=.9f;
    db[Balloon].first=.5f;
    db[Xbow].first=.22f;
    db[IceWiz].first=.3f;
    db[Little].first=.5f;
    db[SkelBarrel].dmg=260; db[SkelBarrel].period=1;
    db[Hog].first=.55f;
    db[Tesla].aa=true;
    db[Inferno].aa=true;
    db[ITower].aa=true;
    db[ESpirit].splash=1.8f;
    db[Heal].splash=1.5f;
    db[Zap].crown=77;
    names["ChampionGuard"]=Guardian;
    names["AngryBarbarian_EV1_2"]=Elite;
    names["DarkPrinceHero_Mount"]=Mount;
    names["MusketeerTurret"]=Turret;
    names["GoblinDrill_EV1"]=Drill;
    names["GoblinCage_EV1_TEMPNAME"]=Cage;
    names["GoblinCage_EV1_GoblinBrawler"]=Brawler;
    names["Furnace_EV1"]=Furnace;
    names["BarbLogBarbarianHero"]=Barbs;
    names["Barbarian_EV1"]=Barbs;
    names["VoodooHog"]=CursePig;
    names["Wallbreaker_mini"]=Wall;
    names["IceWizardHero_IceCube"]=Decoy;
    names["EliteArcherHero_Dummy"]=Decoy;
    names["GoblinDummy"]=Decoy;
    names["Ghost_EV1_Summon_Right"]=Skeletons;
    names["Ghost_EV1_Summon_Left"]=Skeletons;
    names["Skeleton"]=Skeletons; names["Goblin"]=Goblins;
    names["Goblin_Stab"]=Goblins; names["BarrelGoblin"]=Goblins;
    names["SpearGoblin"]=Spear; names["Bat"]=Bats;
    names["Barbarian"]=Barbs; names["Graveyard_rework_Skeleton"]=Skeletons;
    names["RascalGirl"]=Girl; names["GoblinBrawler"]=Brawler;
    names["Ram"]=Rider; names["BrokenCannon"]=Broken; names["DeliveryRecruit"]=Recruits;
    names["Golemite"]=Golemite; names["LavaPups"]=Pup;
    names["ElixirGolem2"]=SmallGolem; names["ElixirGolem4"]=Blob;
    names["PhoenixEgg"]=Egg; names["PhoenixNoRespawn"]=Phoenix;
    names["GoblinDemolisher_kamikaze_form"]=Suicide;
}
inline int lookup(string_view name) {
    auto it=names.find(name);
    if(it!=names.end()) return it->second;
    auto contains=[&](string_view s){return name.find(s)!=name.npos;};
    if(contains("AngryBarbarian"))return Elite;
    if(contains("SkeletonBalloon"))return SkelBarrel;
    if(contains("Skeleton"))return Skeletons;
    if(contains("Barbarian"))return Barbs;
    if(contains("Goblin"))return Goblins;
    if(contains("Guardian"))return Guardian;
    if(contains("Musketeer"))return Turret;
    if(contains("Pig"))return CursePig;
    if(contains("Golemite"))return Golemite;
    if(contains("Recruit"))return Recruits;
    if(contains("Bat"))return Bats;
    if(contains("Phoenix"))return Phoenix;
    return Unknown;
}
} // namespace game
