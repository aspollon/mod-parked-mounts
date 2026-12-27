-- mod-parked-mounts: both a spell click (the get-on cursor) and a talk, so a right-click reaches the module either way.
UPDATE `creature_template` SET `npcflag` = 16777217 WHERE `entry` = 9905100;
