# Job PX1 notes: party orders and the party brain (PA-2, 3, 5, 11, 14)

Grok's first pass was cut off by the Cursor usage limit before notes, build or self-review. Claude reviewed it, fixed it and wrote these notes (2026-11-29).

## Cases
- **PA-3, the brain drops a real order** (`bot_chat.cpp`): when the party brain returns no orders, the keyword parser runs on the line and logs `order fallback <line>`. A Stop from the parser overrides a brain Attack.
- **PA-5, "don't attack" attacks** (`bot_orders.cpp`): Stop is tested before Attack, and Stay and Follow check for negation.
- **PA-11, a party member says it out loud** (`bot_chat.cpp`): say or shout from a real player in the party counts as an order when it parses as one or names a bot (`order say|shout`). Ordinary /say chat stays chat: no brain call, and free bots nearby still answer and invite. "help with ..." is left to HH.
- **PA-14, "where are you"** (`answerPlace`): a party bot answers with its zone. "where are you going" is the puller recall order again (`bot_pull.cpp`), not a place question. A line naming a member who didn't hear it isn't answered by another bot with its own place.
- **PA-2, a dead party member** (`raiseErrand`, `bot_combat.cpp`): a bot that can raise walks to the body and casts Raise, and "can't raise" is said when nobody in the party can.
  - It waits while anyone in the party is still fighting, so healers heal first.
  - At most one Raise per corpse per 2 minutes, so a player who declines to homepoint isn't asked again every recast.
  - It gives up on a body after 2 minutes of trying.

## Parked
- **Tractor:** cast from beside the body, it brought the corpse nowhere, and an accepted tractor fired again. It's disabled for now.
- **Last-known zone:** "where are you" for a member on another map process.
- **Negated spell orders** ("don't cure him", "don't provoke"; pre-existing): the parser still matches Cast and Provoke words before the negation check. Next round.

## Test
`PA_PLANS/order-fallback.json`, `dont-attack.json`, `say-order.json`, `raise-close.json`. The fallback plan should accept either the "order fallback" line or a Stay carried out by the brain.
