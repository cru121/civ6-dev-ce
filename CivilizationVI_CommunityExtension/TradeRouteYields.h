// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// Trade route yields from city properties. A row in DevCE_TradeRouteYields
//   (Property, YieldType, CountProperty, CountIn, PaysTo, RouteType)
// gives every trade route out of a city whose property Property is not 0:
//   Property value (origin city) x CountProperty value (on the CountIn city: ORIGIN or DESTINATION)
// of YieldType, paid to the PaysTo city (ORIGIN: the city that sent the trader, DESTINATION: the city it goes to).
// CountProperty is required (flat bonuses are already base-game effects: EFFECT_ADJUST_TRADE_ROUTE_YIELD_*, the
// MODIFIER_SINGLE_CITY_ADJUST_TRADE_ROUTE_YIELD_* ones). RouteType: ANY, DOMESTIC (same owner) or INTERNATIONAL
// (another major or a city-state). Whole numbers; several rows add up.
//
// Modders set the properties with ordinary modifiers (MODIFIER_SINGLE_CITY_ADJUST_PROPERTY, EFFECT_ADJUST_CITY_PROPERTY on
// COLLECTION_PLAYER_CITIES, a BuildingModifiers entry on each wonder that adds 1 to a count, ...) or Lua; requirements and
// removal work as for any modifier.
//
// Hooks: Trade::Manager::CalculateOriginYieldsFromModifiers / CalculateDestinationYieldsFromModifiers. Every route yield goes
// through them: active routes each turn (Route::GetOrigin/DestinationYieldAmount), the trade route chooser preview, the AI's
// route choice and the Lua TradeManager functions. Our amount is added after the game's own flat bonuses, so the % trade
// yield modifiers (origin / destination / international) apply to it as they do to those.
// The table is read in BuildCollection<District_TradeRouteYield> (the game's database connection, after the game's read).
namespace TradeRouteYields {
	constexpr uintptr_t ORIGIN_YIELDS_OFFSET = 0x38b130;        // void Trade::Manager::CalculateOriginYieldsFromModifiers(mgr, const CityID* origin, const CityID* dest, Vector<FixedPointT<8>>* out, ResourceTypes, bool, YieldTypes only (-1 = all))
	constexpr uintptr_t DESTINATION_YIELDS_OFFSET = 0x38a450;   // void Trade::Manager::CalculateDestinationYieldsFromModifiers(same arguments)
	constexpr uintptr_t BUILD_ROUTE_YIELDS_OFFSET = 0x759d40;   // DefinitionCollectionBuilder::BuildCollection<District_TradeRouteYield>(builder, collection); builder +0 = IDatabaseConnection1*
	constexpr uintptr_t EDIT_CITY_OFFSET = 0x42e40;             // City::Instance* City::CManager::EditCity(const CityID*), null if none
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;

	constexpr uintptr_t CITYID_PLAYER = 0x0;         // short; CityID = { short player, short, int id }
	constexpr uintptr_t VECTOR_DATA = 0x10;          // Types::Vector<FixedPointT<8>>: int* data, +0x20 uint size (one per yield)
	constexpr uintptr_t VECTOR_SIZE = 0x20;
	constexpr uintptr_t CITY_PROPERTIES = 0x1a0;     // Data::VariantMap (vtable +0x60 = get(key) -> Variant*)

	void Create();
}
