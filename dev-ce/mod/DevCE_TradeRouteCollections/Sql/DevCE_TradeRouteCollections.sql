-- Dev CE trade route collections (the collections themselves are in the Dev CE GameCore; this registers their names).
--
--   COLLECTION_PLAYER_TRADE_ROUTES      owner a player (or a city: its owner): the player's active trade routes
--   COLLECTION_CITY_TRADE_ROUTES        owner a city: the active trade routes that start in that city
--   COLLECTION_TRADE_ROUTE_TARGET_CITY  owner a trade route: its destination city
--   COLLECTION_TRADE_ROUTE_ORIGIN_CITY  owner a trade route: its origin city
--
-- Typical use: EFFECT_ATTACH_MODIFIER on COLLECTION_PLAYER_TRADE_ROUTES (ModifierId = the modifier below) puts a modifier on
-- every route of the player; that modifier, on COLLECTION_TRADE_ROUTE_TARGET_CITY, acts on the route's destination city
-- with any city effect (EFFECT_ADJUST_CITY_YIELD_CHANGE, ...). Each route owns its own copy, so two routes into one city
-- stack; the copy goes away when the route ends.

INSERT OR IGNORE INTO Types (Type, Kind) VALUES
	('COLLECTION_PLAYER_TRADE_ROUTES', 'KIND_COLLECTION'),
	('COLLECTION_CITY_TRADE_ROUTES', 'KIND_COLLECTION'),
	('COLLECTION_TRADE_ROUTE_TARGET_CITY', 'KIND_COLLECTION'),
	('COLLECTION_TRADE_ROUTE_ORIGIN_CITY', 'KIND_COLLECTION');
