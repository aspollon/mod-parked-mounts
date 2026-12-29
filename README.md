# mod-parked-mounts

Mounts that stay in the world, for [Conquest of Azeroth](https://github.com/jealous-sound/azerothcore-wotlk-coa) servers
(and AzerothCore). Made for [AFK Realm](https://github.com/aspollon/AFK-Realm).

- **Calling:** using a mount calls it, at once and with a whistle like a hunter's for his pet: it comes running from a little way off (about 30 yards, on a path it can
  take) to your right hand, riderless.
- **Riding:** over your mount the cursor turns into the get-on arrow (as on a vehicle seat); right-click and you are
  in the saddle at once. Getting off is the mount button as always.
- **Getting off:** it stays where you got off, facing the way you faced, until you come back, call it elsewhere, ride
  far away (250 yards), change lands, log out, or 30 minutes pass.
- **Calling it over:** use the same mount again and it walks up to you from where it stands.
- **Sending it home:** the *Send home* button under the target frame, or `.mount home`.
  Calling another mount sends the first one home: one mount waits for you at a time.
- **Flying:** nobody gets off high in the air; land first.
- **In the interface:** left-click your waiting mount: two buttons under the target frame name it or send it home (the
  small ParkedMounts add-on in `client/AddOns`, which AFK Realm hands to the players).
- **Names:** `.mount name Thunderhoof` names the mount you ride or the one standing by you (`.mount name` alone takes the
  name away). Everyone sees the name over it, with "<Your name>'s Mount" beneath (this
  needs AFK Roleplay's add-on from mod-ollama-chat-coa and the AFK64 client, which show names the realm gives).
- Others can look at your mount but not ride it or hurt it.
- In dungeons, raids, battlegrounds and arenas, in combat and for bots, mounts work as they always did, so the bots'
  following and mounting is untouched.

Settings: `conf/mod_parked_mounts.conf.dist` (on/off, minutes, range, how high is "in the air").

How it works: the mount aura is let through and taken off on the next tick, and a creature with the mount's look
(9905100) is put beside the rider; taking the aura off by hand leaves that creature where the rider stood. A click
casts the same mount spell at once. The mount spell's own cast is stopped before its cast bar, so calling takes no time.

License: GPL-3.0, like AzerothCore.
