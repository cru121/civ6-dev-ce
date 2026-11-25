-- Dev CE movement rules (read by the Dev CE GameCore when the database loads).
--
-- A row lets a unit whose unit property Property is above 0 enter matching tiles for Property percent less movement
-- (50 = half cost). A unit without the property counts 0.
--
--   Property     Unit property: the percent reduction. Set it with MODIFIER_UNIT_ADJUST_PROPERTY (Key = Property, Amount),
--                e.g. in a unit ability (UnitAbilityModifiers) or a promotion (UnitPromotionModifiers); several modifiers on
--                one property add up, so a promotion can raise it.
--   TerrainType  The tile's terrain, or NULL for any terrain. Hills and mountains are their own terrains
--                (TERRAIN_DESERT and TERRAIN_DESERT_HILLS need a row each).
--   FeatureType  The tile's feature, or NULL for any feature. A row with both needs both on the tile.
--
-- How it combines:
--   - It reduces the tile's cost after roads. A road caps the cost at Routes.MovementCost, so a 0.5 road into desert at
--     50 costs 0.25, and an ancient road (1.0) through desert hills and woods costs 0.5.
--   - Several properties that match the tile multiply (50 and 50 = a quarter). One property counts once per step.
--   - River crossing and embark / disembark costs are not reduced. Zone of control still ends the move.
--   - The total reduction is capped at 90%. Values above 100 count as 100, values below 0 as 0.
--   - A stack (escorted civilian, formation) moves at the smallest reduction among its units.
-- Moves, the UI path preview and the AI's pathfinding all use it.
--
-- Roads in enemy territory (no row needed), only in games with the capability CAPABILITY_DEVCE_NO_ENEMY_ROADS: a unit whose
-- destination tile is owned by a player its owner is at war with (barbarians and Free Cities included) gets no road or bridge
-- there, unless every unit of its stack has the unit property DEVCE_USE_ENEMY_ROADS of 1 or more. Turn it on in your mod:
--     INSERT OR IGNORE INTO Types (Type, Kind) VALUES ('CAPABILITY_DEVCE_NO_ENEMY_ROADS', 'KIND_CAPABILITY');
--     INSERT OR IGNORE INTO GameCapabilities (GameCapability) VALUES ('CAPABILITY_DEVCE_NO_ENEMY_ROADS');

CREATE TABLE IF NOT EXISTS DevCE_MovementCostReductions (
	Property TEXT NOT NULL,
	TerrainType TEXT,
	FeatureType TEXT,
	UNIQUE (Property, TerrainType, FeatureType),
	CHECK (TerrainType IS NOT NULL OR FeatureType IS NOT NULL),
	FOREIGN KEY (TerrainType) REFERENCES Terrains(TerrainType) ON DELETE CASCADE ON UPDATE CASCADE,
	FOREIGN KEY (FeatureType) REFERENCES Features(FeatureType) ON DELETE CASCADE ON UPDATE CASCADE
);
