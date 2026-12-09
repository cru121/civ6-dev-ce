-- Dev CE trade route yields: test data.
--
-- Count: every wonder (and, so it can be tested early, the Monument) adds 1 to its city's DEVCE_TRT_WONDERS.
-- Rates: every major civ's cities get the rate properties below (TRAIT_LEADER_MAJOR_CIV); the food one only while
-- God King is slotted (to see a bonus come and go).
--
--   +1 food          per wonder in the ORIGIN city, while God King is slotted     (paid to the origin)
--   +2 gold          per wonder in the DESTINATION city                           (paid to the origin)
--   +1 faith         to the DESTINATION city per wonder in the origin city        (domestic routes only)

INSERT INTO DevCE_TradeRouteYields (Property, YieldType, CountProperty, CountIn, PaysTo, RouteType) VALUES
	('DEVCE_TRT_FOOD_PER_ORIGIN_WONDER',     'YIELD_FOOD',    'DEVCE_TRT_WONDERS', 'ORIGIN',      'ORIGIN',      'ANY'),
	('DEVCE_TRT_GOLD_PER_DEST_WONDER',       'YIELD_GOLD',    'DEVCE_TRT_WONDERS', 'DESTINATION', 'ORIGIN',      'ANY'),
	('DEVCE_TRT_DEST_FAITH_PER_ORIGIN_WONDER', 'YIELD_FAITH', 'DEVCE_TRT_WONDERS', 'ORIGIN',      'DESTINATION', 'DOMESTIC');

-- the count: one modifier, on every wonder and the Monument
INSERT INTO Modifiers (ModifierId, ModifierType) VALUES ('DEVCE_TRT_WONDER_COUNT', 'MODIFIER_SINGLE_CITY_ADJUST_PROPERTY');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_TRT_WONDER_COUNT', 'Key', 'DEVCE_TRT_WONDERS'),
	('DEVCE_TRT_WONDER_COUNT', 'Amount', 1);
INSERT INTO BuildingModifiers (BuildingType, ModifierId)
	SELECT BuildingType, 'DEVCE_TRT_WONDER_COUNT' FROM Buildings WHERE IsWonder = 1;
INSERT INTO BuildingModifiers (BuildingType, ModifierId) VALUES ('BUILDING_MONUMENT', 'DEVCE_TRT_WONDER_COUNT');

-- the rates: on all cities of a player
INSERT INTO Types (Type, Kind) VALUES ('MODIFIER_DEVCE_TRT_TEST_PLAYER_CITIES_ADJUST_PROPERTY', 'KIND_MODIFIER');
INSERT INTO DynamicModifiers (ModifierType, CollectionType, EffectType) VALUES
	('MODIFIER_DEVCE_TRT_TEST_PLAYER_CITIES_ADJUST_PROPERTY', 'COLLECTION_PLAYER_CITIES', 'EFFECT_ADJUST_CITY_PROPERTY');

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES
	('DEVCE_TRT_RATE_FOOD_PER_ORIGIN_WONDER',     'MODIFIER_DEVCE_TRT_TEST_PLAYER_CITIES_ADJUST_PROPERTY'),
	('DEVCE_TRT_RATE_GOLD_PER_DEST_WONDER',       'MODIFIER_DEVCE_TRT_TEST_PLAYER_CITIES_ADJUST_PROPERTY'),
	('DEVCE_TRT_RATE_DEST_FAITH_PER_ORIGIN_WONDER', 'MODIFIER_DEVCE_TRT_TEST_PLAYER_CITIES_ADJUST_PROPERTY');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_TRT_RATE_FOOD_PER_ORIGIN_WONDER',       'Key', 'DEVCE_TRT_FOOD_PER_ORIGIN_WONDER'),
	('DEVCE_TRT_RATE_FOOD_PER_ORIGIN_WONDER',       'Amount', 1),
	('DEVCE_TRT_RATE_GOLD_PER_DEST_WONDER',         'Key', 'DEVCE_TRT_GOLD_PER_DEST_WONDER'),
	('DEVCE_TRT_RATE_GOLD_PER_DEST_WONDER',         'Amount', 2),
	('DEVCE_TRT_RATE_DEST_FAITH_PER_ORIGIN_WONDER', 'Key', 'DEVCE_TRT_DEST_FAITH_PER_ORIGIN_WONDER'),
	('DEVCE_TRT_RATE_DEST_FAITH_PER_ORIGIN_WONDER', 'Amount', 1);

INSERT INTO PolicyModifiers (PolicyType, ModifierId) VALUES ('POLICY_GOD_KING', 'DEVCE_TRT_RATE_FOOD_PER_ORIGIN_WONDER');
INSERT INTO TraitModifiers (TraitType, ModifierId) VALUES
	('TRAIT_LEADER_MAJOR_CIV', 'DEVCE_TRT_RATE_GOLD_PER_DEST_WONDER'),
	('TRAIT_LEADER_MAJOR_CIV', 'DEVCE_TRT_RATE_DEST_FAITH_PER_ORIGIN_WONDER');
