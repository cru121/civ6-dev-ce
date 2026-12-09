-- Dev CE local great people: test data (per-class mode).
--
--   Monument (every city)  +6 scientist, +3 engineer (Building_GreatPersonPoints: local to the city)
--                          +3 artist via MODIFIER_SINGLE_CITY_ADJUST_GREAT_PERSON_POINT (check: this city or the capital?)
--   Palace (capital)       +4 merchant
--   God King               +100% scientist (player %, applies to every city)
-- First thresholds (Standard): candidate cost (ancient 30 / classical 60 ...) + 0, then + 100, + 200 ...

INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE');
DELETE FROM GameCapabilityDependencies WHERE GameCapability IN ('CAPABILITY_GREAT_PEOPLE_RECRUIT_WITH_GOLD', 'CAPABILITY_GREAT_PEOPLE_RECRUIT_WITH_FAITH');
DELETE FROM GameCapabilities WHERE GameCapability IN ('CAPABILITY_GREAT_PEOPLE_RECRUIT_WITH_GOLD', 'CAPABILITY_GREAT_PEOPLE_RECRUIT_WITH_FAITH');

INSERT OR REPLACE INTO Building_GreatPersonPoints (BuildingType, GreatPersonClassType, PointsPerTurn) VALUES
	('BUILDING_MONUMENT', 'GREAT_PERSON_CLASS_SCIENTIST', 6),
	('BUILDING_MONUMENT', 'GREAT_PERSON_CLASS_ENGINEER', 3),
	('BUILDING_PALACE', 'GREAT_PERSON_CLASS_MERCHANT', 4);

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES
	('DEVCE_LGPT_MONUMENT_ARTIST', 'MODIFIER_SINGLE_CITY_ADJUST_GREAT_PERSON_POINT'),
	('DEVCE_LGPT_GOD_KING_SCIENTIST', 'MODIFIER_PLAYER_ADJUST_GREAT_PERSON_POINTS_PERCENT');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_LGPT_MONUMENT_ARTIST', 'GreatPersonClassType', 'GREAT_PERSON_CLASS_ARTIST'),
	('DEVCE_LGPT_MONUMENT_ARTIST', 'Amount', 3),
	('DEVCE_LGPT_GOD_KING_SCIENTIST', 'GreatPersonClassType', 'GREAT_PERSON_CLASS_SCIENTIST'),
	('DEVCE_LGPT_GOD_KING_SCIENTIST', 'Amount', 100);
INSERT INTO BuildingModifiers (BuildingType, ModifierId) VALUES ('BUILDING_MONUMENT', 'DEVCE_LGPT_MONUMENT_ARTIST');
INSERT INTO PolicyModifiers (PolicyType, ModifierId) VALUES ('POLICY_GOD_KING', 'DEVCE_LGPT_GOD_KING_SCIENTIST');
