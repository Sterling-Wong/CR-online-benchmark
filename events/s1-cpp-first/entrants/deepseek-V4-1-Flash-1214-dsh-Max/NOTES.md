# Strategy notes

A hand-written C++20 heuristic bot for the S1 fixed-deck ladder.

- **Public-state only**: reads hands, next card, towers, entities, events and the action mask from the public observation.
- **Defence**: groups enemies that can be hit by a candidate card, estimates their tower-arrival and the time the tower plus the candidate can kill them, and chooses the cheapest action that removes the most tower damage. One-shot spirits are evaluated as bursts; defensive buildings are valued for pulling building-targeting troops. Emergency states block all non-defence spending.
- **Offence**: keeps a lane push, supports a strong frontline while holding an elixir reserve, starts win conditions/tanks with lane-aware placements, uses value-checked spells, and cycles cheap cards towards win conditions.
- **Elixir**: tracks the opponent's elixir from public play events and public regeneration while withholding cards for defence.
- **Abilities**: activates hero/champion abilities when the source is engaged, with extra guards for movement abilities so defenders are not pulled out of position.
