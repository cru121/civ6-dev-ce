-- Dev CE local great people (read by the Dev CE GameCore when the database loads).
--
-- Turn it on in your mod (start a new game):
--     INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE');
-- and for the chance variant also:
--     INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_CHANCE_GREAT_PEOPLE');
-- To stop the base game's Great People screen patronage, leave out CAPABILITY_GREAT_PEOPLE_RECRUIT_WITH_GOLD and
-- CAPABILITY_GREAT_PEOPLE_RECRUIT_WITH_FAITH (delete them from GameCapabilityDependencies and GameCapabilities).
--
-- Points are earned per city:
--   - the city's districts, citizens working districts and buildings (district and city % bonuses included), and the
--     city's happiness bonus;
--   - the player's % bonuses for a class (e.g. MODIFIER_PLAYER_ADJUST_GREAT_PERSON_POINTS_PERCENT) apply to every city;
--   - player-wide flat bonuses (MODIFIER_PLAYER_ADJUST_GREAT_PERSON_POINTS) go to the capital; to add points to one
--     city use the district modifiers (MODIFIER_SINGLE_CITY_DISTRICTS_ADJUST_GREAT_PERSON_POINTS);
--   - district projects (e.g. Campus Research Grants) go to the project's city; other one-off points (combat, Lua
--     ChangePointsTotal) go to the capital.
-- The player's own point totals stay at 0.
--
-- Threshold of a class in a city = the cost of the class's current candidate (the base game's recruit cost) + the
-- Threshold of the row for the number of great people the city has earned (scaled by game speed like other costs).
-- Rows are at Standard speed. Between rows the lower row counts; past the last row the last step (last row minus the
-- one before) repeats. With no rows only the candidate's cost counts.
--   Per-class (default): each class has its own points and earned count; reaching a class's threshold spawns its
--     candidate in the city and resets only that class.
--   Chance: one earned count per city. When the city's total points reach the lowest threshold of the classes it has
--     points in, those classes roll (chance = their points / points of all classes still in the running); a loser
--     drops out until the next great person and the next threshold up rolls; the last class left is certain. A great
--     person resets all the city's points.
-- A class with no candidate the player can earn (none left, or e.g. prophets once the religions are gone) waits.
--
-- Buying (city purchase list, gold or faith, never production). Leave out the base game's Great People screen patronage
-- (above). A purchase counts as earning (same resets and counters).
--   Per-class: each class's great person unit (GreatPersonClasses.UnitType) can be bought in a city while its class has a
--     candidate; price from the points the city still needs for that class's threshold.
--   Chance: UNIT_DEVCE_GREAT_PERSON (below) can be bought; the class is rolled from the city's points (classes still in
--     the running; evenly when it has none); price from the points it still needs for the expected threshold.
--   Price = base + per missing whole point, then the player's patronage discount %. GlobalParameters below (the base
--   game's patronage numbers). The AI buys the cheapest one it can afford instead of its usual patronage.
-- The production panel lists them through the Dev CE Purchase Panel mod (DevCE_PurchasePanel).
--
-- City properties (Lua City:GetProperty), whole numbers; points are fixed point (divide by 256):
--   DEVCE_LGP_POINTS_<GreatPersonClassType>, DEVCE_LGP_EARNED_<GreatPersonClassType> (per-class),
--   DEVCE_LGP_EARNED (chance), DEVCE_LGP_FAILED (chance: bit per class index that lost its roll this round).

INSERT OR IGNORE INTO Types (Type, Kind) VALUES
	('CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE', 'KIND_CAPABILITY'),
	('CAPABILITY_DEVCE_CHANCE_GREAT_PEOPLE', 'KIND_CAPABILITY');

CREATE TABLE IF NOT EXISTS DevCE_GreatPeopleThresholds (
	Earned INTEGER NOT NULL PRIMARY KEY CHECK (Earned >= 0),
	Threshold INTEGER NOT NULL CHECK (Threshold >= 0)
);

-- default: +100 per great person up to 1000, then +200 (replace with DELETE + INSERT in your mod)
INSERT OR IGNORE INTO DevCE_GreatPeopleThresholds (Earned, Threshold) VALUES
	(0, 0), (1, 100), (2, 200), (3, 300), (4, 400), (5, 500), (6, 600), (7, 700), (8, 800), (9, 900), (10, 1000),
	(11, 1200), (12, 1400), (13, 1600);

-- purchase prices (whole gold / faith): base + per point the city still needs
INSERT OR IGNORE INTO GlobalParameters (Name, Value) VALUES
	('DEVCE_GREAT_PERSON_PURCHASE_GOLD_BASE', 200),
	('DEVCE_GREAT_PERSON_PURCHASE_GOLD_PER_POINT', 15),
	('DEVCE_GREAT_PERSON_PURCHASE_FAITH_BASE', 150),
	('DEVCE_GREAT_PERSON_PURCHASE_FAITH_PER_POINT', 10);

-- chance mode's purchase: "a great person" (never trained or created; the purchase spawns the rolled class's candidate)
INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('UNIT_DEVCE_GREAT_PERSON', 'KIND_UNIT');
INSERT OR IGNORE INTO Units (UnitType, Name, Description, BaseSightRange, BaseMoves, Domain, FormationClass, Cost, CanTrain, CanCapture)
	VALUES ('UNIT_DEVCE_GREAT_PERSON', 'Great Person', 'A great person of a class rolled from this city''s great person points.', 2, 4, 'DOMAIN_LAND', 'FORMATION_CLASS_CIVILIAN', 1, 0, 0);
