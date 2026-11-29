# Follow-up for HH (after your first pass)

Ideas from a comparable project, which ran a real NM loop on LandSandBoat. Check and use what fits:
1. **Placeholders from the server, not guides:** take an NM's placeholders from its Lua `phList` (`scripts/zones/<zone>/mobs/<NM>.lua`, or whatever the server uses now) and its exact mob ids, not bg-wiki coordinates. An NM always outranks its placeholder.
2. **Valkurm Emperor is special:** it's level 29–30 and its lottery can put it at many spawn points (they counted about 50). After killing the placeholder quota, do one short NM-only sweep of those points before moving on.
3. **Cycling is the timer:** a crew farming several NMs kills each placeholder once per visit and moves on to the next camp, rather than standing through a 5-minute respawn. Use this for a hunt member farming an NM for itself (not when helping a player, who decides where to wait).
4. **Check the drop name.** Bots here log "wants Emperor Hairpin, no drop". Their data says Valkurm Emperor drops the **Empress Hairpin** (id 15224). Check which item the bots want and which one the server's drop table really lists, then fix the drop index and the want lists to agree with the server.
