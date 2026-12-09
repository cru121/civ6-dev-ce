// SPDX-License-Identifier: AGPL-3.0-only
// Licensed under the GNU Affero General Public License v3.0 (see LICENSE.txt).
#include "MovementRules.h"
#include "Features.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cmath>
#include <cstring>
#include <vector>

namespace MovementRules {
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
	static int UnitProperty(const void* o, uint32_t key) { return o != nullptr ? VariantInt((const char*)o + UNIT_PROPERTIES, key) : 0; }

	typedef void(__fastcall* AlongRouteFn)(void* rules, char* values);
	typedef void(__fastcall* BuildCollectionFn)(void* builder, void* collection);
	typedef bool(__fastcall* PlayerIsAtWarFn)(void* player, int other);
	typedef void* (__fastcall* EditPlayerFn)(int player);
	typedef void* (__fastcall* UnitsFindFn)(void* units, uint32_t id);
	typedef void* (__fastcall* AttributesFn)(void* plot);
	// Database::IDatabaseConnection1 / IDatabaseQuery1 (as BuildingGates / TechGates use them)
	typedef void* (__fastcall* DbPrepareFn)(void* connection, const char* sql, int length);   // +0x18
	typedef void(__fastcall* DbReleaseFn)(void* query);                                        // +0x08
	typedef bool(__fastcall* DbStepFn)(void* query);                                           // +0x20
	typedef void(__fastcall* DbResetFn)(void* query);                                          // +0x38
	typedef const char* (__fastcall* DbTextFn)(void* query, int column);                       // +0xf0
	typedef int(__fastcall* DbIntFn)(void* query, int column);                                 // +0x110

	static AlongRouteFn orig_AlongRoute;
	static BuildCollectionFn orig_BuildFeatureMoves;
	static PlayerIsAtWarFn PlayerIsAtWar;
	static EditPlayerFn EditPlayer;
	static UnitsFindFn UnitsFind;
	static uint32_t gEnemyRoadsKey = 0;
	static bool gOk = false;

	// Reduction rows, by the tile's terrain (rows with a TerrainType, Feature -1 = any feature) and by feature (FeatureType only).
	// Written only while the database loads, read by the movement code (also on pathfinder threads).
	struct Row { uint32_t key; int feature; };
	static std::vector<std::vector<Row>> gByTerrain;
	static std::vector<std::vector<Row>> gByFeature;
	static bool gHasRows = false;

	constexpr int MAX_UNITS = 16;
	constexpr int MAX_KEYS = 16;

	static const Check kChecks[] = {
		{ "Rules::Movement::Instance::AlongRoute", ALONG_ROUTE_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x20, 0x57, 0x48, 0x83, 0xec, 0x30, 0x4c, 0x8b, 0x42, 0x10, 0x48, 0x8b }, 16 },
		{ "AlongRoute: to plot route +0x47", 0x376f2a, { 0x41, 0x80, 0x78, 0x47, 0xff }, 5 },
		{ "BuildCollection<Feature_UnitMovement>", BUILD_FEATURE_MOVES_OFFSET, { 0x40, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0x5c, 0x24, 0x30, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 16 },
		{ "BuildCollection<Feature_UnitMovement>: builder +0 = connection", BUILD_FEATURE_MOVES_OFFSET + 0x17, { 0x48, 0x8b, 0x09, 0x48, 0x8b, 0xf2 }, 6 },
		// Values layout: soft maximum +0x30 (UpdateSoftMaximumCost; MovementCost sets it to 0x7fffff00), regular cost +0x34
		{ "MovementCost::Values::UpdateSoftMaximumCost: +0x30", 0x1ab0d0, { 0x8b, 0x02, 0x3b, 0x41, 0x30, 0x7d, 0x03, 0x89, 0x41, 0x30, 0xc3 }, 11 },
		{ "MovementCost::Values::ChangeRegularCost: +0x34", 0x1a7b80, { 0x8b, 0x02, 0x01, 0x41, 0x34, 0xc3 }, 6 },
		{ "Formation::Movement::MovementCost: soft maximum = 0x7fffff00", 0x1a94c4, { 0x48, 0xc7, 0x45, 0xf0, 0x00, 0xff, 0xff, 0x7f }, 8 },
		// plot layout: terrain +0x2c (ToPlotTerrain), feature +0x3c (ToPlotFeature), owner = CityAttributes (vtable +0x30) +0x1c
		{ "ToPlotTerrain: terrain +0x2c", 0x378ad7, { 0x0f, 0xbf, 0x58, 0x2c }, 4 },
		{ "ToPlotFeature: feature +0x3c", 0x3789f7, { 0x0f, 0xbf, 0x58, 0x3c }, 4 },
		{ "Exports::Plot::GetOwner: attributes (vtable +0x30) +0x1c", 0x5a1414, { 0x48, 0x8b, 0x01, 0xff, 0x50, 0x30, 0x0f, 0xbe, 0x40, 0x1c }, 10 },
		{ "Player::Instance::IsAtWarWith", PLAYER_IS_AT_WAR_OFFSET, { 0x48, 0x8b, 0x89, 0xe0, 0x06, 0x00, 0x00, 0xe9, 0x14, 0xe8, 0xfa, 0xff }, 12 },
		{ "Globals::EditPlayer", EDIT_PLAYER_OFFSET, { 0x8b, 0xd1, 0x48, 0x8b, 0x0d }, 5 },
		{ "Player::Units::Find", UNITS_FIND_OFFSET, { 0x83, 0xfa, 0xff, 0x74, 0x3d, 0x4c, 0x8b, 0x91, 0x98, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x81, 0xa0 }, 16 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		// layout: unit properties (AdjustUnitProperty::Apply), formation owner / unit ids / count (Placement::IsValidLocation(formation))
		{ "AdjustUnitProperty::Apply: unit +0x1e0", 0x8d9d1d, { 0x48, 0x8d, 0x8a, 0xe0, 0x01, 0x00, 0x00 }, 7 },
		{ "IsValidLocation(formation): owner +0xd8", 0x3b0766, { 0x8b, 0x89, 0xd8, 0x00, 0x00, 0x00 }, 6 },
		{ "IsValidLocation(formation): count +0x268", 0x3b0771, { 0x45, 0x8b, 0xbe, 0x68, 0x02, 0x00, 0x00 }, 7 },
		{ "IsValidLocation(formation): ids +0x258, units +0x6c8", 0x3b07a9, { 0x49, 0x8b, 0x86, 0x58, 0x02, 0x00, 0x00, 0x8b, 0x14, 0x06, 0xeb, 0x03, 0x83, 0xca, 0xff, 0x49 }, 16 },
	};

	// ---- units ------------------------------------------------------------------------------------------------------------

	// The formation's units into out; returns how many (0 when there is no formation or it cannot be read).
	static int FormationUnits(const char* formation, void** out) {
		if (formation == nullptr) return 0;
		const int owner = *(const int*)(formation + FORMATION_OWNER);
		const unsigned n = *(const unsigned*)(formation + FORMATION_UNIT_COUNT);
		const uint32_t* ids = *(const uint32_t* const*)(formation + FORMATION_UNIT_IDS);
		if (owner < 0 || owner >= 64 || n == 0 || n > MAX_UNITS || ids == nullptr) return 0;
		void* player = EditPlayer(owner);
		if (player == nullptr) return 0;
		void* units = *(void**)((char*)player + PLAYER_UNITS);
		if (units == nullptr) return 0;
		int count = 0;
		for (unsigned i = 0; i < n; i++) {
			void* u = UnitsFind(units, ids[i]);
			if (u != nullptr) out[count++] = u;
		}
		return count;
	}

	// ---- 2. roads in enemy territory --------------------------------------------------------------------------------------
	// True when the road of this step must not count: the game has CAPABILITY_DEVCE_NO_ENEMY_ROADS, the destination is owned
	// by a player at war with the mover, and not every unit of the stack has DEVCE_USE_ENEMY_ROADS.
	static bool EnemyRoad(const char* values) {
		const char* formation = *(const char* const*)(values + VALUES_FORMATION);
		char* to = *(char* const*)(values + VALUES_TO);
		if (formation == nullptr || to == nullptr) return false;
		if (*(const uint8_t*)(to + PLOT_ROUTE) == 0xff) return false;   // no road: the game's rule does nothing anyway
		if (!Features::On(Features::NoEnemyRoads)) return false;   // CAPABILITY_DEVCE_NO_ENEMY_ROADS
		const char* attributes = (const char*)((AttributesFn)(*(void***)to)[PLOT_CITY_ATTRIBUTES / 8])(to);
		if (attributes == nullptr) return false;
		const int plotOwner = *(const int8_t*)(attributes + ATTRIBUTES_OWNER);
		const int owner = *(const int*)(formation + FORMATION_OWNER);
		if (plotOwner < 0 || owner < 0 || owner >= 64 || plotOwner == owner) return false;
		void* player = EditPlayer(owner);
		if (player == nullptr || !PlayerIsAtWar(player, plotOwner)) return false;
		void* units[MAX_UNITS];
		const int n = FormationUnits(formation, units);
		if (n == 0) return true;
		for (int i = 0; i < n; i++) if (UnitProperty(units[i], gEnemyRoadsKey) < 1) return true;
		return false;
	}

	// ---- 1. terrain / feature reductions ----------------------------------------------------------------------------------
	static int Scale(int cost, double factor) {
		const int r = (int)std::lround(cost * factor);
		return r < 1 ? 1 : r;   // the engine turns a cost below 1 into a whole movement point
	}

	static void Reduce(char* values) {
		const char* formation = *(const char* const*)(values + VALUES_FORMATION);
		const char* to = *(const char* const*)(values + VALUES_TO);
		if (formation == nullptr || to == nullptr) return;
		const int terrain = *(const int16_t*)(to + PLOT_TERRAIN);
		const int feature = *(const int16_t*)(to + PLOT_FEATURE);

		// the distinct properties that apply on this tile
		uint32_t keys[MAX_KEYS];
		int nKeys = 0;
		auto add = [&](const std::vector<Row>& rows) {
			for (const Row& r : rows) {
				if (r.feature != -1 && r.feature != feature) continue;
				bool seen = false;
				for (int k = 0; k < nKeys; k++) if (keys[k] == r.key) { seen = true; break; }
				if (!seen && nKeys < MAX_KEYS) keys[nKeys++] = r.key;
			}
		};
		if (terrain >= 0 && (size_t)terrain < gByTerrain.size()) add(gByTerrain[terrain]);
		if (feature >= 0 && (size_t)feature < gByFeature.size()) add(gByFeature[feature]);
		if (nKeys == 0) return;

		// the stack moves at its smallest reduction (largest remaining cost factor)
		void* units[MAX_UNITS];
		const int n = FormationUnits(formation, units);
		if (n == 0) return;
		double factor = 0.0;
		for (int i = 0; i < n; i++) {
			double f = 1.0;
			for (int k = 0; k < nKeys; k++) {
				int p = UnitProperty(units[i], keys[k]);
				if (p <= 0) continue;
				if (p > 100) p = 100;
				f *= (100 - p) / 100.0;
			}
			const double minFactor = (100 - MAX_REDUCTION) / 100.0;
			if (f < minFactor) f = minFactor;
			if (f > factor) factor = f;
		}
		if (factor >= 1.0) return;

		// The tile cost so far is min(regular, soft maximum): scaling both scales it, and river / embark costs added later stay whole.
		int* regular = (int*)(values + VALUES_REGULAR);
		int* softMax = (int*)(values + VALUES_SOFT_MAX);
		if (*regular > 0) *regular = Scale(*regular, factor);
		if (*softMax != NO_SOFT_MAX && *softMax > 0) *softMax = Scale(*softMax, factor);
	}

	// No C++ objects with destructors here (__try).
	static bool SafeEnemyRoad(const char* values) {
		__try { return EnemyRoad(values); }
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	static void SafeReduce(char* values) {
		__try { Reduce(values); }
		__except (EXCEPTION_EXECUTE_HANDLER) {}
	}

	static void __fastcall Hook_AlongRoute(void* rules, char* values) {
		if (values == nullptr || !SafeEnemyRoad(values)) orig_AlongRoute(rules, values);
		if (gHasRows && values != nullptr) SafeReduce(values);
	}

	// ---- database ---------------------------------------------------------------------------------------------------------
	template <typename T> static T Slot(void* object, size_t offset) { return (T)(*(void***)object)[offset / 8]; }

	static void LoadTable(void* connection) {
		gHasRows = false;
		gByTerrain.clear();
		gByFeature.clear();
		if (connection == nullptr) return;
		// TerrainTypes / FeatureTypes index = position in Terrains / Features by rowid, as the game numbers them; -1 = not given
		const char* sql =
			"SELECT r.Property, "
			"CASE WHEN r.TerrainType IS NULL THEN -1 ELSE (SELECT count(*) FROM Terrains x WHERE x.rowid < t.rowid) END, "
			"CASE WHEN r.FeatureType IS NULL THEN -1 ELSE (SELECT count(*) FROM Features x WHERE x.rowid < f.rowid) END, "
			"r.TerrainType, r.FeatureType, (r.TerrainType IS NULL OR t.rowid IS NOT NULL) AND (r.FeatureType IS NULL OR f.rowid IS NOT NULL) "
			"FROM DevCE_MovementCostReductions r "
			"LEFT JOIN Terrains t ON t.TerrainType = r.TerrainType LEFT JOIN Features f ON f.FeatureType = r.FeatureType";
		void* q = Slot<DbPrepareFn>(connection, 0x18)(connection, sql, -1);
		if (q == nullptr) {
			DevBridge::Log("[MovementRules] no DevCE_MovementCostReductions table: no terrain / feature reductions");
			return;
		}
		int rows = 0, skipped = 0;
		while (Slot<DbStepFn>(q, 0x20)(q)) {
			const char* property = Slot<DbTextFn>(q, 0xf0)(q, 0);
			const int terrain = Slot<DbIntFn>(q, 0x110)(q, 1);
			const int feature = Slot<DbIntFn>(q, 0x110)(q, 2);
			const char* terrainType = Slot<DbTextFn>(q, 0xf0)(q, 3);
			const char* featureType = Slot<DbTextFn>(q, 0xf0)(q, 4);
			const bool known = Slot<DbIntFn>(q, 0x110)(q, 5) != 0;
			if (property == nullptr || property[0] == '\0' || !known || (terrain < 0 && feature < 0) || terrain > 4096 || feature > 4096) {
				DevBridge::Log("[MovementRules] row skipped: Property %s, TerrainType %s, FeatureType %s",
					property ? property : "(null)", terrainType ? terrainType : "(null)", featureType ? featureType : "(null)");
				skipped++;
				continue;
			}
			const Row r = { MakeHash(property), terrain >= 0 ? feature : -1 };
			std::vector<std::vector<Row>>& index = terrain >= 0 ? gByTerrain : gByFeature;
			const int at = terrain >= 0 ? terrain : feature;
			if ((size_t)at >= index.size()) index.resize((size_t)at + 1);
			index[at].push_back(r);
			rows++;
		}
		Slot<DbResetFn>(q, 0x38)(q);
		Slot<DbReleaseFn>(q, 0x08)(q);
		gHasRows = rows > 0;
		DevBridge::Log("[MovementRules] terrain / feature reductions %s: %d rows, %d skipped", rows > 0 ? "ON" : "off (no rows)", rows, skipped);
	}

	static void SafeLoadTable(void* connection) {
		__try { LoadTable(connection); }
		__except (EXCEPTION_EXECUTE_HANDLER) {
			gHasRows = false;
			DevBridge::Log("[MovementRules] reading the table faulted: no terrain / feature reductions");
		}
	}

	static void __fastcall Hook_BuildFeatureMoves(void* builder, void* collection) {
		orig_BuildFeatureMoves(builder, collection);
		SafeLoadTable(builder != nullptr ? *(void**)builder : nullptr);
	}

	// ---- setup ------------------------------------------------------------------------------------------------------------
	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[MovementRules]", "movement rules not available")) return;
		PlayerIsAtWar = (PlayerIsAtWarFn)(b + PLAYER_IS_AT_WAR_OFFSET);
		EditPlayer = (EditPlayerFn)(b + EDIT_PLAYER_OFFSET);
		UnitsFind = (UnitsFindFn)(b + UNITS_FIND_OFFSET);
		gEnemyRoadsKey = MakeHash(ENEMY_ROADS_PROPERTY);
		gOk = true;
		const bool ok = Hook(BUILD_FEATURE_MOVES_OFFSET, (void*)&Hook_BuildFeatureMoves, &orig_BuildFeatureMoves)
			&& Hook(ALONG_ROUTE_OFFSET, (void*)&Hook_AlongRoute, &orig_AlongRoute);
		DevBridge::Log("[MovementRules] hooks %s: with %s no roads in enemy territory without %s; reductions are read when the database loads",
			ok ? "installed" : "FAILED", ENEMY_ROADS_CAPABILITY, ENEMY_ROADS_PROPERTY);
	}
}
