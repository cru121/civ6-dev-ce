// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// New modifier collections for trade routes (DynamicModifiers.CollectionType):
//
//   COLLECTION_PLAYER_TRADE_ROUTES      owner a player (or a city: its owner): the player's active trade routes
//   COLLECTION_CITY_TRADE_ROUTES        owner a city: the active routes that start in that city
//   COLLECTION_TRADE_ROUTE_TARGET_CITY  owner a trade route: its destination city
//   COLLECTION_TRADE_ROUTE_ORIGIN_CITY  owner a trade route: its origin city
//
// A trade route is already a modifier object in the game (GameEffects::Objects::TradeRoute; COLLECTION_ALLIANCE_TRADEROUTES
// hands them out). Use: EFFECT_ATTACH_MODIFIER on COLLECTION_PLAYER_TRADE_ROUTES attaches a modifier to every route; that
// modifier is owned by the route, and on COLLECTION_TRADE_ROUTE_TARGET_CITY it acts on the route's destination city. Two
// routes into one city are two modifiers with different owners, so their effects stack.
//
// How: a collection type is a factory in Registry<IModifierCollectionFactory> (read by ModifierLibrary::Initialize when a
// game starts). Each of ours is a copy of the CollectionFactory<AllianceTradeRoutes> object with its own name, hash and
// Create; Create runs the alliance one (SimpleCollection layout, per-owner cache in the factory) and gives the collection our
// vtable: a copy of the AllianceTradeRoutes one with GetItems (and OnInitialize) replaced. SimpleCollection::Items calls
// GetItems every time; the route collections are invalidated (SimpleCollection::Invalidate: the change signal) after
// Trade::Manager::StartRoute, CleanupRemovedRoute (every way a route ends) and DoTurn. ~AllianceTradeRoutes (the
// collection's destructor, called by its shared_ptr) drops ours from the live list. Collections are not saved; a modifier
// saves its owner and subjects.
namespace TradeRouteCollections {
	constexpr uintptr_t REGISTRY_GET_TYPES_OFFSET = 0x95b080;     // std::vector<IModifierCollectionFactory*>& Registry<IModifierCollectionFactory>::GetTypes()
	constexpr uintptr_t REGISTRY_GROW_OFFSET = 0x308190;          // vector<T*> grow by n (as Register<CollectionFactory<...>> calls it)
	constexpr uintptr_t TEMPLATE_FACTORY_VTABLE = 0xa870e0;       // CollectionFactory<AllianceTradeRoutes> vtable (5 slots: dtor, hash, name, -, Create)
	constexpr uintptr_t TEMPLATE_CREATE_OFFSET = 0x868ab0;        // shared_ptr<IModifierCollection>* Create(factory, out, args) (args +8 = owner)
	constexpr uintptr_t TEMPLATE_COLLECTION_VTABLE = 0xa86858;    // AllianceTradeRoutes vtable (15 slots; 11 GetItems, 14 OnInitialize)
	constexpr uintptr_t ALLIANCE_DTOR_OFFSET = 0x92f9f0;          // AllianceTradeRoutes::~AllianceTradeRoutes(this)
	constexpr uintptr_t INVALIDATE_OFFSET = 0x95c0c0;             // SimpleCollection::Invalidate(this): fires the change signal (int3 if the object is dying)
	constexpr uintptr_t UNSUBSCRIBE_OFFSET = 0x6029f0;            // bool Message::Handle::Unsubscribe(handle)
	constexpr uintptr_t GAME_NEW_OFFSET = 0x990960;               // operator new(size) of the game (as Register uses for factories)
	constexpr uintptr_t VECTOR_RESERVE_OFFSET = 0x986250;         // vector<shared_ptr<IModifierObject>>::_Reserve(vec, n)
	constexpr uintptr_t MAKE_ROUTE_OBJECT_OFFSET = 0x8f8ae0;      // DefaultMakeObject<Objects::TradeRoute, Route const*>(out, Route const* const*)
	constexpr uintptr_t MAKE_CITY_OBJECT_OFFSET = 0x95e180;       // GameEffects::MakeObject(out, City::Instance*)
	constexpr uintptr_t EDIT_CITY_OFFSET = 0x42e40;               // City::Instance* EditCity(const CityID*)
	constexpr uintptr_t TRADE_MANAGER_EDIT_OFFSET = 0x38ef80;     // Trade::Manager* Trade::Manager::Edit()
	constexpr uintptr_t ITERATE_ROUTES_OFFSET = 0x386360;         // Trade::Graph::IterateRoutes(graph, const std::function<void(const Route&)>&): active routes
	constexpr uintptr_t START_ROUTE_OFFSET = 0x390cb0;            // void Trade::Manager::StartRoute(mgr, Unit*, CityID, CityID, ResourceTypes)
	constexpr uintptr_t CLEANUP_ROUTE_OFFSET = 0x38cb90;          // void Trade::Manager::CleanupRemovedRoute(mgr, CityRouteInfo*, bool, RouteEndedReason)
	constexpr uintptr_t TRADE_DO_TURN_OFFSET = 0x38e780;          // void Trade::Manager::DoTurn(mgr)
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;
	constexpr uintptr_t CURRENT_GAME_GLOBAL = 0xb8aa68;           // Context::Globals::ms_pkCurrentGame

	constexpr uintptr_t TYPEID_TRADE_ROUTE = 0xa9a798;            // 16-byte type ids (IModifierObject vtable slot 1 = GetTypeId(this, out))
	constexpr uintptr_t TYPEID_CITY = 0xa9a6e8;
	constexpr uintptr_t TYPEID_PLAYER = 0xa9a758;
	constexpr uintptr_t CITY_INTERFACE_IID = 0xa9a5b8;            // interface id answered by City, District, Governor objects (slot 0: the City::Instance)
	constexpr uintptr_t CITY_PLAYER = 0xd8;                       // City::Instance: short player, +0xa8 int id
	constexpr uintptr_t CITY_ID = 0xa8;

	constexpr uintptr_t MANAGER_GRAPH = 0xc0;                     // Trade::Manager -> Trade::Graph
	constexpr uintptr_t ROUTE_ORIGIN = 0x10;                      // Trade::Route: CityID origin { short player, short, int id }, +0x18 destination
	constexpr uintptr_t ROUTE_DESTINATION = 0x18;
	constexpr uintptr_t COLLECTION_SELF_CTRL = 0x10;              // enable_shared_from_this control block (use count +8)
	constexpr uintptr_t COLLECTION_OWNER = 0x18;                  // shared_ptr<IModifierObject> owner
	constexpr uintptr_t OBJ_ROUTE_ORIGIN = 0x118;                 // Objects::TradeRoute: CityID origin, +0x120 destination
	constexpr uintptr_t OBJ_ROUTE_DESTINATION = 0x120;
	constexpr uintptr_t OBJ_CITY_ID = 0x138;                      // Objects::City: CityID
	constexpr uintptr_t OBJ_PLAYER_ID = 0x118;                    // Objects::Player: int player

	void Create();
}
