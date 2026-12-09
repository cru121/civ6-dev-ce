-- Dev CE founder uniques: test data. France's cities get DEVCE_BUILD_FOUNDER_UNIQUES = 1 through its civilization ability
-- (only cities founded by someone else are affected): a city France captures can build its founder's uniques. The property
-- follows the city's current owner's modifiers, so it is the conqueror's ability, not the founder's.

INSERT INTO Types (Type, Kind) VALUES ('MODIFIER_DEVCE_FOUNDER_TEST_PLAYER_CITIES_ADJUST_PROPERTY', 'KIND_MODIFIER');
INSERT INTO DynamicModifiers (ModifierType, CollectionType, EffectType) VALUES
	('MODIFIER_DEVCE_FOUNDER_TEST_PLAYER_CITIES_ADJUST_PROPERTY', 'COLLECTION_PLAYER_CITIES', 'EFFECT_ADJUST_CITY_PROPERTY');

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES
	('DEVCE_TEST_BUILD_FOUNDER_UNIQUES', 'MODIFIER_DEVCE_FOUNDER_TEST_PLAYER_CITIES_ADJUST_PROPERTY');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_TEST_BUILD_FOUNDER_UNIQUES', 'Key', 'DEVCE_BUILD_FOUNDER_UNIQUES'),
	('DEVCE_TEST_BUILD_FOUNDER_UNIQUES', 'Amount', 1);

INSERT INTO TraitModifiers (TraitType, ModifierId) VALUES
	('TRAIT_CIVILIZATION_WONDER_TOURISM', 'DEVCE_TEST_BUILD_FOUNDER_UNIQUES');
