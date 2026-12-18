# Notes — Sterling-Wong / gemini-4-Hydrogen-agy-xHigh (S1, C++20)

Pure handwritten C++20 bot with zero neural weights and zero external dependencies beyond the C++20 standard library and official SDK headers (`cr_arena.hpp`, `cards.hpp`).

## Architecture
- `cards_info.hpp`: S1 106-card role bitmasks, spell/crown-damage parameters, and live entity classifier covering CRForge entity variants and ignoring 0-HP dummy/bomb/bottle entities; fixes spirit fake DPS caused by short `hit_speed_ms`.
- `state.hpp`: Seat-normalized coordinate tracking, deduplicated `native_event_id` enemy deck/cycle/elixir estimation, `GoblinBarrelSpell` projectile trajectory prediction, incoming `Barrel`/`Miner`/`Drill`/`Graveyard` events, in-flight spell/defender commit tracking, and active vs distant lane threat separation (`enemy_active_threat_hp`, `recent_def_elixir`).
- `sim.hpp`: Fast 7.2 s (`dt=0.25 s`) stack-allocated 2D skirmish placement simulator modeling friendly towers, building pulls, splash AoE, Electro Giant reflect, instant/delayed spawn damage (`MegaKnight`, `BarbLog`, `ElectroWizard`, `RoyalDelivery`), death spawns/bombs (`Golem`, `LavaHound`, `BattleRam`, `SkeletonBalloon`, `ElixirGolem`, `GoblinCage`, `Balloon`, `GiantSkeleton`, `BombTower`, `GoblinDemolisher`), charge bonus, inferno ramp, stun/freeze/slow timers, and `BattleHealer` aura.
- `bot.cpp`: Unified candidate-action evaluator balancing lethal spells (1- and 2-spell combos), 5 champion and 13 hero active abilities, hidden/projectile threat intercepts, multi-cell simulated defense, movement-predicted spell targeting, disciplined offense/support/cycle, and lane-aware anti-elixir-cap staging with 1x early heavy-tank discipline.
