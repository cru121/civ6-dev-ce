-- Dev CE AutoTest: every feature on, test-only data keyed on DEVCE_AT_* properties (the tests set those from Lua, so nothing
-- depends on policies or the old test mods). Throwaway games only.

-- Feature switches (Features.h). Game capabilities are read when the game starts.
INSERT OR IGNORE INTO Types (Type, Kind) VALUES
	('CAPABILITY_DEVCE_UPGRADE_RULES', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_UPGRADE_FALLBACK', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_GOLD_PURCHASE', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_FOOD_PRODUCTION', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_DISTRICT_CITIZENS', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_CITY_RADIUS', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_BARBARIAN_PEACE', 'KIND_CAPABILITY'),
	('CAPABILITY_ANARCHY_POLICIES', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_UNIT_STEALTH', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_HIDDEN_NATIONALITY', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_NO_ENEMY_ROADS', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES
	('CAPABILITY_DEVCE_UPGRADE_RULES'),
	('CAPABILITY_DEVCE_UPGRADE_FALLBACK'),
	('CAPABILITY_DEVCE_GOLD_PURCHASE'),
	('CAPABILITY_DEVCE_FOOD_PRODUCTION'),
	('CAPABILITY_DEVCE_DISTRICT_CITIZENS'),
	('CAPABILITY_DEVCE_CITY_RADIUS'),
	('CAPABILITY_DEVCE_BARBARIAN_PEACE'),
	('CAPABILITY_ANARCHY_POLICIES'),
	('CAPABILITY_DEVCE_UNIT_STEALTH'),
	('CAPABILITY_DEVCE_HIDDEN_NATIONALITY'),
	('CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE'),
	('CAPABILITY_DEVCE_NO_ENEMY_ROADS');

-- BuildingGates: the Monument only while the city property DEVCE_AT_BUILDING_GATE is >= 1.
INSERT OR IGNORE INTO DevCE_BuildingGates (BuildingType, Property, Description) VALUES
	('BUILDING_MONUMENT', 'DEVCE_AT_BUILDING_GATE', 'Dev CE AutoTest: needs DEVCE_AT_BUILDING_GATE.');

-- TechGates: Pottery only while the player property DEVCE_AT_TECH_GATE is >= 1; Craftsmanship only with DEVCE_AT_CIVIC_GATE.
INSERT OR IGNORE INTO DevCE_TechnologyGates (TechnologyType, Property, Description) VALUES
	('TECH_POTTERY', 'DEVCE_AT_TECH_GATE', 'Dev CE AutoTest: needs DEVCE_AT_TECH_GATE.');
INSERT OR IGNORE INTO DevCE_CivicGates (CivicType, Property, Description) VALUES
	('CIVIC_CRAFTSMANSHIP', 'DEVCE_AT_CIVIC_GATE', 'Dev CE AutoTest: needs DEVCE_AT_CIVIC_GATE.');
-- The AI players never get these properties, so both gates stay shut for them all game (test AIGates).

-- UpgradeRules (test UpgradeRules):
--   building prerequisite: the Skirmisher (Scout upgrade) needs a Granary in the city whose borders the unit stands in
--     (no other test uses the Skirmisher);
--   build-disabled: a player can be given DEVCE_AT_KNIGHT_BUILD_DISABLED (Lua Player:AttachModifierByID), after which its
--     Heavy Chariots must not upgrade into the Knight (no other test uses the Knight; the modifier stays for the game).
INSERT OR IGNORE INTO Unit_BuildingPrereqs (Unit, PrereqBuilding) VALUES ('UNIT_SKIRMISHER', 'BUILDING_GRANARY');
INSERT OR IGNORE INTO Modifiers (ModifierId, ModifierType) VALUES ('DEVCE_AT_KNIGHT_BUILD_DISABLED', 'MODIFIER_PLAYER_UNIT_BUILD_DISABLED');
INSERT OR IGNORE INTO ModifierArguments (ModifierId, Name, Value) VALUES ('DEVCE_AT_KNIGHT_BUILD_DISABLED', 'UnitType', 'UNIT_KNIGHT');
