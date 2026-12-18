#pragma once
#include "cr_arena.hpp"
#include "cards.hpp"
#include <cmath>
#include <algorithm>
#include <array>
#include <vector>
#include <map>
#include <string>
#include <string_view>

namespace river {
using namespace std;
using cr::cards::find_stats;
using cr::cards::find;

// Compact local indices. The mappings are only for card IDs in hand/events.
enum Card {
    Knight=0, Archers, Goblins, Giant, Pekka, Minions, Balloon, Witch, Barbarians,
    Golem, Skeletons, Valk, Army, Bomber, Musk, Baby, Prince, Wizard, Mini, Spears,
    BigSkel, Hog, IceWiz=23, RG, Guards, Princess, DarkPrince, Lava=29, Ice, Fire,
    Miner, Sparky, Bowler, Lumber, Ram, InfernoD, IceGolem, MegaMinion, Dart,
    Gang, Ewiz, Elites, Hunter, Bandit=46, Recruits, NightWitch, Bats, Ghost,
    RamRider, Zappies, Rascals, Cart, MegaKnight, SkelBarrel, Machine, Wall,
    Pigs, GG, Fisher, Magic, Edrag, Cracker, Mighty, EGolem=67, Healer,
    Queen=72, GK=74, Monk=77, Dragons=80, Mother=83, Spirit, EGiant,
    Phoenix=87, Little=93, Demo=95, Berserk=102, MinionG=107,
    Cannon=120, Hut, Mortar, Inferno, Bomb, Tesla=126, Pump, Xbow, Tomb, Furnace,
    Cage=132, Drill,
    Fireball=140, Arrows, Rage, Rocket, Barrel, Freeze, Lightning=147, Zap,
    Poison, Grave, Log, Nado, Quake=154, BarbLog, Heal, Snow, Delivery,
    Tower=160, King, Pup, Golemite, Brawler, Guard, Ranger, Blob, Unknown, Types
};
constexpr int cid(int k) { return k<120?26000000+k:k<140?27000000+k-120:28000000+k-140; }
int key(cr::Id raw) {
    if (raw>=26000000 && raw<26000120) return int(raw-26000000);
    if (raw>=27000000 && raw<27000020) return int(raw-27000000)+120;
    if (raw>=28000000 && raw<28000020) return int(raw-28000000)+140;
    return Unknown;
}
template<class... I> bool is(int x,I... l) { return ((x==l)||...); }
float sq(float a){return a*a;}
float cap(float a){return clamp(a,0.f,1.f);}
struct P {
    float x=0,y=0;
    P operator+(P a)const{return {x+a.x,y+a.y};}
    P operator-(P a)const{return {x-a.x,y-a.y};}
    P operator*(float q)const{return {x*q,y*q};}
    float norm()const{return x*x+y*y;}
    int lane()const{return x>=9;}
};
float d2(P a,P b){return (a-b).norm();}
float dist(P a,P b){return sqrt(d2(a,b));}
float laneX(int lane){return lane?14.5f:3.5f;}
P home(int lane){return {laneX(lane),6.5f};}
P away(int lane){return {laneX(lane),25.5f};}
bool spell(int k){return k>=Fireball && k<=Delivery && k!=Heal;}
bool siege(int k){return k==Mortar||k==Xbow;}
bool direct(int k){return is(k,Barrel,Miner,Drill,Grave);}
bool building(int k){return k>=Cannon&&k<=Cage&&k!=Furnace;}
bool spirit(int k){return is(k,Spirit,Ice,Fire,Heal);}
bool heavy(int k){return is(k,Golem,Lava,EGiant,GG,Giant,RG,BigSkel,Pekka,MegaKnight);}
bool primary(int k){return is(k,Hog,RG,MinionG,Wall,Ram,RamRider,Pigs,SkelBarrel,Balloon,EGolem,Giant,Golem,Lava,GG,EGiant)||siege(k)||direct(k);}
struct Spec {
    int k=Unknown, count=1, cost=3, crown=0;
    float hp=900, hit=200, range=1.1, period=1.2, speed=1.2, radius=.38, area=0, first=.45, shield=0;
    bool air=false, aa=false, win=false, fixed=false;
};
Spec db[Types];
map<string_view,int,less<>> unitKeys;
int kind(const cr::Entity& e) {
    auto it=unitKeys.find(e.name);
    if(it!=unitKeys.end())return it->second;
    string_view name=e.name;
    if (name.starts_with("AngryBarbarian"))return Elites;
    if (name.starts_with("DarkPrince"))return DarkPrince;
    if (name.starts_with("BarbLogBarbarian"))return Barbarians;
    if (name.starts_with("GoblinDrill"))return Drill;
    if (name.starts_with("GoblinDemolisher"))return Demo;
    if (name.starts_with("GoblinCage"))return name.find("Brawler")!=string_view::npos?Brawler:Cage;
    if (name.starts_with("SkeletonWarrior"))return Guards;
    if (name.starts_with("GoblinHut"))return Hut;
    if (name.starts_with("SpearGoblin"))return Spears;
    if (name.starts_with("Ghost"))return Ghost;
    if (name.starts_with("Berserker"))return Berserk;
    if (name.starts_with("RoyalHog"))return Pigs;
    if (name.starts_with("Witch_EV1_"))return Skeletons;
    if (name.starts_with("Skeleton"))return Skeletons;
    if (name.starts_with("Barbarian"))return Barbarians;
    if (name.starts_with("Goblin"))return Goblins;
    if (name.starts_with("Bat"))return Bats;
    if (name.starts_with("Phoenix"))return Phoenix;
    return Unknown;
}
void setup() {
    unitKeys.clear();
    for(int k=0;k<Types;k++){
        Spec t; t.k=k;
        if(auto c=k<Tower?find(cid(k)):nullptr) {
            auto& a=c->stats;
            t.cost=c->base_cost; t.crown=c->ranked_crown_damage;
            t.fixed=building(k);
            t.air=a.flying.value_or(false);t.aa=a.targets_air.value_or(false);t.win=a.buildings_only.value_or(false);
            t.hp=a.ranked_hitpoints.value_or(800);
            t.hit=a.ranked_damage.value_or(t.fixed?0:160);
            t.period=clamp(a.hit_speed_ms.value_or(1200)*.001f,.3f,10.f);
            t.speed=t.fixed?0:a.move_speed.value_or(60)*.02f;
            t.range=a.range.value_or(1100)*.001f;
            t.area=a.splash.value_or(false)?1.15f:0.f;
            t.radius=t.fixed?1.05f:t.hp>3800?.72f:t.hp>1600?.51f:t.hp<500?.29f:.39f;
            t.first=t.range>=3?.70f:.43f;
            for(int f=0;f<3;++f)if(auto s=find_stats(cid(k),f);s&&!s->unit.empty()&&!spell(k))unitKeys[s->unit]=k;
        }
        db[k]=t;
    }
    for(int k:{Archers,Dragons,Wall,Elites}) db[k].count=2;
    for(int k:{Minions,Spears,Skeletons,Guards,Zappies}) db[k].count=3;
    for(int k:{Goblins,Pigs})db[k].count=4;
    db[Bats].count=db[Barbarians].count=5;
    db[Recruits].count=6;db[Army].count=15;
    db[Gang].count=3;
    db[Hunter].first=.53;
    db[Bandit].first=.25;
    db[Hog].radius=.56;
    db[Sparky].first=.55;
    db[Ghost].first=.3;
    db[Knight].first=.35;db[Mini].first=.45;
    db[Balloon].first=.12;db[Hog].first=.55;
    db[Hunter].hit=870;db[Cracker].hit=405;
    db[Wizard].area=1.5;db[Witch].area=1.1;
    db[Goblins].range=.55;
    db[Guards].shield=db[Recruits].shield=364;db[DarkPrince].shield=379;
    db[Rascals].count=1;
    db[Magic].area=.8;db[Magic].hit=245;
    db[Ewiz].hit=376;db[Ewiz].area=.7;
    db[Edrag].area=2;db[Bowler].area=1.6;db[Valk].area=1.75;
    db[Little].period=.68;
    db[Mighty].hit=220;db[InfernoD].hit=185;db[Inferno].hit=215;
    db[MinionG].air=true; db[MinionG].win=true;
    db[Xbow].range=db[Mortar].range=12.25f;
    db[Mortar].first=1;db[Mortar].area=2;
    db[Ram].hit=916;db[Ram].speed=2.2;
    db[Prince].speed=1.85;db[DarkPrince].speed=1.85;db[RamRider].speed=2;
    db[SkelBarrel].hit=0;
    db[Healer].first=.5;db[Elites].first=.42;
    db[EGolem].period=1.1;db[Witch].period=.97;
    db[MinionG].range=4;
    db[Furnace].hit=345;db[Furnace].area=1.3;
    for(int k:{Ice,Fire,Spirit,Heal}){db[k].first=.25;db[k].area=1.65;db[k].aa=true;}
    db[Spirit].area=2.3;
    for(int k:{Hog,RG,Giant,Pigs,Wall,SkelBarrel,Lava,Golem,GG,EGiant,Balloon,IceGolem,EGolem,Ram,RamRider})db[k].win=true;
    for(int k:{Tower,King}){
        auto& t=db[k];t.fixed=t.aa=true;t.hit=k==Tower?173:176;
        t.radius=k==Tower?1.15f:1.7f;t.range=k==Tower?7.5f:7.f;
        t.speed=0;t.first=.5;t.period=k==Tower?.8f:1;
    }
    db[Pup]=db[Minions];db[Pup].hit=90;db[Pup].hp=329;
    db[Golemite]=db[IceGolem];db[Golemite].hp=1640;db[Golemite].hit=100;
    db[Brawler]=db[Lumber];db[Brawler].hp=2200;db[Brawler].hit=454;db[Brawler].period=1.1;
    db[Guard]=db[Knight];db[Guard].hp=2700;
    db[Ranger]=db[Archers];db[Ranger].hp=424;db[Ranger].hit=206;
    db[Blob]=db[EGolem];db[Blob].hp=1100;db[Blob].speed=1.6;db[Blob].hit=210;
    for(int k=Pup;k<Types;k++)db[k].k=k;
    unitKeys.insert_or_assign("Skeleton",Skeletons);
    unitKeys["Goblin"]=Goblins;unitKeys["SpearGoblin"]=Spears;unitKeys["Barbarian"]=Barbarians;
    unitKeys["Bat"]=Bats;unitKeys["Archer"]=Archers;unitKeys["Minion"]=Minions;
    unitKeys["LavaPups"]=Pup;unitKeys["Golemite"]=Golemite;unitKeys["GoblinBrawler"]=Brawler;
    unitKeys["RascalGirl"]=Ranger;unitKeys["RascalBoy"]=Rascals;
    unitKeys["ElixirGolemite"]=unitKeys["ElixirBlob"]=Blob;
    unitKeys["RoyalHog"]=unitKeys["RoyalHog_EV1"]=Pigs;
    unitKeys["SkeletonDragon"]=Dragons;unitKeys["RoyalRecruit"]=Recruits;
    unitKeys["ChampGuard"]=unitKeys["ChampionGuard"]=Guard;
    unitKeys["Graveyard_rework_Skeleton"]=Skeletons;
    unitKeys["BarrelGoblin"]=unitKeys["Goblin_Stab"]=Goblins;
    unitKeys["ElixirGolem1"]=EGolem;
    unitKeys["ElixirGolem2"]=unitKeys["ElixirGolem4"]=Blob;
    unitKeys["DeliveryRecruit"]=Recruits;
    unitKeys["Furnace_rework"]=unitKeys["Furnace_EV1"]=Furnace;
    unitKeys["IceWizardHero_IceCube"]=unitKeys["PhoenixEgg"]=Skeletons;
    unitKeys["BarbLogBarbarianHero"]=Barbarians;
    unitKeys["GoblinDummy"]=unitKeys["SpearGoblin_Dummy"]=Skeletons;
    unitKeys["MiniZapMachine"]=Zappies;
    unitKeys["GoblinDrill"]=unitKeys["GoblinDrill_EV1"]=Drill;
    unitKeys["MusketeerTurret"]=Cannon;
    unitKeys["SkeletonTrooper"]=Recruits;
    unitKeys["Ghost_EV1_Summon_Left"]=unitKeys["Ghost_EV1_Summon_Right"]=Skeletons;
    db[Drill].hit=0;db[Drill].fixed=true;db[Drill].speed=0;
    db[Demo].area=1.6; db[Fisher].first=.6;
    unitKeys["electro_dragon_ev1"]=Edrag;
}
float value(int k){
    switch(k){
    case Unknown:return 1.0;case Skeletons:return .29;case Bats:return .4;case Spears:case Goblins:return .55;
    case Rascals:return 2.5;case Ranger:return 1.25;case Gang:return .55;
    case Ram:return 1.9;case Golem:return 6;case Lava:return 4.6;
    case SkelBarrel:return 1.45;case Pup:return .48;case Golemite:return 1.05;
    case Cage:return 1.25;case Brawler:return 3;case Blob:return .95;
    case King:case Tower:return 0;
    default:return db[k].cost*1.f/db[k].count;
    }
}
} // namespace river
