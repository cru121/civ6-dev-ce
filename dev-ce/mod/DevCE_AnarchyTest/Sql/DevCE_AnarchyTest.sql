-- Dev CE anarchy controls: test data.

-- Policy switches cause anarchy (removing or replacing a slotted policy; filling an empty slot is free), 2 turns, humans only.
INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_ANARCHY_POLICIES', 'KIND_CAPABILITY');
INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_ANARCHY_POLICIES');
INSERT OR REPLACE INTO GlobalParameters (Name, Value) VALUES ('DEVCE_POLICY_ANARCHY_TURNS', 2);
INSERT OR REPLACE INTO GlobalParameters (Name, Value) VALUES ('AI_POLICY_ANARCHY', 0);

-- God King slotted: no anarchy at all (player property DEVCE_NO_ANARCHY).
INSERT INTO Modifiers (ModifierId, ModifierType) VALUES ('DEVCE_TEST_NO_ANARCHY', 'MODIFIER_PLAYER_ADJUST_PROPERTY');
INSERT INTO ModifierArguments (ModifierId, Name, Value) VALUES
	('DEVCE_TEST_NO_ANARCHY', 'Key', 'DEVCE_NO_ANARCHY'),
	('DEVCE_TEST_NO_ANARCHY', 'Amount', 1);
INSERT INTO PolicyModifiers (PolicyType, ModifierId) VALUES ('POLICY_GOD_KING', 'DEVCE_TEST_NO_ANARCHY');
