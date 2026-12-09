-- Switches the Dev CE feature on for this game (game capability, read when the game starts; INSERT OR IGNORE so several mods can add it).
INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_DEVCE_UNIT_STEALTH', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_UNIT_STEALTH');

-- Test: true stealth (needs the Dev CE GameCore with UnitStealth).
--   Scouts, Slingers and Builders (every player's) are truly stealthed: hidden visibility + DEVCE_TRUE_STEALTH = 1. Other players do not
--   see them even from adjacent tiles, except...
--   Warriors detect: DEVCE_STEALTH_DETECT = 1, so a Warrior sees stealthed units on adjacent tiles, for its own player only.
-- An attack shows the stealthed unit for the combat only. A unit moving onto an undetected stealthed unit pushes it to the
-- nearest valid plot (also a civilian: a Builder is pushed, not captured).

INSERT INTO Types (Type, Kind) VALUES
('ABILITY_DEVCE_TEST_TRUE_STEALTH', 'KIND_ABILITY'),
('ABILITY_DEVCE_TEST_DETECT', 'KIND_ABILITY');

INSERT INTO Tags (Tag, Vocabulary) VALUES
('CLASS_DEVCE_TEST_TRUE_STEALTH', 'ABILITY_CLASS'),
('CLASS_DEVCE_TEST_DETECT', 'ABILITY_CLASS');

INSERT INTO TypeTags (Type, Tag) VALUES
('ABILITY_DEVCE_TEST_TRUE_STEALTH', 'CLASS_DEVCE_TEST_TRUE_STEALTH'),
('UNIT_SCOUT', 'CLASS_DEVCE_TEST_TRUE_STEALTH'),
('UNIT_SLINGER', 'CLASS_DEVCE_TEST_TRUE_STEALTH'),
('UNIT_BUILDER', 'CLASS_DEVCE_TEST_TRUE_STEALTH'),
('ABILITY_DEVCE_TEST_DETECT', 'CLASS_DEVCE_TEST_DETECT'),
('UNIT_WARRIOR', 'CLASS_DEVCE_TEST_DETECT');

INSERT INTO UnitAbilities (UnitAbilityType, Name, Description) VALUES
('ABILITY_DEVCE_TEST_TRUE_STEALTH', 'LOC_ABILITY_STEALTH_NAME', 'LOC_ABILITY_STEALTH_DESCRIPTION'),
('ABILITY_DEVCE_TEST_DETECT', 'LOC_ABILITY_SEE_HIDDEN_NAME', 'LOC_ABILITY_SEE_HIDDEN_DESCRIPTION');

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES
('DEVCE_TEST_STEALTH_HIDDEN', 'MODIFIER_PLAYER_UNIT_ADJUST_HIDDEN_VISIBILITY'),
('DEVCE_TEST_STEALTH_TRUE', 'MODIFIER_UNIT_ADJUST_PROPERTY'),
('DEVCE_TEST_STEALTH_DETECT', 'MODIFIER_UNIT_ADJUST_PROPERTY');

INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
('DEVCE_TEST_STEALTH_HIDDEN', 'Hidden', 'true'),
('DEVCE_TEST_STEALTH_TRUE', 'Key', 'DEVCE_TRUE_STEALTH'),
('DEVCE_TEST_STEALTH_TRUE', 'Amount', '1'),
('DEVCE_TEST_STEALTH_DETECT', 'Key', 'DEVCE_STEALTH_DETECT'),
('DEVCE_TEST_STEALTH_DETECT', 'Amount', '1');

INSERT INTO UnitAbilityModifiers (UnitAbilityType, ModifierId) VALUES
('ABILITY_DEVCE_TEST_TRUE_STEALTH', 'DEVCE_TEST_STEALTH_HIDDEN'),
('ABILITY_DEVCE_TEST_TRUE_STEALTH', 'DEVCE_TEST_STEALTH_TRUE'),
('ABILITY_DEVCE_TEST_DETECT', 'DEVCE_TEST_STEALTH_DETECT');
