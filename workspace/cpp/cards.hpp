#ifndef CR_BENCHMARK_CARDS_HPP
#define CR_BENCHMARK_CARDS_HPP

#include <array>
#include <cstdint>
#include <string_view>

namespace cr::cards {

// CRForge 16.635.8 S1 card pool, matching seasons/s1-preview/CARDS.md.
// During play, read Placement::effective_cost for the actual cost.
enum class Kind { troop, building, spell };

struct Card {
    std::int64_t id;
    std::string_view name;
    int base_cost;
    Kind kind;
};

inline constexpr Card Knight{26000000, "Knight", 3, Kind::troop};
inline constexpr Card Archer{26000001, "Archer", 3, Kind::troop};
inline constexpr Card Giant{26000003, "Giant", 5, Kind::troop};
inline constexpr Card Balloon{26000006, "Balloon", 5, Kind::troop};
inline constexpr Card Witch{26000007, "Witch", 5, Kind::troop};
inline constexpr Card Barbarians{26000008, "Barbarians", 5, Kind::troop};
inline constexpr Card Golem{26000009, "Golem", 8, Kind::troop};
inline constexpr Card Skeletons{26000010, "Skeletons", 1, Kind::troop};
inline constexpr Card Valkyrie{26000011, "Valkyrie", 4, Kind::troop};
inline constexpr Card SkeletonArmy{26000012, "SkeletonArmy", 3, Kind::troop};
inline constexpr Card Bomber{26000013, "Bomber", 2, Kind::troop};
inline constexpr Card Musketeer{26000014, "Musketeer", 4, Kind::troop};
inline constexpr Card BabyDragon{26000015, "BabyDragon", 4, Kind::troop};
inline constexpr Card MiniPekka{26000018, "MiniPekka", 4, Kind::troop};
inline constexpr Card GiantSkeleton{26000020, "GiantSkeleton", 6, Kind::troop};
inline constexpr Card HogRider{26000021, "HogRider", 4, Kind::troop};
inline constexpr Card IceWizard{26000023, "IceWizard", 3, Kind::troop};
inline constexpr Card RoyalGiant{26000024, "RoyalGiant", 6, Kind::troop};
inline constexpr Card SkeletonWarriors{26000025, "SkeletonWarriors", 3, Kind::troop};
inline constexpr Card Princess{26000026, "Princess", 3, Kind::troop};
inline constexpr Card LavaHound{26000029, "LavaHound", 7, Kind::troop};
inline constexpr Card IceSpirits{26000030, "IceSpirits", 1, Kind::troop};
inline constexpr Card FireSpirits{26000031, "FireSpirits", 1, Kind::troop};
inline constexpr Card Bowler{26000034, "Bowler", 5, Kind::troop};
inline constexpr Card RageBarbarian{26000035, "RageBarbarian", 4, Kind::troop};
inline constexpr Card BattleRam{26000036, "BattleRam", 4, Kind::troop};
inline constexpr Card IceGolemite{26000038, "IceGolemite", 2, Kind::troop};
inline constexpr Card MegaMinion{26000039, "MegaMinion", 3, Kind::troop};
inline constexpr Card BlowdartGoblin{26000040, "BlowdartGoblin", 3, Kind::troop};
inline constexpr Card GoblinGang{26000041, "GoblinGang", 3, Kind::troop};
inline constexpr Card ElectroWizard{26000042, "ElectroWizard", 4, Kind::troop};
inline constexpr Card AngryBarbarians{26000043, "AngryBarbarians", 6, Kind::troop};
inline constexpr Card Hunter{26000044, "Hunter", 4, Kind::troop};
inline constexpr Card Assassin{26000046, "Assassin", 3, Kind::troop};
inline constexpr Card DarkWitch{26000048, "DarkWitch", 4, Kind::troop};
inline constexpr Card Bats{26000049, "Bats", 2, Kind::troop};
inline constexpr Card Ghost{26000050, "Ghost", 3, Kind::troop};
inline constexpr Card MiniSparkys{26000052, "MiniSparkys", 4, Kind::troop};
inline constexpr Card Rascals{26000053, "Rascals", 5, Kind::troop};
inline constexpr Card MovingCannon{26000054, "MovingCannon", 5, Kind::troop};
inline constexpr Card SkeletonBalloon{26000056, "SkeletonBalloon", 3, Kind::troop};
inline constexpr Card Wallbreakers{26000058, "Wallbreakers", 2, Kind::troop};
inline constexpr Card RoyalHogs{26000059, "RoyalHogs", 5, Kind::troop};
inline constexpr Card Fisherman{26000061, "Fisherman", 3, Kind::troop};
inline constexpr Card ElectroDragon{26000063, "ElectroDragon", 5, Kind::troop};
inline constexpr Card Firecracker{26000064, "Firecracker", 3, Kind::troop};
inline constexpr Card MightyMiner{26000065, "MightyMiner", 4, Kind::troop};
inline constexpr Card ArcherQueen{26000072, "ArcherQueen", 5, Kind::troop};
inline constexpr Card SkeletonDragons{26000080, "SkeletonDragons", 4, Kind::troop};
inline constexpr Card ElectroSpirit{26000084, "ElectroSpirit", 1, Kind::troop};
inline constexpr Card ElectroGiant{26000085, "ElectroGiant", 7, Kind::troop};
inline constexpr Card Phoenix{26000087, "Phoenix", 4, Kind::troop};
inline constexpr Card GoblinDemolisher{26000095, "GoblinDemolisher", 4, Kind::troop};
inline constexpr Card Berserker{26000102, "Berserker", 2, Kind::troop};
inline constexpr Card MinionGiant{26000107, "MinionGiant", 4, Kind::troop};
inline constexpr Card Cannon{27000000, "Cannon", 3, Kind::building};
inline constexpr Card GoblinHut{27000001, "GoblinHut", 4, Kind::building};
inline constexpr Card Mortar{27000002, "Mortar", 4, Kind::building};
inline constexpr Card InfernoTower{27000003, "InfernoTower", 5, Kind::building};
inline constexpr Card Tesla{27000006, "Tesla", 4, Kind::building};
inline constexpr Card ElixirCollector{27000007, "Elixir Collector", 6, Kind::building};
inline constexpr Card Xbow{27000008, "Xbow", 6, Kind::building};
inline constexpr Card Tombstone{27000009, "Tombstone", 3, Kind::building};
inline constexpr Card FirespiritHut{27000010, "FirespiritHut", 4, Kind::troop};
inline constexpr Card GoblinDrill{27000013, "GoblinDrill", 4, Kind::building};
inline constexpr Card Fireball{28000000, "Fireball", 4, Kind::spell};
inline constexpr Card Arrows{28000001, "Arrows", 3, Kind::spell};
inline constexpr Card GoblinBarrel{28000004, "GoblinBarrel", 3, Kind::spell};
inline constexpr Card Lightning{28000007, "Lightning", 6, Kind::spell};
inline constexpr Card Zap{28000008, "Zap", 2, Kind::spell};
inline constexpr Card Poison{28000009, "Poison", 4, Kind::spell};
inline constexpr Card Graveyard{28000010, "Graveyard", 5, Kind::spell};
inline constexpr Card Log{28000011, "Log", 2, Kind::spell};
inline constexpr Card Tornado{28000012, "Tornado", 3, Kind::spell};
inline constexpr Card Earthquake{28000014, "Earthquake", 3, Kind::spell};
inline constexpr Card BarbLog{28000015, "BarbLog", 2, Kind::spell};
inline constexpr Card Heal{28000016, "Heal", 1, Kind::troop};
inline constexpr Card Snowball{28000017, "Snowball", 2, Kind::spell};
inline constexpr Card RoyalDelivery{28000018, "RoyalDelivery", 3, Kind::spell};
inline constexpr std::int64_t King_PrincessTowers = 159000000;

inline constexpr std::array<Card, 79> s1_cards{
    Knight, Archer, Giant, Balloon, Witch,
    Barbarians, Golem, Skeletons, Valkyrie, SkeletonArmy,
    Bomber, Musketeer, BabyDragon, MiniPekka, GiantSkeleton,
    HogRider, IceWizard, RoyalGiant, SkeletonWarriors, Princess,
    LavaHound, IceSpirits, FireSpirits, Bowler, RageBarbarian,
    BattleRam, IceGolemite, MegaMinion, BlowdartGoblin, GoblinGang,
    ElectroWizard, AngryBarbarians, Hunter, Assassin, DarkWitch,
    Bats, Ghost, MiniSparkys, Rascals, MovingCannon,
    SkeletonBalloon, Wallbreakers, RoyalHogs, Fisherman, ElectroDragon,
    Firecracker, MightyMiner, ArcherQueen, SkeletonDragons, ElectroSpirit,
    ElectroGiant, Phoenix, GoblinDemolisher, Berserker, MinionGiant,
    Cannon, GoblinHut, Mortar, InfernoTower, Tesla,
    ElixirCollector, Xbow, Tombstone, FirespiritHut, GoblinDrill,
    Fireball, Arrows, GoblinBarrel, Lightning, Zap,
    Poison, Graveyard, Log, Tornado, Earthquake,
    BarbLog, Heal, Snowball, RoyalDelivery,
};

constexpr const Card* find(std::int64_t id) {
    for (const auto& card : s1_cards) {
        if (card.id == id) {
            return &card;
        }
    }
    return nullptr;
}

}  // namespace cr::cards

#endif
