-- Dev CE trade route yields (read by the Dev CE GameCore when the database loads).
--
-- A row gives every trade route out of a city whose property Property is not 0:
--     Property value (on the origin city)  x  CountProperty value (on the CountIn city)
-- of YieldType, paid to the PaysTo city. Whole numbers; several rows add up, and so do several modifiers on one property.
-- (Flat bonuses need no row: the base game has them, e.g. MODIFIER_SINGLE_CITY_ADJUST_TRADE_ROUTE_YIELD_FOR_DOMESTIC,
-- _FOR_INTERNATIONAL, _TO_OTHERS, or EFFECT_ADJUST_TRADE_ROUTE_YIELD_CHANGE.)
--
--   Property       Property on the ORIGIN city (the city that sent the trader): the amount per counted unit.
--                  Set it with MODIFIER_SINGLE_CITY_ADJUST_PROPERTY (Key = Property, Amount), or EFFECT_ADJUST_CITY_PROPERTY
--                  on COLLECTION_PLAYER_CITIES for all of a player's cities; requirements and removal work as usual.
--   CountProperty  Property to multiply by, read on the CountIn city.
--                  Fill it the same way, e.g. a BuildingModifiers entry on every wonder that adds 1 to a city's
--                  wonder count, or from Lua (City:SetProperty).
--   CountIn        ORIGIN or DESTINATION: the city CountProperty is read on.
--   PaysTo         ORIGIN or DESTINATION: the city that gets the yield.
--   RouteType      ANY, DOMESTIC (same owner) or INTERNATIONAL (another civ or a city-state).
--
-- The amount shows in the trade route chooser and in the cities' trade route yields, the AI counts it when picking routes,
-- and the game's % trade route yield modifiers apply to it as they do to its own flat bonuses.

CREATE TABLE IF NOT EXISTS DevCE_TradeRouteYields (
	Property TEXT NOT NULL,
	YieldType TEXT NOT NULL,
	CountProperty TEXT NOT NULL,
	CountIn TEXT NOT NULL DEFAULT 'DESTINATION' CHECK (CountIn IN ('ORIGIN', 'DESTINATION')),
	PaysTo TEXT NOT NULL DEFAULT 'ORIGIN' CHECK (PaysTo IN ('ORIGIN', 'DESTINATION')),
	RouteType TEXT NOT NULL DEFAULT 'ANY' CHECK (RouteType IN ('ANY', 'DOMESTIC', 'INTERNATIONAL')),
	PRIMARY KEY (Property, YieldType, CountProperty, CountIn, PaysTo, RouteType),
	FOREIGN KEY (YieldType) REFERENCES Yields(YieldType) ON DELETE CASCADE ON UPDATE CASCADE
);
