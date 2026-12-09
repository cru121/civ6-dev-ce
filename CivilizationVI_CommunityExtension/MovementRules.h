// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// Movement rules.
//
// 1. Terrain / feature movement cost reductions. A row in DevCE_MovementCostReductions (Property, TerrainType, FeatureType)
//    lets a unit whose property Property is above 0 enter tiles of that terrain and/or feature for Property percent less
//    (50 = half cost). A row with both TerrainType and FeatureType needs both on the tile. The unit property is set with
//    ordinary modifiers (MODIFIER_UNIT_ADJUST_PROPERTY, e.g. in a unit ability or promotion); a unit without it counts 0.
//    Several matching properties multiply (50 and 50 = a quarter of the cost); one property counts once per step. The
//    reduction applies to the tile's cost after roads (a road caps the cost at Routes.MovementCost: a 0.5 road into desert at
//    50 = 0.25), never to the river crossing or embark / disembark costs. Total reduction is capped at 90%. A stack (escort,
//    formation) moves at the smallest reduction of its units.
//
// 2. No roads in enemy territory, only in games with the capability CAPABILITY_DEVCE_NO_ENEMY_ROADS (Features::NoEnemyRoads; a Types row of
//    KIND_CAPABILITY and a GameCapabilities row). A unit whose destination tile is owned by a player its owner is at war with
//    (barbarians and Free Cities included) gets no road movement there (and no bridge), unless every unit of its stack has
//    the unit property DEVCE_USE_ENEMY_ROADS >= 1. Without the capability roads work as in the base game.
//
// Hook: Rules::Movement::Instance::AlongRoute, the road rule of the movement cost chain (city, terrain, feature, improvement,
// road, river, embark). Its only callers are Formation::Movement::MovementCost / MovementCostNoZOC (moves) and
// CalculateMovementPoints (the pathfinder: UI path preview, AI moves and AI planning), so all of them agree.
// The table is read in BuildCollection<Feature_UnitMovement> (the game's database connection, after the game's read).
namespace MovementRules {
	constexpr uintptr_t ALONG_ROUTE_OFFSET = 0x376f00;           // void Rules::Movement::Instance::AlongRoute(rules, Formation::MovementCost::Values&)
	constexpr uintptr_t BUILD_FEATURE_MOVES_OFFSET = 0x75b780;   // DefinitionCollectionBuilder::BuildCollection<Feature_UnitMovement>(builder, collection); builder +0 = IDatabaseConnection1*
	constexpr uintptr_t PLAYER_IS_AT_WAR_OFFSET = 0x2f9790;      // bool Player::Instance::IsAtWarWith(player, PlayerTypes)
	constexpr uintptr_t EDIT_PLAYER_OFFSET = 0x44f00;            // Player::Instance* Context::Globals::EditPlayer(PlayerTypes)
	constexpr uintptr_t UNITS_FIND_OFFSET = 0x2c3cd0;            // Unit* Player::Units::Find(units, id)
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;

	// Formation::MovementCost::Values
	constexpr uintptr_t VALUES_FORMATION = 0x00;     // Formation::Instance* (may be null)
	constexpr uintptr_t VALUES_FROM = 0x08;          // Map::Plot::Instance*
	constexpr uintptr_t VALUES_TO = 0x10;            // Map::Plot::Instance*
	constexpr uintptr_t VALUES_SOFT_MAX = 0x30;      // FixedPointT<8>: cap (city, road); 0x7fffff00 = none
	constexpr uintptr_t VALUES_REGULAR = 0x34;       // FixedPointT<8>: summed cost (terrain, feature, improvement, river, embark)
	constexpr int NO_SOFT_MAX = 0x7fffff00;

	constexpr uintptr_t PLOT_TERRAIN = 0x2c;         // short TerrainTypes
	constexpr uintptr_t PLOT_FEATURE = 0x3c;         // short FeatureTypes, -1 = none
	constexpr uintptr_t PLOT_ROUTE = 0x47;           // char RouteTypes, -1 = none
	constexpr uintptr_t PLOT_CITY_ATTRIBUTES = 0x30; // vtable slot: Map::Plot::CityAttributes*
	constexpr uintptr_t ATTRIBUTES_OWNER = 0x1c;     // signed char PlayerTypes, -1 = none

	constexpr uintptr_t PLAYER_UNITS = 0x6c8;        // Player::Instance: Player::Units*
	constexpr uintptr_t UNIT_PROPERTIES = 0x1f0;     // Unit::Instance: properties Data::VariantMap (in the FAutoVariable at +0x1e0)
	constexpr uintptr_t FORMATION_OWNER = 0xd8;      // Formation::Instance: PlayerTypes, unit ids, unit count
	constexpr uintptr_t FORMATION_UNIT_IDS = 0x258;
	constexpr uintptr_t FORMATION_UNIT_COUNT = 0x268;

	constexpr int MAX_REDUCTION = 90;                // percent
	constexpr const char* ENEMY_ROADS_PROPERTY = "DEVCE_USE_ENEMY_ROADS";
	constexpr const char* ENEMY_ROADS_CAPABILITY = "CAPABILITY_DEVCE_NO_ENEMY_ROADS";

	void Create();
}
