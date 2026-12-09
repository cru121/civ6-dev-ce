// SPDX-License-Identifier: AGPL-3.0-only
#include "TradeRouteCollections.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace TradeRouteCollections {
	// ---- helpers (each Dev CE feature carries its own copies) ---------------------------------------------------------------
	struct Check { const char* name; uintptr_t rva; uint8_t bytes[26]; size_t n; };
	// True when every row matches; otherwise logs "<tag> <name> has unexpected bytes at <rva>: <unavailable>" and returns false.
	template <size_t C> static bool VerifyChecks(const Check (&checks)[C], const char* tag, const char* unavailable) {
		for (const Check& c : checks) {
			if (c.n != 0 && memcmp((void*)(Runtime::GameCoreAddress + c.rva), c.bytes, c.n) != 0) {
				DevBridge::Log("%s %s has unexpected bytes at 0x%llx: %s", tag, c.name, (unsigned long long)c.rva, unavailable);
				return false;
			}
		}
		return true;
	}
	template <typename T> static bool InstallHook(uintptr_t rva, void* detour, T* original) {
		LPVOID target = (LPVOID)(Runtime::GameCoreAddress + rva);
		if (MH_CreateHook(target, detour, (LPVOID*)original) != MH_OK) return false;
		return MH_EnableHook(target) == MH_OK;
	}
	static uint32_t MakeHash(const char* name) {   // Utilities::MakeHash
		typedef uint32_t(__fastcall* MakeHashFn)(const char*);
		return name != nullptr ? ((MakeHashFn)(Runtime::GameCoreAddress + MAKE_HASH_OFFSET))(name) : 0;
	}

	enum Kind { KIND_PLAYER_ROUTES, KIND_CITY_ROUTES, KIND_ROUTE_TARGET_CITY, KIND_ROUTE_ORIGIN_CITY, KIND_COUNT };
	static const char* const kNames[KIND_COUNT] = {
		"COLLECTION_PLAYER_TRADE_ROUTES", "COLLECTION_CITY_TRADE_ROUTES", "COLLECTION_TRADE_ROUTE_TARGET_CITY", "COLLECTION_TRADE_ROUTE_ORIGIN_CITY",
	};
	constexpr int FACTORY_SLOTS = 5;
	constexpr int COLLECTION_SLOTS = 15;
	constexpr int SLOT_FACTORY_NAME = 2, SLOT_FACTORY_CREATE = 4;
	constexpr int SLOT_GET_ITEMS = 11, SLOT_ON_INITIALIZE = 14;

	typedef void* (__fastcall* CreateFn)(void* factory, void* out, void* args);
	typedef void(__fastcall* DtorFn)(void* collection);
	typedef void(__fastcall* InvalidateFn)(void* collection);
	typedef bool(__fastcall* UnsubscribeFn)(void* handle);
	typedef void** (__fastcall* GetTypesFn)();
	typedef void(__fastcall* GrowFn)(void* vector, size_t n);
	typedef void* (__fastcall* GameNewFn)(size_t size);
	typedef void* (__fastcall* MakeRouteObjectFn)(void* out, const void* const* route);
	typedef void* (__fastcall* MakeCityObjectFn)(void* out, void* city);
	typedef void* (__fastcall* EditCityFn)(const void* cityId);
	typedef void* (__fastcall* TradeManagerEditFn)();
	typedef void(__fastcall* IterateRoutesFn)(void* graph, const void* function);
	typedef void(__fastcall* GetTypeIdFn)(void* object, void* out);
	typedef uint8_t* (__fastcall* QueryInterfaceFn)(void* object, const void* iid, bool logMissing);   // returns interface + 8
	typedef void* (__fastcall* GetCityFn)(void* cityInterface);
	typedef void(__fastcall* StartRouteFn)(void* manager, void* unit, uint64_t origin, uint64_t destination, int resource);
	typedef void(__fastcall* CleanupRouteFn)(void* manager, void* info, bool flag, int reason);
	typedef void(__fastcall* DoTurnFn)(void* manager);

	static CreateFn TemplateCreate;
	static InvalidateFn Invalidate;
	static UnsubscribeFn Unsubscribe;
	static GrowFn VectorReserve;
	static MakeRouteObjectFn MakeRouteObject;
	static MakeCityObjectFn MakeCityObject;
	static EditCityFn EditCity;
	static TradeManagerEditFn TradeManagerEdit;
	static IterateRoutesFn IterateRoutes;
	static DtorFn orig_AllianceDtor;
	static StartRouteFn orig_StartRoute;
	static CleanupRouteFn orig_CleanupRoute;
	static DoTurnFn orig_DoTurn;
	static bool gOk = false;

	static void* gFactoryVtbl[KIND_COUNT][FACTORY_SLOTS];
	static void* gCollectionVtbl[KIND_COUNT][COLLECTION_SLOTS];
	static uint8_t gTypeRoute[16], gTypeCity[16], gTypePlayer[16];
	alignas(16) static uint8_t gCityInterface[16];

	static std::mutex gLock;
	static std::unordered_map<void*, int> gLive;   // our live collections -> kind
	static volatile LONG gLogged = 0;

	static const Check kChecks[] = {
		{ "Register<AllianceTradeRoutes>: factory vtable", 0x8fc54c, { 0x48, 0x8d, 0x05, 0x8d, 0xab, 0x18, 0x00 }, 7 },
		{ "Register: GetTypes", 0x8fc578, { 0xe8, 0x03, 0xeb, 0x05, 0x00 }, 5 },
		{ "Register: grow(vector, 1)", 0x8fc58a, { 0xba, 0x01, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xc8, 0xe8, 0xf9, 0xbb, 0xa0, 0xff }, 13 },
		{ "Registry GetTypes", REGISTRY_GET_TYPES_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00 }, 13 },
		{ "vector grow", REGISTRY_GROW_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x4c, 0x8b, 0x51, 0x10, 0x4c, 0x8b, 0xc9, 0x4c, 0x8b, 0x41, 0x08 }, 15 },
		{ "CollectionFactory<AllianceTradeRoutes>::Create", TEMPLATE_CREATE_OFFSET, { 0x40, 0x56, 0x41, 0x54, 0x41, 0x57, 0x48, 0x83, 0xec, 0x50, 0x4c, 0x8b, 0xe1, 0x4d, 0x8b, 0xf8 }, 16 },
		{ "Create: AllianceTradeRoutes vtable", 0x868bac, { 0x48, 0x8d, 0x05, 0xa5, 0xdc, 0x21, 0x00 }, 7 },
		{ "Create: collection->Initialize(args)", 0x868c43, { 0x49, 0x8b, 0x06, 0x49, 0x8b, 0xd7, 0x49, 0x8b, 0xce, 0xff, 0x10 }, 11 },
		{ "SimpleCollection::Initialize: owner +0x18, OnInitialize slot 14", 0x889bd0, { 0x48, 0x83, 0xc2, 0x08, 0x48, 0x83, 0xc1, 0x18, 0xe8, 0x43, 0xf2, 0xe4, 0xff, 0x48, 0x8b, 0x07, 0x48, 0x8b, 0xd3, 0x48, 0x8b, 0xcf, 0xff, 0x50, 0x70 }, 25 },
		{ "SimpleCollection::Items: GetItems slot 11", 0x88abbc, { 0x48, 0x8b, 0x03, 0xff, 0x50, 0x58 }, 6 },
		{ "~AllianceTradeRoutes", ALLIANCE_DTOR_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57 }, 16 },
		{ "Message::Handle::Unsubscribe", UNSUBSCRIBE_OFFSET, { 0x48, 0x8b, 0xd1, 0x48, 0x8b, 0x49, 0x08, 0x48, 0x85, 0xc9, 0x74, 0x06, 0x48, 0x8b, 0x01, 0x48, 0xff, 0x20 }, 18 },
		{ "SimpleCollection::Invalidate: self +0x10", INVALIDATE_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x40, 0x48, 0x8b, 0x59, 0x10, 0x48, 0x85, 0xdb }, 13 },
		{ "game operator new", GAME_NEW_OFFSET, { 0x48, 0x83, 0xc1, 0x0f, 0xba, 0x10, 0x00, 0x00, 0x00, 0x48, 0x83, 0xe1, 0xf0 }, 13 },
		{ "vector<shared_ptr>::_Reserve", VECTOR_RESERVE_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x4c, 0x8b, 0x51, 0x10, 0x4c, 0x8b, 0xc9, 0x4c, 0x8b, 0x41, 0x08 }, 15 },
		{ "DefaultMakeObject<TradeRoute, Route const*>", MAKE_ROUTE_OBJECT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7c, 0x24, 0x18, 0x41 }, 16 },
		{ "MakeObject(City::Instance*)", MAKE_CITY_OBJECT_OFFSET, { 0x48, 0x89, 0x6c, 0x24, 0x18, 0x57, 0x48, 0x81, 0xec, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xea }, 16 },
		{ "Objects::TradeRoute: origin +0x118", 0x92efbc, { 0x89, 0x87, 0x1c, 0x01, 0x00, 0x00, 0x66, 0x89, 0x8f, 0x18, 0x01, 0x00, 0x00 }, 13 },
		{ "Objects::TradeRoute: destination +0x120", 0x92efe0, { 0x89, 0x87, 0x24, 0x01, 0x00, 0x00, 0x48, 0x8b, 0xc7, 0x66, 0x89, 0x8f, 0x20, 0x01, 0x00, 0x00 }, 16 },
		{ "Objects::City: CityID +0x138", 0x929d15, { 0x0f, 0xb7, 0x01, 0x48, 0x85, 0xff, 0x66, 0x89, 0x83, 0x38, 0x01, 0x00, 0x00, 0x8b, 0x41, 0x04, 0x89, 0x83, 0x3c, 0x01, 0x00, 0x00 }, 22 },
		{ "Objects::Player: player +0x118", 0x92d43e, { 0x8b, 0x87, 0xd8, 0x00, 0x00, 0x00, 0xeb, 0x03, 0x83, 0xc8, 0xff, 0x89, 0x83, 0x18, 0x01, 0x00, 0x00 }, 17 },
		{ "TradeRoute::GetTypeId", 0x9577e0, { 0x0f, 0x10, 0x05, 0xb1, 0x2f, 0x14, 0x00, 0x48, 0x8b, 0xc2, 0x0f, 0x11, 0x02, 0xc3 }, 14 },
		{ "City::GetTypeId", 0x957710, { 0x0f, 0x10, 0x05, 0xd1, 0x2f, 0x14, 0x00, 0x48, 0x8b, 0xc2, 0x0f, 0x11, 0x02, 0xc3 }, 14 },
		{ "Player::GetTypeId", 0x957790, { 0x0f, 0x10, 0x05, 0xc1, 0x2f, 0x14, 0x00, 0x48, 0x8b, 0xc2, 0x0f, 0x11, 0x02, 0xc3 }, 14 },
		{ "Trade::Graph::IterateRoutes", ITERATE_ROUTES_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57 }, 16 },
		{ "IterateRoutes: active edge, function +0x38, slot 2 (edge + 0xb8 = Route)", 0x3863b4, { 0x80, 0xba, 0x38, 0x01, 0x00, 0x00, 0x00, 0x74, 0x16, 0x49, 0x8b, 0x4e, 0x38, 0x48, 0x85, 0xc9, 0x74, 0x43, 0x48, 0x8b, 0x01, 0x48, 0x81, 0xc2, 0xb8, 0x00 }, 26 },
		{ "Trade::Manager::Edit", TRADE_MANAGER_EDIT_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x8b, 0x1d, 0x84, 0x60, 0x7d, 0x00 }, 12 },
		{ "Trade::Manager +0xc0 = graph", 0x14e6ed, { 0x48, 0x8d, 0x88, 0xc0, 0x00, 0x00, 0x00 }, 7 },
		{ "Trade::Manager::StartRoute", START_ROUTE_OFFSET, { 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48 }, 16 },
		{ "Trade::Manager::CleanupRemovedRoute", CLEANUP_ROUTE_OFFSET, { 0x4c, 0x8b, 0xdc, 0x45, 0x89, 0x4b, 0x20, 0x45, 0x88, 0x43, 0x18, 0x49, 0x89, 0x4b, 0x08, 0x55 }, 16 },
		{ "Trade::Manager::DoTurn", TRADE_DO_TURN_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0xe8, 0x07, 0xe8, 0xff, 0xff }, 9 },
		{ "City::CManager::EditCity", EDIT_CITY_OFFSET, { 0x40, 0x57, 0x48, 0x83, 0xec, 0x20, 0x0f, 0xb7, 0x01, 0x66, 0x83, 0xf8, 0xff }, 13 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		{ "Objects::City ctor: City::Instance player +0xd8, id +0xa8", 0x929cdc, { 0x0f, 0xb7, 0x87, 0xd8, 0x00, 0x00, 0x00, 0x66, 0x89, 0x44, 0x24, 0x30, 0xb8, 0x02, 0x00, 0x00, 0x00, 0x66, 0x89, 0x44, 0x24, 0x32, 0x8b, 0x87, 0xa8, 0x00 }, 26 },
		{ "City::QueryInterface: iid 0xa9a488", 0x97241d, { 0x0f, 0x10, 0x0d, 0x94, 0x81, 0x12, 0x00 }, 7 },
		{ "City::QueryInterface: city interface +0xf0, returned + 8", 0x972452, { 0x48, 0x81, 0xc1, 0xf0, 0x00, 0x00, 0x00, 0x33, 0xd2, 0x4d, 0x85, 0xc9, 0x48, 0x0f, 0x44, 0xca, 0x48, 0x85, 0xc9, 0x48, 0x8d, 0x41, 0x08 }, 23 },
		{ "District::QueryInterface: iid 0xa9a488 -> +0x100", 0x97276d, { 0x0f, 0x10, 0x0d, 0x44, 0x7e, 0x12, 0x00 }, 7 },
		{ "District::QueryInterface: city interface +0x100", 0x9727a2, { 0x48, 0x81, 0xc1, 0x00, 0x01, 0x00, 0x00 }, 7 },
	};
	// vtable slots we copy and rely on (rva of the function expected in each)
	struct SlotCheck { const char* name; uintptr_t table; int slot; uintptr_t function; };
	static const SlotCheck kSlots[] = {
		{ "AllianceTradeRoutes vtable[0] SimpleCollection::Initialize", TEMPLATE_COLLECTION_VTABLE, 0, 0x889bc0 },
		{ "AllianceTradeRoutes vtable[2] SimpleCollection::Items", TEMPLATE_COLLECTION_VTABLE, 2, 0x88ab90 },
		{ "AllianceTradeRoutes vtable[11] GetItems", TEMPLATE_COLLECTION_VTABLE, SLOT_GET_ITEMS, 0x862c70 },
		{ "AllianceTradeRoutes vtable[12] SimpleCollection::AddItem", TEMPLATE_COLLECTION_VTABLE, 12, 0x891890 },
		{ "AllianceTradeRoutes vtable[13] SimpleCollection::RemoveItem", TEMPLATE_COLLECTION_VTABLE, 13, 0x891d90 },
		{ "AllianceTradeRoutes vtable[14] OnInitialize", TEMPLATE_COLLECTION_VTABLE, SLOT_ON_INITIALIZE, 0x863340 },
		{ "CollectionFactory vtable[1] hash", TEMPLATE_FACTORY_VTABLE, 1, 0x84cde0 },
		{ "CollectionFactory vtable[2] name", TEMPLATE_FACTORY_VTABLE, SLOT_FACTORY_NAME, 0x867b10 },
		{ "CollectionFactory vtable[4] Create", TEMPLATE_FACTORY_VTABLE, SLOT_FACTORY_CREATE, TEMPLATE_CREATE_OFFSET },
		{ "Objects::TradeRoute vtable[1] GetTypeId", 0xab5920, 1, 0x9577e0 },
		{ "Objects::City vtable[1] GetTypeId", 0xab4ff8, 1, 0x957710 },
		{ "Objects::Player vtable[1] GetTypeId", 0xab5730, 1, 0x957790 },
		{ "Objects::City vtable[2] QueryInterface", 0xab4ff8, 2, 0x972410 },
		{ "Objects::District vtable[2] QueryInterface", 0xab51d8, 2, 0x972760 },
		{ "Objects::City city interface [0] GetCity", 0xab50c0, 0, 0x950a40 },
		{ "Objects::District city interface [0] EditCity", 0xab52b8, 0, 0x94dcc0 },
	};

	// ---- subjects ---------------------------------------------------------------------------------------------------------
	enum OwnerType { OWNER_OTHER, OWNER_PLAYER, OWNER_CITY, OWNER_ROUTE };

	static OwnerType TypeOf(void* object) {
		if (object == nullptr) return OWNER_OTHER;
		alignas(16) uint8_t id[16];
		((GetTypeIdFn)(*(void***)object)[1])(object, id);
		if (memcmp(id, gTypeRoute, 16) == 0) return OWNER_ROUTE;
		if (memcmp(id, gTypeCity, 16) == 0) return OWNER_CITY;
		if (memcmp(id, gTypePlayer, 16) == 0) return OWNER_PLAYER;
		return OWNER_OTHER;
	}

	// vector<shared_ptr<IModifierObject>, GameEffects allocator>: first, last, end; takes over the reference in sp
	static void Push(void* vector, void* const sp[2]) {
		uint8_t** v = (uint8_t**)vector;
		if (v[1] == v[2]) VectorReserve(vector, 1);
		memcpy(v[1], sp, 16);
		v[1] += 16;
	}

	// A stand-in for the std::function Trade::Graph::IterateRoutes calls: it only reads the callable at +0x38 and calls its
	// vtable slot 2 (_Do_call) with the Route.
	struct RouteSink { void* const* vtbl; void* vector; int player; int city; };
	static void __fastcall SinkCall(RouteSink* sink, const uint8_t* route) {
		if (route == nullptr) return;
		if (*(const int16_t*)(route + ROUTE_ORIGIN) != sink->player) return;
		if (sink->city != -1 && *(const int32_t*)(route + ROUTE_ORIGIN + 4) != sink->city) return;
		void* sp[2] = { nullptr, nullptr };
		const void* r = route;
		MakeRouteObject(sp, &r);
		if (sp[0] != nullptr) Push(sink->vector, sp);
	}
	static void __fastcall SinkUnused(void*) {}
	static void* const kSinkVtbl[6] = { (void*)&SinkUnused, (void*)&SinkUnused, (void*)&SinkCall, (void*)&SinkUnused, (void*)&SinkUnused, (void*)&SinkUnused };

	static void AddRoutes(void* vector, int player, int city) {
		if (player < 0 || *(void**)(Runtime::GameCoreAddress + CURRENT_GAME_GLOBAL) == nullptr) return;
		void* manager = TradeManagerEdit();
		if (manager == nullptr) return;
		RouteSink sink = { kSinkVtbl, vector, player, city };
		alignas(16) uint8_t function[0x40] = {};
		*(RouteSink**)(function + 0x38) = &sink;
		IterateRoutes((uint8_t*)manager + MANAGER_GRAPH, function);
	}

	static void AddCity(void* vector, const void* cityId) {
		void* city = EditCity(cityId);
		if (city == nullptr) return;
		void* sp[2] = { nullptr, nullptr };
		MakeCityObject(sp, city);
		if (sp[0] != nullptr) Push(vector, sp);
	}

	static void LogOnce(int kind, OwnerType owner) {
		if (InterlockedIncrement(&gLogged) > 20) return;
		static const char* const kOwner[] = { "other", "player", "city", "trade route" };
		DevBridge::Log("[TradeRouteCollections] %s used with a %s owner: %s", kNames[kind], kOwner[owner],
			owner == OWNER_OTHER ? "not supported, no subjects" : "ok");
	}

	// The city an owner belongs to, through the city interface (QueryInterface, vtable slot 2; the interface's slot 0 returns
	// the City::Instance): a City object itself, a District (building modifiers are owned by the building's district), a
	// Governor. Null for anything else.
	static void* OwnerCity(void* owner) {
		if (owner == nullptr) return nullptr;
		uint8_t* iface = ((QueryInterfaceFn)(*(void***)owner)[2])(owner, gCityInterface, false);
		if (iface == nullptr) return nullptr;
		uint8_t* sub = iface - 8;
		return ((GetCityFn)(*(void***)sub)[0])(sub);
	}

	static void FillItems(int kind, void* collection, void* vector) {
		__try {
			void* owner = *(void**)((uint8_t*)collection + COLLECTION_OWNER);
			const OwnerType type = TypeOf(owner);
			switch (kind) {
			case KIND_PLAYER_ROUTES:
				if (type == OWNER_PLAYER) AddRoutes(vector, *(int32_t*)((uint8_t*)owner + OBJ_PLAYER_ID), -1);
				else if (uint8_t* city = (uint8_t*)OwnerCity(owner)) AddRoutes(vector, *(int16_t*)(city + CITY_PLAYER), -1);
				else LogOnce(kind, type);
				break;
			case KIND_CITY_ROUTES:
				if (uint8_t* city = (uint8_t*)OwnerCity(owner)) AddRoutes(vector, *(int16_t*)(city + CITY_PLAYER), *(int32_t*)(city + CITY_ID));
				else LogOnce(kind, type);
				break;
			case KIND_ROUTE_TARGET_CITY:
			case KIND_ROUTE_ORIGIN_CITY:
				if (type == OWNER_ROUTE) AddCity(vector, (uint8_t*)owner + (kind == KIND_ROUTE_TARGET_CITY ? OBJ_ROUTE_DESTINATION : OBJ_ROUTE_ORIGIN));
				else LogOnce(kind, type);
				break;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER) {
			DevBridge::Log("[TradeRouteCollections] %s: building the subjects faulted", kNames[kind]);
		}
	}

	template <int K> static bool __fastcall GetItems(void* collection, void* vector) {
		FillItems(K, collection, vector);
		return true;
	}
	static bool __fastcall OnInitialize(void*, void*) { return true; }   // nothing to subscribe: the hooks below invalidate
	template <int K> static const char* __fastcall FactoryName(void*) { return kNames[K]; }

	// The alliance Create ran the alliance OnInitialize: it subscribed five route signals whose handlers ask the owner for the
	// alliance interface (a "does not support interface" log line for our owners). Drop them; the destructor unsubscribes
	// again (as it always does twice: Unsubscribe, then ~Handle).
	static const uintptr_t kAllianceHandles[] = { 0x58, 0x68, 0x78, 0x88, 0x98 };

	template <int K> static void* __fastcall FactoryCreate(void* factory, void* out, void* args) {
		TemplateCreate(factory, out, args);
		void* collection = out != nullptr ? *(void**)out : nullptr;
		if (collection != nullptr) {
			for (uintptr_t h : kAllianceHandles) Unsubscribe((uint8_t*)collection + h);
			*(void***)collection = gCollectionVtbl[K];
			std::lock_guard<std::mutex> lock(gLock);
			gLive[collection] = K;
		}
		return out;
	}

	static bool IsOurs(void* vtbl) {
		for (int k = 0; k < KIND_COUNT; k++) if (vtbl == (void*)gCollectionVtbl[k]) return true;
		return false;
	}

	static void __fastcall Hook_AllianceDtor(void* collection) {
		if (collection != nullptr && IsOurs(*(void**)collection)) {
			std::lock_guard<std::mutex> lock(gLock);
			gLive.erase(collection);
		}
		orig_AllianceDtor(collection);
	}

	// ---- invalidation -----------------------------------------------------------------------------------------------------
	static void SafeInvalidate(void* collection) {
		__try {
			const uint8_t* ctrl = *(const uint8_t* const*)((const uint8_t*)collection + COLLECTION_SELF_CTRL);
			if (ctrl != nullptr && *(const volatile LONG*)(ctrl + 8) > 0) Invalidate(collection);
		}
		__except (EXCEPTION_EXECUTE_HANDLER) {
			DevBridge::Log("[TradeRouteCollections] invalidating a collection faulted");
		}
	}

	static void InvalidateRouteCollections() {
		static thread_local bool busy = false;
		if (busy) return;
		busy = true;
		std::vector<void*> list;
		{
			std::lock_guard<std::mutex> lock(gLock);
			for (const auto& e : gLive) if (e.second == KIND_PLAYER_ROUTES || e.second == KIND_CITY_ROUTES) list.push_back(e.first);
		}
		for (void* c : list) {
			bool alive;
			{
				std::lock_guard<std::mutex> lock(gLock);
				alive = gLive.count(c) != 0;   // an earlier invalidation may have destroyed it
			}
			if (alive) SafeInvalidate(c);
		}
		busy = false;
	}

	static void __fastcall Hook_StartRoute(void* manager, void* unit, uint64_t origin, uint64_t destination, int resource) {
		orig_StartRoute(manager, unit, origin, destination, resource);
		InvalidateRouteCollections();
	}
	static void __fastcall Hook_CleanupRoute(void* manager, void* info, bool flag, int reason) {
		orig_CleanupRoute(manager, info, flag, reason);
		InvalidateRouteCollections();
	}
	static void __fastcall Hook_DoTurn(void* manager) {
		orig_DoTurn(manager);
		InvalidateRouteCollections();
	}

	// ---- setup ------------------------------------------------------------------------------------------------------------
	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	template <int K> static void BuildTables(uintptr_t b) {
		memcpy(gFactoryVtbl[K], (void*)(b + TEMPLATE_FACTORY_VTABLE), sizeof(gFactoryVtbl[K]));
		gFactoryVtbl[K][SLOT_FACTORY_NAME] = (void*)&FactoryName<K>;
		gFactoryVtbl[K][SLOT_FACTORY_CREATE] = (void*)&FactoryCreate<K>;
		memcpy(gCollectionVtbl[K], (void*)(b + TEMPLATE_COLLECTION_VTABLE), sizeof(gCollectionVtbl[K]));
		gCollectionVtbl[K][SLOT_GET_ITEMS] = (void*)&GetItems<K>;
		gCollectionVtbl[K][SLOT_ON_INITIALIZE] = (void*)&OnInitialize;
	}

	// Adds our factories to Registry<IModifierCollectionFactory> as Register<CollectionFactory<T>> does (object from the
	// game's operator new: vtable, hash, an empty per-owner cache).
	static int RegisterFactories(uintptr_t b) {
		void** types = ((GetTypesFn)(b + REGISTRY_GET_TYPES_OFFSET))();
		GrowFn grow = (GrowFn)(b + REGISTRY_GROW_OFFSET);
		GameNewFn gameNew = (GameNewFn)(b + GAME_NEW_OFFSET);
		int added = 0;
		for (int k = 0; k < KIND_COUNT; k++) {
			const uint32_t hash = MakeHash(kNames[k]);
			bool present = false;
			for (void** it = (void**)types[0]; it != (void**)types[1]; ++it)
				if (*it != nullptr && *(uint32_t*)((uint8_t*)*it + 8) == hash) present = true;
			if (present) {
				DevBridge::Log("[TradeRouteCollections] %s is already registered: not added", kNames[k]);
				continue;
			}
			uint8_t* factory = (uint8_t*)gameNew(0x28);
			if (factory == nullptr) continue;
			memset(factory, 0, 0x28);
			*(void**)factory = gFactoryVtbl[k];
			*(uint32_t*)(factory + 8) = hash;
			if (types[1] == types[2]) grow(types, 1);
			*(void**)types[1] = factory;
			types[1] = (uint8_t*)types[1] + 8;
			added++;
		}
		return added;
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[TradeRouteCollections]", "trade route collections not available")) return;
		for (const SlotCheck& s : kSlots) {
			if (((uintptr_t*)(b + s.table))[s.slot] != b + s.function) {
				DevBridge::Log("[TradeRouteCollections] %s is not the expected function: trade route collections not available", s.name);
				return;
			}
		}
		TemplateCreate = (CreateFn)(b + TEMPLATE_CREATE_OFFSET);
		Invalidate = (InvalidateFn)(b + INVALIDATE_OFFSET);
		Unsubscribe = (UnsubscribeFn)(b + UNSUBSCRIBE_OFFSET);
		VectorReserve = (GrowFn)(b + VECTOR_RESERVE_OFFSET);
		MakeRouteObject = (MakeRouteObjectFn)(b + MAKE_ROUTE_OBJECT_OFFSET);
		MakeCityObject = (MakeCityObjectFn)(b + MAKE_CITY_OBJECT_OFFSET);
		EditCity = (EditCityFn)(b + EDIT_CITY_OFFSET);
		TradeManagerEdit = (TradeManagerEditFn)(b + TRADE_MANAGER_EDIT_OFFSET);
		IterateRoutes = (IterateRoutesFn)(b + ITERATE_ROUTES_OFFSET);
		memcpy(gTypeRoute, (void*)(b + TYPEID_TRADE_ROUTE), 16);
		memcpy(gTypeCity, (void*)(b + TYPEID_CITY), 16);
		memcpy(gTypePlayer, (void*)(b + TYPEID_PLAYER), 16);
		memcpy(gCityInterface, (void*)(b + CITY_INTERFACE_IID), 16);
		BuildTables<KIND_PLAYER_ROUTES>(b);
		BuildTables<KIND_CITY_ROUTES>(b);
		BuildTables<KIND_ROUTE_TARGET_CITY>(b);
		BuildTables<KIND_ROUTE_ORIGIN_CITY>(b);

		// the hooks first: a collection must never exist without its destructor hook
		gOk = true;
		const bool ok = Hook(ALLIANCE_DTOR_OFFSET, (void*)&Hook_AllianceDtor, &orig_AllianceDtor)
			&& Hook(START_ROUTE_OFFSET, (void*)&Hook_StartRoute, &orig_StartRoute)
			&& Hook(CLEANUP_ROUTE_OFFSET, (void*)&Hook_CleanupRoute, &orig_CleanupRoute)
			&& Hook(TRADE_DO_TURN_OFFSET, (void*)&Hook_DoTurn, &orig_DoTurn);
		if (!ok) {
			DevBridge::Log("[TradeRouteCollections] hooks FAILED: collections not registered");
			return;
		}
		int added = 0;
		__try { added = RegisterFactories(b); }
		__except (EXCEPTION_EXECUTE_HANDLER) { DevBridge::Log("[TradeRouteCollections] registering the collections faulted"); }
		DevBridge::Log("[TradeRouteCollections] %d collections registered (COLLECTION_PLAYER_TRADE_ROUTES, _CITY_TRADE_ROUTES, _TRADE_ROUTE_TARGET_CITY, _TRADE_ROUTE_ORIGIN_CITY)", added);
	}
}
