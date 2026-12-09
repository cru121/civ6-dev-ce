-- Switches the Dev CE feature on for this game (game capability, read when the game starts; INSERT OR IGNORE so several mods can add it).
INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_DEVCE_BARBARIAN_PEACE', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_BARBARIAN_PEACE');

-- Dev CE barbarian peace: test data. A player is at peace with the barbarians while their property DEVCE_BARBARIAN_PEACE
-- is 1 or more; here while the Discipline policy is slotted.

INSERT INTO Modifiers (ModifierId, ModifierType) VALUES ('DEVCE_TEST_BARBARIAN_PEACE', 'MODIFIER_PLAYER_ADJUST_PROPERTY');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_TEST_BARBARIAN_PEACE', 'Key', 'DEVCE_BARBARIAN_PEACE'),
	('DEVCE_TEST_BARBARIAN_PEACE', 'Amount', 1);

INSERT INTO PolicyModifiers (PolicyType, ModifierId) VALUES ('POLICY_DISCIPLINE', 'DEVCE_TEST_BARBARIAN_PEACE');
