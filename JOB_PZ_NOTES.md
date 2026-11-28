## Review fixes

- `bot_ai.cpp` charm messages, not a bug: `UnableToUseJa` and `UnableToUseJa2` are the generated names. `data/enums/msg_basic.yaml` keys `unable_to_use_ja` and `unable_to_use_ja2` become those Pascal names, and `server-grokbuild` already sends them (`player_controller.cpp`, `ability_state.cpp`). The handwritten `UnableToUseJobAbility` headers are the older trees.
- `cohortMeetFirst` fixed: it returns false once `cohortErrand` is set, so a mission, job, subjob, hourglass, or bag trip that has left the meeting zone keeps walking, and the home walk no longer pulls it back.
- Pool errand invites fixed: a pool bot on an errand declines a pool invite (`botCohort == 0`), and `errandBlock` drops a queued invite when the asked bot's cohort is 0 and it has a mission, hourglass, or bag. A same-cohort Famiglia invite is still taken.
- Charm refusal give-up fixed: `noteCharmResult` counts a refusal toward `bstFails`, so `kCharmGiveUp` still switches the bot to jugs. A refusal sets no recast, and that was the retry.
- Charm refusal match fixed: a battle message counts only within 800 ms of the Charm packet (two logic ticks). Too far, can't see, and already claimed must name the charm mob. Already has a pet and someone's pet must carry Charm's ability id.
- `wearOwned` fixed: `bstCharm` is cleared when the bot is no longer a solo beastmaster, or when the attempt is older than 3 seconds, so a job change cannot leave the charm staff on forever.
- Recruiting errands fixed: `onMission`, `jobUnlock`, `subjobWalk`, `onHourglass`, and `onBags` return while `recruitByLeader` is set. `chargeKinetic` yields only for `holdsCohortParty`, and a job-item fetch leaves any party that is not one.
- Replacement rod fixed: when the broken rod is not for sale, or the purse cannot cover it, `replacementRod` buys the cheapest open rod the shopping budget can pay for. `shopForFishing` skips the buy when `holdingFishing` already has a usable rod.
- Fishing invite log fixed: `ends fishing with` and `noteInteraction("invite")` run in `acceptInvite`, next to `stopFishing`. A decline (`zoneLoopAvoids`, a party row, no weapon) no longer counts the invite.
- Broken-rod phase fixed: after `restockTackle` the trip phase is set to `kFishWalk` before returning, so the next tick does not send `RequestEndMiniGame` with the old reel.
