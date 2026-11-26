-- Switches the Dev CE feature on for this game (game capability, read when the game starts; INSERT OR IGNORE so several mods can add it).
INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_DEVCE_HIDDEN_NATIONALITY', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_HIDDEN_NATIONALITY');

-- Test: hidden nationality (needs the Dev CE GameCore with HiddenNationality).
--   Warriors and Slingers (every player's) get DEVCE_HIDDEN_NATIONALITY = 1. Every other player treats them like barbarian
--   units: both sides attack without a war, they enter closed borders and cannot share a plot with other players' units.
--   They cannot capture cities (a melee attack leaves the city at 0 HP) and do not count as a garrison in their own city.

INSERT INTO Types (Type, Kind) VALUES
('ABILITY_DEVCE_TEST_HIDDEN_NATIONALITY', 'KIND_ABILITY');

INSERT INTO Tags (Tag, Vocabulary) VALUES
('CLASS_DEVCE_TEST_HIDDEN_NATIONALITY', 'ABILITY_CLASS');

INSERT INTO TypeTags (Type, Tag) VALUES
('ABILITY_DEVCE_TEST_HIDDEN_NATIONALITY', 'CLASS_DEVCE_TEST_HIDDEN_NATIONALITY'),
('UNIT_WARRIOR', 'CLASS_DEVCE_TEST_HIDDEN_NATIONALITY'),
('UNIT_SLINGER', 'CLASS_DEVCE_TEST_HIDDEN_NATIONALITY');

INSERT INTO UnitAbilities (UnitAbilityType, Name, Description) VALUES
('ABILITY_DEVCE_TEST_HIDDEN_NATIONALITY', 'LOC_ABILITY_DEVCE_TEST_HIDDEN_NATIONALITY_NAME', 'LOC_ABILITY_DEVCE_TEST_HIDDEN_NATIONALITY_DESCRIPTION');

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES
('DEVCE_TEST_HIDDEN_NATIONALITY', 'MODIFIER_UNIT_ADJUST_PROPERTY');

INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
('DEVCE_TEST_HIDDEN_NATIONALITY', 'Key', 'DEVCE_HIDDEN_NATIONALITY'),
('DEVCE_TEST_HIDDEN_NATIONALITY', 'Amount', '1');

INSERT INTO UnitAbilityModifiers (UnitAbilityType, ModifierId) VALUES
('ABILITY_DEVCE_TEST_HIDDEN_NATIONALITY', 'DEVCE_TEST_HIDDEN_NATIONALITY');
