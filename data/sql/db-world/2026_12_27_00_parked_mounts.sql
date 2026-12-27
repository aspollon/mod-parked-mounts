-- mod-parked-mounts: the mount a rider left standing. One creature for all of them; the module gives each the look of
-- its mount and its name. Talking to it (gossip) puts its owner back in the saddle.
DELETE FROM `creature_template` WHERE `entry` = 9905100;
INSERT INTO `creature_template` (`entry`, `name`, `minlevel`, `maxlevel`, `faction`, `npcflag`, `speed_walk`, `speed_run`, `unit_class`, `unit_flags`, `type`, `flags_extra`, `ScriptName`) VALUES
(9905100, 'Mount', 1, 1, 35, 1, 1, 1.14286, 1, 770, 1, 2, 'npc_parked_mount');
DELETE FROM `creature_template_model` WHERE `CreatureID` = 9905100;
INSERT INTO `creature_template_model` (`CreatureID`, `Idx`, `CreatureDisplayID`, `DisplayScale`, `Probability`) VALUES
(9905100, 0, 2404, 1, 1);
