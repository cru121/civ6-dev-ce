// SPDX-License-Identifier: AGPL-3.0-only
#include "TradeRouteYields.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>
#include <string>
#include <vector>

namespace TradeRouteYields {
	// ---- helpers (each Dev CE feature carries its own copies) ---------------------------------------------------------------
	struct Check { const char* name; uintptr_t rva; uint8_t bytes[16]; size_t n; };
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
	// A whole-number property (VariantMap vtable +0x60); 0 when missing or not a number, as Lua GetProperty.
	static int VariantInt(const void* map, uint32_t key) {
		typedef const uint8_t* (__fastcall* VariantGetFn)(void* map, uint32_t key);
		if (map == nullptr) return 0;
		void* m = const_cast<void*>(map);
		const uint8_t* v = ((VariantGetFn)(*(void***)m)[0x60 / 8])(m, key);
		if (v == nullptr) return 0;
		const uint16_t type = *(const uint16_t*)v;
		const uint32_t flags = *(const uint32_t*)(v + 0x14);
		const bool isNumber = ((flags >> 29) & 1) == 0 && type <= 0x15 && ((0x30002eu >> type) & 1) != 0;
		return isNumber ? *(const int*)(v + 8) : 0;
	}
	static int CityProperty(const void* o, uint32_t key) { return o != nullptr ? VariantInt((const char*)o + CITY_PROPERTIES, key) : 0; }

	typedef void(__fastcall* YieldsFn)(void* manager, const void* origin, const void* destination, void* out, int resource, bool flag, int onlyYield);
	typedef void(__fastcall* BuildCollectionFn)(void* builder, void* collection);
	typedef void* (__fastcall* EditCityFn)(const void* cityId);
	// Database::IDatabaseConnection1 / IDatabaseQuery1 (as BuildingGates / TechGates use them)
	typedef void* (__fastcall* DbPrepareFn)(void* connection, const char* sql, int length);   // +0x18
	typedef void(__fastcall* DbReleaseFn)(void* query);                                        // +0x08
	typedef bool(__fastcall* DbStepFn)(void* query);                                           // +0x20
	typedef void(__fastcall* DbResetFn)(void* query);                                          // +0x38
	typedef const char* (__fastcall* DbTextFn)(void* query, int column);                       // +0xf0
	typedef int(__fastcall* DbIntFn)(void* query, int column);                                 // +0x110

	static YieldsFn orig_OriginYields;
	static YieldsFn orig_DestinationYields;
	static BuildCollectionFn orig_BuildRouteYields;
	static EditCityFn EditCity;
	static bool gOk = false;

	enum RouteType { ROUTE_ANY, ROUTE_DOMESTIC, ROUTE_INTERNATIONAL };
	struct Row {
		uint32_t key;          // origin city property: amount per counted unit
		uint32_t countKey;     // property on the counted city
		int yield;             // YieldTypes index
		bool countInDestination;
		RouteType route;
	};
	static std::vector<Row> gPayOrigin;
	static std::vector<Row> gPayDestination;

	static const Check kChecks[] = {
		{ "Trade::Manager::CalculateOriginYieldsFromModifiers", ORIGIN_YIELDS_OFFSET, { 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x4c, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x55 }, 16 },
		{ "Trade::Manager::CalculateDestinationYieldsFromModifiers", DESTINATION_YIELDS_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55 }, 16 },
		{ "CalculateDestinationYieldsFromModifiers: EditCity(origin), EditCity(destination)", DESTINATION_YIELDS_OFFSET + 0x6c, { 0xe8, 0x7f, 0x89, 0xcb, 0xff, 0x48, 0x8b, 0xce, 0x4c, 0x8b, 0xf8, 0xe8, 0x74, 0x89, 0xcb, 0xff }, 16 },
		{ "BuildCollection<District_TradeRouteYield>", BUILD_ROUTE_YIELDS_OFFSET, { 0x40, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0x5c, 0x24, 0x30, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 16 },
		{ "BuildCollection<District_TradeRouteYield>: builder +0 = connection", BUILD_ROUTE_YIELDS_OFFSET + 0x17, { 0x48, 0x8b, 0x09, 0x48, 0x8b, 0xf2 }, 6 },
		{ "City::CManager::EditCity", EDIT_CITY_OFFSET, { 0x40, 0x57, 0x48, 0x83, 0xec, 0x20, 0x0f, 0xb7, 0x01, 0x66, 0x83, 0xf8, 0xff }, 13 },
		{ "Vector<FixedPointT<8>>::assign: data +0x10", 0x370f50, { 0x48, 0x8b, 0x51, 0x10 }, 4 },
		{ "Vector<FixedPointT<8>>::assign: size +0x20", 0x370f99, { 0x89, 0x59, 0x20, 0x5b, 0xc3 }, 5 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		{ "Lua City:GetProperty: properties +0x1a0", 0x6c92de, { 0x4c, 0x8d, 0x80, 0xa0, 0x01, 0x00, 0x00 }, 7 },
	};

	// ---- yields -----------------------------------------------------------------------------------------------------------

	// Adds the rows' amounts to out (one FixedPointT<8> per yield). No C++ objects here (__try).
	static void AddRows(const Row* rows, size_t n, const void* originId, const void* destinationId, void* out, int onlyYield) {
		__try {
			if (out == nullptr || originId == nullptr || destinationId == nullptr) return;
			int* data = *(int**)((char*)out + VECTOR_DATA);
			const uint32_t size = *(const uint32_t*)((char*)out + VECTOR_SIZE);
			if (data == nullptr) return;
			void* origin = EditCity(originId);
			void* destination = EditCity(destinationId);
			if (origin == nullptr || destination == nullptr) return;
			const bool domestic = *(const int16_t*)((const char*)originId + CITYID_PLAYER) == *(const int16_t*)((const char*)destinationId + CITYID_PLAYER);
			for (size_t i = 0; i < n; i++) {
				const Row& r = rows[i];
				if (r.yield < 0 || (uint32_t)r.yield >= size) continue;
				if (onlyYield != -1 && onlyYield != r.yield) continue;
				if (r.route == ROUTE_DOMESTIC && !domestic) continue;
				if (r.route == ROUTE_INTERNATIONAL && domestic) continue;
				const int rate = CityProperty(origin, r.key);
				if (rate == 0) continue;
				const int count = CityProperty(r.countInDestination ? destination : origin, r.countKey);
				if (count == 0) continue;
				data[r.yield] += (int)((long long)rate * count * 256);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER) {}
	}

	static void __fastcall Hook_OriginYields(void* manager, const void* origin, const void* destination, void* out, int resource, bool flag, int onlyYield) {
		orig_OriginYields(manager, origin, destination, out, resource, flag, onlyYield);
		if (!gPayOrigin.empty()) AddRows(gPayOrigin.data(), gPayOrigin.size(), origin, destination, out, onlyYield);
	}

	static void __fastcall Hook_DestinationYields(void* manager, const void* origin, const void* destination, void* out, int resource, bool flag, int onlyYield) {
		orig_DestinationYields(manager, origin, destination, out, resource, flag, onlyYield);
		if (!gPayDestination.empty()) AddRows(gPayDestination.data(), gPayDestination.size(), origin, destination, out, onlyYield);
	}

	// ---- database ---------------------------------------------------------------------------------------------------------
	template <typename T> static T Slot(void* object, size_t offset) { return (T)(*(void***)object)[offset / 8]; }

	static bool Is(const char* text, const char* value) { return text != nullptr && _stricmp(text, value) == 0; }

	static void LoadTable(void* connection) {
		gPayOrigin.clear();
		gPayDestination.clear();
		if (connection == nullptr) return;
		// YieldTypes index = position in Yields by rowid, as the game numbers them
		const char* sql = "SELECT (SELECT count(*) FROM Yields x WHERE x.rowid < y.rowid), t.Property, t.CountProperty, t.CountIn, t.PaysTo, t.RouteType "
			"FROM DevCE_TradeRouteYields t JOIN Yields y ON y.YieldType = t.YieldType";
		void* q = Slot<DbPrepareFn>(connection, 0x18)(connection, sql, -1);
		if (q == nullptr) {
			DevBridge::Log("[TradeRouteYields] no DevCE_TradeRouteYields table: off");
			return;
		}
		int skipped = 0;
		while (Slot<DbStepFn>(q, 0x20)(q)) {
			const int yield = Slot<DbIntFn>(q, 0x110)(q, 0);
			const char* property = Slot<DbTextFn>(q, 0xf0)(q, 1);
			const char* countProperty = Slot<DbTextFn>(q, 0xf0)(q, 2);
			const char* countIn = Slot<DbTextFn>(q, 0xf0)(q, 3);
			const char* paysTo = Slot<DbTextFn>(q, 0xf0)(q, 4);
			const char* routeType = Slot<DbTextFn>(q, 0xf0)(q, 5);
			Row r = {};
			r.yield = yield;
			r.key = (property != nullptr && property[0] != '\0') ? MakeHash(property) : 0;
			r.countKey = (countProperty != nullptr && countProperty[0] != '\0') ? MakeHash(countProperty) : 0;
			r.countInDestination = !Is(countIn, "ORIGIN");
			const bool countInOk = Is(countIn, "ORIGIN") || Is(countIn, "DESTINATION");
			const bool payOrigin = Is(paysTo, "ORIGIN");
			const bool paysToOk = payOrigin || Is(paysTo, "DESTINATION");
			r.route = Is(routeType, "DOMESTIC") ? ROUTE_DOMESTIC : Is(routeType, "INTERNATIONAL") ? ROUTE_INTERNATIONAL : ROUTE_ANY;
			const bool routeOk = Is(routeType, "ANY") || r.route != ROUTE_ANY;
			if (r.key == 0 || r.countKey == 0 || yield < 0 || !countInOk || !paysToOk || !routeOk) {
				DevBridge::Log("[TradeRouteYields] row skipped: Property %s, CountProperty %s, CountIn %s, PaysTo %s, RouteType %s",
					property ? property : "(null)", countProperty ? countProperty : "(null)", countIn ? countIn : "(null)", paysTo ? paysTo : "(null)", routeType ? routeType : "(null)");
				skipped++;
				continue;
			}
			(payOrigin ? gPayOrigin : gPayDestination).push_back(r);
		}
		Slot<DbResetFn>(q, 0x38)(q);
		Slot<DbReleaseFn>(q, 0x08)(q);
		const size_t rows = gPayOrigin.size() + gPayDestination.size();
		DevBridge::Log("[TradeRouteYields] %s: %d rows paying the origin city, %d paying the destination city, %d skipped", rows > 0 ? "ON" : "no rows, off",
			(int)gPayOrigin.size(), (int)gPayDestination.size(), skipped);
	}

	static void SafeLoadTable(void* connection) {
		__try { LoadTable(connection); }
		__except (EXCEPTION_EXECUTE_HANDLER) {
			gPayOrigin.clear();
			gPayDestination.clear();
			DevBridge::Log("[TradeRouteYields] reading the table faulted: off");
		}
	}

	static void __fastcall Hook_BuildRouteYields(void* builder, void* collection) {
		orig_BuildRouteYields(builder, collection);
		SafeLoadTable(builder != nullptr ? *(void**)builder : nullptr);
	}

	// ---- setup ------------------------------------------------------------------------------------------------------------
	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[TradeRouteYields]", "trade route yields not available")) return;
		EditCity = (EditCityFn)(b + EDIT_CITY_OFFSET);
		gOk = true;
		const bool ok = Hook(BUILD_ROUTE_YIELDS_OFFSET, (void*)&Hook_BuildRouteYields, &orig_BuildRouteYields)
			&& Hook(ORIGIN_YIELDS_OFFSET, (void*)&Hook_OriginYields, &orig_OriginYields)
			&& Hook(DESTINATION_YIELDS_OFFSET, (void*)&Hook_DestinationYields, &orig_DestinationYields);
		DevBridge::Log("[TradeRouteYields] hooks %s (rows are read when the database loads)", ok ? "installed" : "FAILED");
	}
}
