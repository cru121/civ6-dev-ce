-- Dev CE movement rules: test data.
--
--   Ancient roads cost 0.5 (base 1.0) so the road x terrain combination shows from turn 1.
--   Scouts    DEVCE_MRT_DESERT = 50 on TERRAIN_DESERT / TERRAIN_DESERT_HILLS   (desert 0.5, desert on a road 0.25,
--             desert hills 1); DEVCE_USE_ENEMY_ROADS = 1 (keep roads in enemy territory).
--   Warriors  DEVCE_MRT_WOODS = 25 + 25 = 50 on FEATURE_FOREST                  (grass woods 1, grass hills woods 1.5).
--   Enemy roads (CAPABILITY_DEVCE_NO_ENEMY_ROADS on): at war, a Warrior on the enemy's roads pays full terrain cost; a Scout
--   keeps the road. Without this mod's two capability rows, both use enemy roads as in the base game.

INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_DEVCE_NO_ENEMY_ROADS', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_NO_ENEMY_ROADS');

UPDATE Routes SET MovementCost = 0.5 WHERE RouteType = 'ROUTE_ANCIENT_ROAD';

INSERT INTO DevCE_MovementCostReductions (Property, TerrainType, FeatureType) VALUES
	('DEVCE_MRT_DESERT', 'TERRAIN_DESERT',       NULL),
	('DEVCE_MRT_DESERT', 'TERRAIN_DESERT_HILLS', NULL),
	('DEVCE_MRT_WOODS',  NULL,                   'FEATURE_FOREST');

INSERT INTO Types (Type, Kind) VALUES
	('ABILITY_DEVCE_MRT_SCOUT', 'KIND_ABILITY'),
	('ABILITY_DEVCE_MRT_WARRIOR', 'KIND_ABILITY');
INSERT INTO TypeTags (Type, Tag) VALUES
	('ABILITY_DEVCE_MRT_SCOUT', 'CLASS_RECON'),
	('ABILITY_DEVCE_MRT_WARRIOR', 'CLASS_MELEE');
INSERT INTO UnitAbilities (UnitAbilityType, Name, Description) VALUES
	('ABILITY_DEVCE_MRT_SCOUT', 'Dev CE movement test (Scout)', 'Desert -50% movement cost; uses enemy roads.'),
	('ABILITY_DEVCE_MRT_WARRIOR', 'Dev CE movement test (Warrior)', 'Woods -50% movement cost (25 + 25).');

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES
	('DEVCE_MRT_SCOUT_DESERT',       'MODIFIER_UNIT_ADJUST_PROPERTY'),
	('DEVCE_MRT_SCOUT_ENEMY_ROADS',  'MODIFIER_UNIT_ADJUST_PROPERTY'),
	('DEVCE_MRT_WARRIOR_WOODS_A',    'MODIFIER_UNIT_ADJUST_PROPERTY'),
	('DEVCE_MRT_WARRIOR_WOODS_B',    'MODIFIER_UNIT_ADJUST_PROPERTY');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_MRT_SCOUT_DESERT',      'Key', 'DEVCE_MRT_DESERT'),
	('DEVCE_MRT_SCOUT_DESERT',      'Amount', 50),
	('DEVCE_MRT_SCOUT_ENEMY_ROADS', 'Key', 'DEVCE_USE_ENEMY_ROADS'),
	('DEVCE_MRT_SCOUT_ENEMY_ROADS', 'Amount', 1),
	('DEVCE_MRT_WARRIOR_WOODS_A',   'Key', 'DEVCE_MRT_WOODS'),
	('DEVCE_MRT_WARRIOR_WOODS_A',   'Amount', 25),
	('DEVCE_MRT_WARRIOR_WOODS_B',   'Key', 'DEVCE_MRT_WOODS'),
	('DEVCE_MRT_WARRIOR_WOODS_B',   'Amount', 25);
INSERT INTO UnitAbilityModifiers (UnitAbilityType, ModifierId) VALUES
	('ABILITY_DEVCE_MRT_SCOUT',   'DEVCE_MRT_SCOUT_DESERT'),
	('ABILITY_DEVCE_MRT_SCOUT',   'DEVCE_MRT_SCOUT_ENEMY_ROADS'),
	('ABILITY_DEVCE_MRT_WARRIOR', 'DEVCE_MRT_WARRIOR_WOODS_A'),
	('ABILITY_DEVCE_MRT_WARRIOR', 'DEVCE_MRT_WARRIOR_WOODS_B');
