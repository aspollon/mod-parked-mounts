-- mod-parked-mounts: the names riders gave their mounts, one per mount spell.
CREATE TABLE IF NOT EXISTS `character_parked_mount_names` (
  `guid` INT UNSIGNED NOT NULL,
  `spell` INT UNSIGNED NOT NULL,
  `name` VARCHAR(32) NOT NULL,
  PRIMARY KEY (`guid`, `spell`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
