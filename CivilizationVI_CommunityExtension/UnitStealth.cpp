// SPDX-License-Identifier: AGPL-3.0-only
// Licensed under the GNU Affero General Public License v3.0 (see LICENSE.txt).
#include "UnitStealth.h"
#include "HiddenNationality.h"
#include "Features.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>

namespace UnitStealth {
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

	typedef bool(__fastcall* IsVisibleUnitFn)(void* vis, void* unit);
	typedef bool(__fastcall* CombatIsUnitVisibleFn)(int player, void* unit, unsigned flags);
	typedef unsigned(__fastcall* GetVisibleOpposingFn)(int player, void* units, void* out);
	typedef void* (__fastcall* EditPlayerFn)(int player);
	typedef void* (__fastcall* EditMapFn)();
	typedef int(__fastcall* PlotDistanceFn)(void* map, int x1, int y1, int x2, int y2);
	typedef int(__fastcall* PlacementSetFn)(void* unit, const int* plot, unsigned flags, unsigned flags2);
	typedef int(__fastcall* GetLocalPlayerFn)();
	typedef void* (__fastcall* GetLocalVisibilityFn)();
	typedef int(__fastcall* RevealedStateFn)(void* vis, void* unit);
	typedef void* (__fastcall* PlayerManagerFn)();
	struct ComponentID { int16_t owner; int16_t kind; uint32_t id; };   // kind 1 = unit
	typedef int(__fastcall* EventSendFn)(uint64_t type, const ComponentID* id, int value);
	typedef void(__fastcall* ResolveCombatFn)(void* results);
	typedef void* (__fastcall* GetUnitFn)(const ComponentID* id);
	typedef bool(__fastcall* IsDeadFn)(void* unit);
	typedef void(__fastcall* SetBoolFn)(void* var, const uint8_t* value, uint8_t same);
	typedef void* (__fastcall* BestDefenderFn)(const int* plot, int ownerFilter, int attackingPlayer, void* attackingUnit, unsigned flags);
	typedef void* (__fastcall* BestDefenderUiFn)(const int* plot, int ownerFilter, void* district, unsigned flags);
	typedef void* (__fastcall* GetUnitsFn)(void* container, int x, int y, int layer);
	typedef void* (__fastcall* ContainerFn)(void* map);
	typedef int(__fastcall* IsValidLocationFn)(void* formation, const int* plot, unsigned flags, int* out, int maxRange, void* fn);
	typedef int(__fastcall* SetFormationFn)(void* formation, const int* plot, unsigned flags, unsigned flags2);
	typedef bool(__fastcall* IsEnemyAtFn)(void* unit, const int* plot);
	typedef unsigned(__fastcall* FriendlyCountFn)(void* unit, const void* units, bool flag);
	typedef bool(__fastcall* SlowedByZocFn)(void* formation, const void* from, const void* to, void* p4);
	typedef bool(__fastcall* SlowedByZocAttrFn)(void* formation, const void* from, const void* to, void* p4, void* attributes);
	typedef bool(__fastcall* IsDefensibleFn)(void* district);
	typedef int(__fastcall* DistrictOwnerFn)(void* district);
	typedef void(__fastcall* DestroyUnitFn)(void* manager, void* unit, bool flag, int value);

	static IsVisibleUnitFn orig_IsVisibleUnit;
	static CombatIsUnitVisibleFn orig_CombatIsUnitVisible;
	static GetVisibleOpposingFn orig_GetVisibleOpposing;
	static EditPlayerFn EditPlayer;
	static EditMapFn EditMap;
	static PlotDistanceFn PlotDistance;
	static PlacementSetFn orig_PlacementSet;
	static GetLocalPlayerFn GetLocalPlayer;
	static GetLocalVisibilityFn GetLocalVisibility;
	static RevealedStateFn RevealedState;
	static PlayerManagerFn PlayerManager;
	static EventSendFn EventSend;
	static ResolveCombatFn orig_ResolveCombat;
	static GetUnitFn GetUnit;
	static IsDeadFn IsDead;
	static SetBoolFn SetBool;
	static thread_local void* gInCombat[3] = { nullptr, nullptr, nullptr };   // stealthed combatants shown during ResolveCombat
	static BestDefenderFn orig_BestDefender;
	static BestDefenderUiFn orig_BestDefenderUi;
	static GetUnitsFn GetUnits;
	static IsValidLocationFn IsValidLocation;
	static SetFormationFn SetFormation;
	static IsEnemyAtFn orig_IsEnemyAt;
	static FriendlyCountFn orig_FriendlyCount;
	static thread_local int gMoveScope = 0;   // inside GetBestDefender / IsEnemyAt: "ignore visibility" still hides stealthed units
	static thread_local int gDisplacing = 0;
	static SlowedByZocFn orig_SlowedByZoc;
	static SlowedByZocAttrFn orig_SlowedByZocAttr;
	static IsDefensibleFn orig_IsDefensible;
	static DistrictOwnerFn DistrictOwner;
	static DestroyUnitFn orig_DestroyUnit;
	static thread_local void* gRemoving = nullptr;   // the detector DestroyUnit is removing: never counted (compared, not read)
	// Inside IsSlowedByZOC for a formation of truly stealthed units: its owner and units (gZocCount 0 = no such test running)
	static thread_local int gZocOwner = -1;
	static thread_local int gZocCount = 0;
	static thread_local void* gZocUnits[16];
	static uint32_t gStealthKey = 0, gDetectKey = 0;
	static bool gOk = false;
	static bool gInstalled = false;

	static const Check kChecks[] = {
		{ "Visibility::Instance::IsVisible(Unit*)", IS_VISIBLE_UNIT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x56, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xda, 0x4c, 0x8b, 0xc9 }, 16 },
		{ "IsVisible: viewer +0x98", 0x357932, { 0x41, 0x8b, 0xb1, 0x98, 0x00, 0x00, 0x00 }, 7 },
		{ "IsVisible: owner +0x128", 0x357939, { 0x39, 0xb3, 0x28, 0x01, 0x00, 0x00 }, 6 },
		{ "IsVisible: hidden +0x700", 0x357941, { 0x80, 0xbb, 0x00, 0x07, 0x00, 0x00, 0x00 }, 7 },
		{ "IsVisible: revealed +0x718", 0x35794a, { 0x80, 0xbb, 0x18, 0x07, 0x00, 0x00, 0x00 }, 7 },
		{ "IsVisible: plot x +0xf8", 0x3578e9, { 0x8b, 0x92, 0xf8, 0x00, 0x00, 0x00, 0x8b, 0x8b, 0xfc, 0x00, 0x00, 0x00 }, 12 },
		{ "Combat::Manager::IsUnitVisible", COMBAT_IS_UNIT_VISIBLE_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x20, 0x41 }, 16 },
		{ "Placement::GetVisibleOpposingUnits", GET_VISIBLE_OPPOSING_OFFSET, { 0x40, 0x53, 0x55, 0x41, 0x56, 0x48, 0x83, 0xec, 0x20, 0x49, 0x8b, 0xd8, 0x44, 0x8b, 0xf1, 0x48 }, 16 },
		{ "Globals::EditPlayer", EDIT_PLAYER_OFFSET, { 0x8b, 0xd1, 0x48, 0x8b, 0x0d }, 5 },
		{ "Globals::EditMap", EDIT_MAP_OFFSET, { 0x48, 0x8b, 0x05 }, 3 },
		{ "Map::IInstance::GetPlotDistance", PLOT_DISTANCE_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x10, 0x57, 0x45, 0x8b, 0xd9, 0x44, 0x8b, 0xd2, 0x48, 0x8b, 0xd9, 0x45 }, 16 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		// layout: unit properties (AdjustUnitProperty::Apply), player units (Techs::SetTech), unit list (Units::DoTurnActivate)
		{ "AdjustUnitProperty::Apply: unit +0x1e0", 0x8d9d1d, { 0x48, 0x8d, 0x8a, 0xe0, 0x01, 0x00, 0x00 }, 7 },
		{ "Techs::SetTech: player units +0x6c8", 0x3359fc, { 0x48, 0x8b, 0x89, 0xc8, 0x06, 0x00, 0x00 }, 7 },
		{ "Units::DoTurnActivate: unit list +0xd0", 0x34e31e, { 0x49, 0x8b, 0x9d, 0xd0, 0x00, 0x00, 0x00 }, 7 },
		{ "Unit::Placement::Set", PLACEMENT_SET_OFFSET, { 0x40, 0x55, 0x57, 0x41, 0x54, 0x41, 0x55, 0x48, 0x8d, 0xac, 0x24, 0x48, 0xff, 0xff, 0xff, 0x48 }, 16 },
		{ "Globals::GetLocalPlayer", GET_LOCAL_PLAYER_OFFSET, { 0x48, 0x8b, 0x0d, 0x01, 0x5c, 0xb4, 0x00, 0x48, 0x85, 0xc9 }, 10 },
		{ "Globals::GetLocalPlayerVisibility", GET_LOCAL_VISIBILITY_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x48, 0x8b, 0x0d }, 7 },
		{ "Visibility::Instance::GetRevealedState(Unit*)", REVEALED_STATE_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x4c, 0x8b, 0xc1, 0x48, 0x85, 0xd2 }, 10 },
		{ "Player::Manager::Edit", PLAYER_MANAGER_OFFSET, { 0x48, 0x8b, 0x05 }, 3 },
		{ "Visibility::Manager::Initialize: player list +0xa20", 0x35afb1, { 0x48, 0x8b, 0x98, 0x20, 0x0a, 0x00, 0x00, 0x48, 0x8b, 0xa8, 0x28, 0x0a, 0x00, 0x00 }, 14 },
		{ "Reporting::Event::Send(type, ComponentID*, int)", EVENT_SEND_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x57, 0x48, 0x81, 0xec, 0xa0, 0x00 }, 16 },
		{ "Combat::Manager::ResolveCombat", RESOLVE_COMBAT_OFFSET, { 0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41 }, 16 },
		{ "ResolveCombat: attacker / defender / third unit", 0x15d3f5, { 0x49, 0x8b, 0x1e }, 3 },
		{ "Unit::CManager::GetUnit", GET_UNIT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x0f, 0xb7, 0x01, 0x48, 0x8b, 0xd9 }, 16 },
		{ "Unit::Instance::IsDead", IS_DEAD_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x8b, 0x99, 0xc0, 0x04, 0x00, 0x00 }, 12 },
		{ "MoveAssignmentDo<bool>", SET_BOOL_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b, 0x41, 0x08, 0x48, 0x8b }, 16 },
		{ "Combat::Manager::GetBestDefender", BEST_DEFENDER_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55 }, 16 },
		{ "GetBestDefender: IsUnitVisible(attacker, unit, flags)", 0x159378, { 0x44, 0x8b, 0xc7, 0x48, 0x8b, 0xd3, 0x8b, 0xcd, 0xe8, 0xeb, 0x13, 0x00, 0x00 }, 13 },
		{ "Combat::Manager::IsEnemyAt", IS_ENEMY_AT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x48 }, 16 },
		{ "IsEnemyAt: IsUnitVisible(.., 0x101)", 0x15a3e5, { 0x41, 0xb8, 0x01, 0x01, 0x00, 0x00, 0x48, 0x8b, 0xd3, 0x8b, 0xce, 0xe8 }, 12 },
		{ "Placement::GetFriendlyUnitsOfTypeCount(unit)", FRIENDLY_COUNT_OFFSET, { 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7c, 0x24, 0x20, 0x41 }, 16 },
		{ "Combat::Manager::GetBestDefender(district)", BEST_DEFENDER_UI_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x20, 0x4c }, 16 },
		{ "Map::UnitContainer::GetUnits(x, y, layer)", GET_UNITS_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x7c, 0x24, 0x10, 0x41, 0x8b, 0xd8, 0x8b, 0xfa, 0x4c }, 16 },
		{ "IsOccupiedByEnemy: map container slot +0xb8", 0x3787fd, { 0x41, 0xff, 0x91, 0xb8, 0x00, 0x00, 0x00 }, 7 },
		{ "Unit::Placement::IsValidLocation(formation)", IS_VALID_LOCATION_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x44, 0x89, 0x44, 0x24, 0x18, 0x48 }, 16 },
		{ "Unit::Placement::Set(formation)", SET_FORMATION_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57 }, 16 },
		// Player::Diplomacy::ExpelFromTile: IsValidLocation(formation, plot, 0x10, &out, 0x7fffffff, &emptyFn) == 2 -> Set(unit +0xbb8, &out, 1, 0)
		{ "ExpelFromTile: expel flags 0x10", 0x2a4581, { 0x41, 0xb8, 0x10, 0x00, 0x00, 0x00 }, 6 },
		{ "ExpelFromTile: formation +0xbb8, Set(.., 1, 0)", 0x2a45a7, { 0x83, 0xf8, 0x02, 0x75, 0x33, 0x48, 0x8b, 0x8f, 0xb8, 0x0b, 0x00, 0x00, 0x44, 0x8d, 0x40, 0xff }, 16 },
		// RangedAttackInto sets the revealed flag: MoveAssignmentDo<bool>(unit +0x708, &1, 1)
		{ "RangedAttackInto: revealed var +0x708", 0x15b229, { 0x48, 0x8d, 0x8f, 0x08, 0x07, 0x00, 0x00 }, 7 },
		// Unit::Instance::RestoreVisibility sends the same event: Send(0xc1300ee7, &{owner +0x128, 1, id +0xb0}, revealed state)
		{ "RestoreVisibility: unit id +0xb0, event", 0x3a4e20, { 0x8b, 0x8b, 0xb0, 0x00, 0x00, 0x00, 0x89, 0x4d, 0x1c, 0xc7, 0x45, 0xf0, 0xe7, 0x0e, 0x30, 0xc1 }, 16 },
		// zone of control
		{ "Formation::Movement::IsSlowedByZOC", SLOWED_BY_ZOC_OFFSET, { 0x48, 0x8b, 0xc4, 0x4c, 0x89, 0x48, 0x20, 0x53, 0x41, 0x55, 0x48, 0x83, 0xec, 0x68, 0x80, 0xb9 }, 16 },
		{ "Formation::Movement::IsSlowedByZOC(attributes)", SLOWED_BY_ZOC_ATTR_OFFSET, { 0x48, 0x8b, 0xc4, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x50, 0x4c, 0x8b, 0xb4 }, 16 },
		{ "IsInEnemyZOC: IsVisible(vis, enemy unit)", ZOC_IS_VISIBLE_CALL, { 0x48, 0x8b, 0x4c, 0x24, 0x48, 0x48, 0x8b, 0xd3, 0xe8, 0x89, 0xf2, 0xfd, 0xff }, 13 },
		{ "IsInEnemyZOC: IsDefensible(district)", ZOC_IS_DEFENSIBLE_CALL, { 0x48, 0x8b, 0xc8, 0xe8, 0x8c, 0xa3, 0xe1, 0xff }, 8 },
		{ "District::Instance::IsDefensible", IS_DEFENSIBLE_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9, 0xe8, 0x52, 0xff, 0xff, 0xff }, 14 },
		{ "District::Instance::GetOwner", DISTRICT_OWNER_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9, 0xe8, 0xf2, 0x31, 0xeb, 0xff }, 14 },
		// unit removal
		{ "Unit::Manager::DestroyUnit", DESTROY_UNIT_OFFSET, { 0x48, 0x8b, 0xc4, 0x44, 0x88, 0x40, 0x18, 0x48, 0x89, 0x48, 0x08, 0x55, 0x41, 0x55, 0x48, 0x8d }, 16 },
		{ "DoDelayedDeath: dying +0x2e8, DestroyUnit = vtable +0x60", DO_DELAYED_DEATH_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x80, 0xba, 0xe8, 0x02, 0x00, 0x00, 0x00, 0x74, 0x14, 0x48, 0x8b, 0x01 }, 16 },
		// formation layout (Placement::GetFriendlyUnitsOfTypeCount(formation)): owner +0xd8, unit ids +0x258, count +0x268
		{ "GetFriendlyUnitsOfTypeCount(formation): owner +0xd8", 0x3afd6e, { 0x8b, 0x89, 0xd8, 0x00, 0x00, 0x00 }, 6 },
		{ "GetFriendlyUnitsOfTypeCount(formation): count +0x268", 0x3afd7e, { 0x44, 0x8b, 0xb5, 0x68, 0x02, 0x00, 0x00 }, 7 },
		{ "GetFriendlyUnitsOfTypeCount(formation): ids +0x258", 0x3afd9e, { 0x48, 0x8b, 0x85, 0x58, 0x02, 0x00, 0x00 }, 7 },
	};

	static int Owner(void* unit) { return *(int*)((char*)unit + UNIT_OWNER); }
	static bool OnMap(void* unit) { return *(int*)((char*)unit + UNIT_X) > -9999 && *(int*)((char*)unit + UNIT_Y) > -9999; }

	// A unit of `viewer` with DEVCE_STEALTH_DETECT = N within N tiles of the stealthed unit.
	static bool Detected(int viewer, void* unit) {
		void* player = EditPlayer(viewer);
		if (player == nullptr) return false;
		void* units = *(void**)((char*)player + PLAYER_UNITS);
		if (units == nullptr) return false;
		void* map = EditMap();
		if (map == nullptr) return false;
		const int x = *(int*)((char*)unit + UNIT_X), y = *(int*)((char*)unit + UNIT_Y);
		for (void** node = *(void***)((char*)units + UNITS_LIST); node != nullptr; node = (void**)node[2]) {
			void* d = node[0];
			if (d == nullptr || d == gRemoving || !OnMap(d) || ((const char*)d)[UNIT_DYING] != 0) continue;
			const int range = UnitProperty(d, gDetectKey);
			if (range < 1) continue;
			if (PlotDistance(map, *(int*)((char*)d + UNIT_X), *(int*)((char*)d + UNIT_Y), x, y) <= range) return true;
		}
		return false;
	}

	// True when `viewer` must not see this unit: truly stealthed (hidden + property), not the viewer's own, not revealed
	// by the game (ranged attack), not detected by the viewer.
	// Without CAPABILITY_DEVCE_UNIT_STEALTH nothing is truly stealthed or detected: every hook then gives the game's own answer.
	static bool StealthedFrom(int viewer, void* unit) {
		if (!Features::On(Features::UnitStealth)) return false;
		if (unit == nullptr || viewer < 0 || viewer >= 64 || Owner(unit) == viewer) return false;
		for (void* c : gInCombat) if (c == unit) return false;   // fighting: seen like any hidden unit, for the combat only
		const char* u = (const char*)unit;
		if (u[UNIT_HIDDEN] == 0 || u[UNIT_REVEALED] != 0) return false;
		if (UnitProperty(unit, gStealthKey) < 1) return false;
		return !Detected(viewer, unit);
	}

	static bool IsTrueStealth(void* unit);

	// Zone of control test for a stealthed formation: an enemy unit next to the plot counts only when its owner has
	// detected the formation (every unit of it stealthed from that owner = the formation is hidden from it).
	static bool HiddenFromZocOf(int enemy) {
		for (int i = 0; i < gZocCount; i++) if (!StealthedFrom(enemy, gZocUnits[i])) return false;
		return true;
	}

	static bool __fastcall Hook_IsVisibleUnit(void* vis, void* unit) {
		const bool r = orig_IsVisibleUnit(vis, unit);
		if (!r || vis == nullptr) return r;
		const int viewer = *(int*)((char*)vis + VIS_PLAYER);
		if (StealthedFrom(viewer, unit)) return false;
		if (gZocCount > 0 && viewer == gZocOwner && unit != nullptr && Owner(unit) != viewer && HiddenFromZocOf(Owner(unit))) return false;
		return true;
	}

	// While IsSlowedByZOC runs for a formation whose units are all truly stealthed, IsVisible above drops the enemy units that
	// have not detected it. Nested tests keep the outer state.
	struct ZocScope {
		int owner, count; void* units[16];
		explicit ZocScope(void* formation) : owner(gZocOwner), count(gZocCount) {
			memcpy(units, gZocUnits, sizeof(units));
			gZocCount = 0;
			if (formation == nullptr || !Features::On(Features::UnitStealth)) return;
			const char* f = (const char*)formation;
			const int fOwner = *(const int*)(f + FORMATION_OWNER);
			const unsigned n = *(const unsigned*)(f + FORMATION_UNIT_COUNT);
			const uint32_t* ids = *(const uint32_t* const*)(f + FORMATION_UNIT_IDS);
			if (fOwner < 0 || fOwner >= 64 || n == 0 || n > 16 || ids == nullptr) return;
			int k = 0;
			for (unsigned i = 0; i < n; i++) {
				const ComponentID id = { (int16_t)fOwner, 1, ids[i] };
				void* u = GetUnit(&id);
				if (u == nullptr || IsDead(u)) continue;
				if (!IsTrueStealth(u)) return;   // one ordinary unit: the formation is held as usual
				gZocUnits[k++] = u;
			}
			gZocOwner = fOwner;
			gZocCount = k;
		}
		~ZocScope() { gZocOwner = owner; gZocCount = count; memcpy(gZocUnits, units, sizeof(units)); }
	};

	static bool __fastcall Hook_SlowedByZoc(void* formation, const void* from, const void* to, void* p4) {
		ZocScope zoc(formation);
		return orig_SlowedByZoc(formation, from, to, p4);
	}

	static bool __fastcall Hook_SlowedByZocAttr(void* formation, const void* from, const void* to, void* p4, void* attributes) {
		ZocScope zoc(formation);
		return orig_SlowedByZocAttr(formation, from, to, p4, attributes);
	}

	// IsInEnemyZOC: a defensible district at war with the mover holds it. Inside a stealthed formation's test, a district
	// whose owner has not detected the formation is not defensible; every other caller gets the game's answer.
	static bool __fastcall Hook_IsDefensible(void* district) {
		const bool r = orig_IsDefensible(district);
		if (!r || gZocCount == 0 || district == nullptr) return r;
		const int owner = DistrictOwner(district);
		if (owner < 0 || owner == gZocOwner) return r;
		return !HiddenFromZocOf(owner);
	}

	static bool __fastcall Hook_CombatIsUnitVisible(int player, void* unit, unsigned flags) {
		const bool r = orig_CombatIsUnitVisible(player, unit, flags);
		if (!r) return r;
		// 0x100 = ignore visibility: movement and placement use it so hidden units still block. A truly stealthed unit does
		// not block (the mover enters and it is displaced), so it is dropped there too, for the moving player only.
		if ((flags & 0x100) != 0 && gMoveScope == 0) return r;
		return !StealthedFrom(player, unit);
	}

	// IsEnemyAt(unit, plot): MoveTo::Update stops a move before a plot with an enemy (it tests with "ignore visibility").
	static bool __fastcall Hook_IsEnemyAt(void* unit, const int* plot) {
		HiddenNationality::UnitScope hidden(unit);
		gMoveScope++;
		const bool r = orig_IsEnemyAt(unit, plot);
		gMoveScope--;
		return r;
	}

	// GetFriendlyUnitsOfTypeCount(unit, plotUnits, bool): units on a plot that use up the mover's stacking slot, which counts
	// every unit not at war with it (other players' too). An undetected stealthed unit is left out of the list.
	static unsigned __fastcall Hook_FriendlyCount(void* unit, const void* units, bool flag) {
		HiddenNationality::UnitScope hidden(unit);
		if (unit == nullptr || units == nullptr) return orig_FriendlyCount(unit, units, flag);
		const ComponentID* entries = *(const ComponentID* const*)((const char*)units + VECTOR_DATA);
		const unsigned count = *(const unsigned*)((const char*)units + VECTOR_COUNT);
		if (count == 0 || count > 64) return orig_FriendlyCount(unit, units, flag);
		const int owner = Owner(unit);
		ComponentID kept[64]; unsigned n = 0;
		for (unsigned i = 0; i < count; i++) {
			void* u = entries[i].owner != owner ? GetUnit(&entries[i]) : nullptr;
			if (u != nullptr && StealthedFrom(owner, u)) continue;
			kept[n++] = entries[i];
		}
		if (n == count) return orig_FriendlyCount(unit, units, flag);
		alignas(16) uint8_t list[0x70] = {};   // ComponentIDFixedVector as the function reads it: data +0x50, count +0x60
		*(const ComponentID**)(list + VECTOR_DATA) = kept;
		*(unsigned*)(list + VECTOR_COUNT) = n;
		return orig_FriendlyCount(unit, list, flag);
	}

	// GetBestDefender(plot, ownerFilter, attackingPlayer, attackingUnit, flags): the defender of a plot for an attack or a move
	// (MoveTo, IsValidLocation, AttackInto, AI tactics and targets). It asks IsUnitVisible(attackingPlayer, ...).
	static void* __fastcall Hook_BestDefender(const int* plot, int ownerFilter, int attackingPlayer, void* attackingUnit, unsigned flags) {
		HiddenNationality::UnitScope hidden(attackingUnit);
		gMoveScope++;
		void* r = orig_BestDefender(plot, ownerFilter, attackingPlayer, attackingUnit, flags);
		gMoveScope--;
		HiddenNationality::NoteDefender(r);
		return r;
	}

	// The overload without an attacker (only Lua callers: CombatManager.GetBestDefender, SimulateAttackInto,
	// IsAttackChangeWarState) does no visibility test for units: hide stealthed units from the local player, else moving
	// next to one asks to declare war.
	static void* __fastcall Hook_BestDefenderUi(const int* plot, int ownerFilter, void* district, unsigned flags) {
		void* r = orig_BestDefenderUi(plot, ownerFilter, district, flags);
		if (r != nullptr && StealthedFrom(GetLocalPlayer(), r)) return nullptr;
		HiddenNationality::NoteDefender(r);
		return r;
	}

	static unsigned __fastcall Hook_GetVisibleOpposing(int player, void* units, void* out) {
		unsigned n = orig_GetVisibleOpposing(player, units, out);
		if (n == 0 || out == nullptr) return n;
		void** data = *(void***)((char*)out + VECTOR_DATA);
		unsigned kept = 0;
		for (unsigned i = 0; i < n; i++) if (!StealthedFrom(player, data[i])) data[kept++] = data[i];
		*(unsigned*)((char*)out + VECTOR_COUNT) = kept;
		return kept;
	}

	// ---- keeping the local player's screen right -----------------------------------------------------------------------
	// The UI redraws a hidden unit only when the engine's stealth layer of its plot changes. Detection by our property does
	// not touch that layer, so when one of the local player's detectors moves, the stealthed units around its old and new
	// plots are compared before and after, and the engine's "unit visibility changed" event is sent for each that changed.
	struct Watched { void* unit; int before; };

	template <typename F> static void ForEachOtherUnit(int local, F f) {
		void* mgr = PlayerManager();
		if (mgr == nullptr) return;
		const int* begin = *(const int* const*)((char*)mgr + PLAYER_LIST);
		const int* end = *(const int* const*)((char*)mgr + PLAYER_LIST + 8);
		for (const int* p = begin; p != nullptr && p < end; ++p) {
			if (*p == local || *p < 0) continue;
			void* player = EditPlayer(*p);
			if (player == nullptr) continue;
			void* units = *(void**)((char*)player + PLAYER_UNITS);
			if (units == nullptr) continue;
			for (void** node = *(void***)((char*)units + UNITS_LIST); node != nullptr; node = (void**)node[2])
				if (node[0] != nullptr) f(node[0]);
		}
	}

	// ---- displacement -------------------------------------------------------------------------------------------------
	// A unit entered a plot where a truly stealthed unit of another player stands that its owner had not detected: the
	// stealthed unit (with its formation) moves to the nearest valid plot, as Player::Diplomacy::ExpelFromTile does.
	static void DisplaceStealthed(void* mover) {
		const int moverOwner = Owner(mover);
		const int x = *(int*)((char*)mover + UNIT_X), y = *(int*)((char*)mover + UNIT_Y);
		void* map = EditMap();
		if (map == nullptr) return;
		void* container = ((ContainerFn)(*(void***)map)[MAP_UNIT_CONTAINER_SLOT / 8])(map);
		if (container == nullptr) return;
		const char* list = (const char*)GetUnits(container, x, y, 0);
		if (list == nullptr) return;
		ComponentID ids[16]; int n = 0;
		const ComponentID* entries = *(const ComponentID* const*)(list + VECTOR_DATA);
		const unsigned count = *(const unsigned*)(list + VECTOR_COUNT);
		for (unsigned i = 0; i < count && n < 16; i++) if (entries[i].owner != moverOwner) ids[n++] = entries[i];   // copied: the plot changes below
		for (int i = 0; i < n; i++) {
			void* u = GetUnit(&ids[i]);
			if (u == nullptr || IsDead(u) || !StealthedFrom(moverOwner, u)) continue;
			void* formation = *(void**)((char*)u + UNIT_FORMATION);
			if (formation == nullptr) continue;
			int to[2] = { -9999 - 2, -9999 - 2 };
			alignas(16) uint8_t emptyFn[64] = {};   // std::function<...> with no target (its impl pointer at +0x38 is null)
			const int here[2] = { x, y };
			if (IsValidLocation(formation, here, 0x10, to, 0x7fffffff, emptyFn) != 2) {
				DevBridge::Log("[UnitStealth] no plot to displace unit %d of player %d at (%d,%d) to", ids[i].id, ids[i].owner, x, y);
				continue;
			}
			gDisplacing++;
			SetFormation(formation, to, 1, 0);
			gDisplacing--;
		}
	}

	// The other players' truly stealthed units within `range` of (x1, y1) or (x2, y2) (an off-map coordinate = no such plot),
	// with the local player's revealed state of each now. At most 64.
	static int CollectWatched(int local, int range, int x1, int y1, int x2, int y2, void* map, void* vis, Watched* watched) {
		int n = 0;
		ForEachOtherUnit(local, [&](void* u) {
			if (n >= 64 || !OnMap(u) || ((const char*)u)[UNIT_HIDDEN] == 0 || UnitProperty(u, gStealthKey) < 1) return;
			const int ux = *(int*)((char*)u + UNIT_X), uy = *(int*)((char*)u + UNIT_Y);
			const bool near1 = x1 > -9999 && y1 > -9999 && PlotDistance(map, x1, y1, ux, uy) <= range;
			const bool near2 = x2 > -9999 && y2 > -9999 && PlotDistance(map, x2, y2, ux, uy) <= range;
			if (near1 || near2) watched[n++] = { u, RevealedState(vis, u) };
		});
		return n;
	}

	// Send the engine's "unit visibility changed" event with each watched unit's state now (only the changed ones, or all).
	static void SendRevealed(const Watched* watched, int n, void* vis, bool all) {
		for (int i = 0; i < n; i++) {
			const int after = RevealedState(vis, watched[i].unit);
			if (!all && after == watched[i].before) continue;
			const ComponentID id = { (int16_t)Owner(watched[i].unit), 1, *(uint32_t*)((char*)watched[i].unit + UNIT_ID) };
			EventSend(UNIT_VISIBILITY_CHANGED_EVENT, &id, after);
		}
	}

	// The local player's detection range of this unit (0 = not a local-player detector, or the feature is off).
	static int LocalDetectorRange(void* unit, int* local) {
		*local = unit != nullptr ? GetLocalPlayer() : -1;
		return (*local >= 0 && Owner(unit) == *local && Features::On(Features::UnitStealth)) ? UnitProperty(unit, gDetectKey) : 0;
	}

	static int PlacementSetWithRefresh(void* unit, const int* plot, unsigned flags, unsigned flags2) {
		int local = -1;
		const int range = LocalDetectorRange(unit, &local);
		if (range < 1 || plot == nullptr) return orig_PlacementSet(unit, plot, flags, flags2);
		void* map = EditMap();
		void* vis = GetLocalVisibility();
		if (map == nullptr || vis == nullptr) return orig_PlacementSet(unit, plot, flags, flags2);
		Watched watched[64];
		const int n = CollectWatched(local, range, *(int*)((char*)unit + UNIT_X), *(int*)((char*)unit + UNIT_Y), plot[0], plot[1], map, vis, watched);
		const int r = orig_PlacementSet(unit, plot, flags, flags2);
		SendRevealed(watched, n, vis, false);
		return r;
	}

	// A local-player detector is removed (killed in combat, deleted, Lua Kill: all reach DestroyUnit, directly or after the
	// delayed death). The stealthed units around it get their state sent again afterwards, changed or not: with a delayed
	// death the detector stopped counting before this call (Detected skips dying units), while the map still shows them.
	static void __fastcall Hook_DestroyUnit(void* manager, void* unit, bool flag, int value) {
		int local = -1;
		const int range = (unit != nullptr && OnMap(unit)) ? LocalDetectorRange(unit, &local) : 0;
		void* map = range >= 1 ? EditMap() : nullptr;
		void* vis = range >= 1 ? GetLocalVisibility() : nullptr;
		if (map == nullptr || vis == nullptr) { orig_DestroyUnit(manager, unit, flag, value); return; }
		Watched watched[64];
		const int n = CollectWatched(local, range, *(int*)((char*)unit + UNIT_X), *(int*)((char*)unit + UNIT_Y), -10000, -10000, map, vis, watched);
		void* previous = gRemoving;
		gRemoving = unit;   // still in its owner's list during the call: not a detector any more
		orig_DestroyUnit(manager, unit, flag, value);
		SendRevealed(watched, n, vis, true);
		gRemoving = previous;
	}

	// Every unit placement: refresh the local player's view when a detector moved, then displace stealthed units it walked onto.
	static int __fastcall Hook_PlacementSet(void* unit, const int* plot, unsigned flags, unsigned flags2) {
		const int r0 = PlacementSetWithRefresh(unit, plot, flags, flags2);
		if (unit != nullptr && gDisplacing == 0 && OnMap(unit)) DisplaceStealthed(unit);
		return r0;
	}

	// ---- combat: seen for the fight only ------------------------------------------------------------------------------------
	// During ResolveCombat a truly stealthed attacker / defender is visible like any other unit (the game shows the combatants
	// to the local player at its start). Afterwards its revealed flag (set by a ranged attack) is cleared and the local
	// player's screen gets its real state again, so it disappears unless detected.
	static bool IsTrueStealth(void* unit) {
		return Features::On(Features::UnitStealth) && unit != nullptr && ((const char*)unit)[UNIT_HIDDEN] != 0 && UnitProperty(unit, gStealthKey) >= 1;
	}

	static void __fastcall Hook_ResolveCombat(void* results) {
		if (results == nullptr) { orig_ResolveCombat(results); return; }
		void** units = (void**)results;
		ComponentID ids[3]; bool watch[3] = {};
		for (int i = 0; i < 3; i++) {
			gInCombat[i] = nullptr;
			if (!IsTrueStealth(units[i])) continue;
			watch[i] = true;
			ids[i] = { (int16_t)Owner(units[i]), 1, *(uint32_t*)((char*)units[i] + UNIT_ID) };
			gInCombat[i] = units[i];
		}
		{
			HiddenNationality::UnitScope hidden(units[0], units[1], units[2]);   // war questions during the fight
			orig_ResolveCombat(results);
		}
		for (void*& c : gInCombat) c = nullptr;
		void* vis = GetLocalVisibility();
		for (int i = 0; i < 3; i++) {
			if (!watch[i]) continue;
			void* u = GetUnit(&ids[i]);   // looked up again: the combat may have killed it
			if (u == nullptr || IsDead(u)) continue;
			if (((const char*)u)[UNIT_REVEALED] != 0) {
				const uint8_t no = 0;
				SetBool((char*)u + UNIT_REVEALED_VAR, &no, 0);
			}
			if (vis != nullptr) EventSend(UNIT_VISIBILITY_CHANGED_EVENT, &ids[i], RevealedState(vis, u));
		}
	}

	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	bool Installed() { return gInstalled; }

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[UnitStealth]", "true stealth not available")) return;
		EditPlayer = (EditPlayerFn)(b + EDIT_PLAYER_OFFSET);
		EditMap = (EditMapFn)(b + EDIT_MAP_OFFSET);
		PlotDistance = (PlotDistanceFn)(b + PLOT_DISTANCE_OFFSET);
		GetLocalPlayer = (GetLocalPlayerFn)(b + GET_LOCAL_PLAYER_OFFSET);
		GetLocalVisibility = (GetLocalVisibilityFn)(b + GET_LOCAL_VISIBILITY_OFFSET);
		RevealedState = (RevealedStateFn)(b + REVEALED_STATE_OFFSET);
		PlayerManager = (PlayerManagerFn)(b + PLAYER_MANAGER_OFFSET);
		EventSend = (EventSendFn)(b + EVENT_SEND_OFFSET);
		GetUnit = (GetUnitFn)(b + GET_UNIT_OFFSET);
		IsDead = (IsDeadFn)(b + IS_DEAD_OFFSET);
		SetBool = (SetBoolFn)(b + SET_BOOL_OFFSET);
		GetUnits = (GetUnitsFn)(b + GET_UNITS_OFFSET);
		IsValidLocation = (IsValidLocationFn)(b + IS_VALID_LOCATION_OFFSET);
		SetFormation = (SetFormationFn)(b + SET_FORMATION_OFFSET);
		DistrictOwner = (DistrictOwnerFn)(b + DISTRICT_OWNER_OFFSET);
		gStealthKey = MakeHash(STEALTH_PROPERTY);
		gDetectKey = MakeHash(DETECT_PROPERTY);
		gOk = true;
		const bool ok = Hook(IS_VISIBLE_UNIT_OFFSET, (void*)&Hook_IsVisibleUnit, &orig_IsVisibleUnit)
			&& Hook(COMBAT_IS_UNIT_VISIBLE_OFFSET, (void*)&Hook_CombatIsUnitVisible, &orig_CombatIsUnitVisible)
			&& Hook(GET_VISIBLE_OPPOSING_OFFSET, (void*)&Hook_GetVisibleOpposing, &orig_GetVisibleOpposing)
			&& Hook(PLACEMENT_SET_OFFSET, (void*)&Hook_PlacementSet, &orig_PlacementSet)
			&& Hook(RESOLVE_COMBAT_OFFSET, (void*)&Hook_ResolveCombat, &orig_ResolveCombat)
			&& Hook(BEST_DEFENDER_OFFSET, (void*)&Hook_BestDefender, &orig_BestDefender)
			&& Hook(BEST_DEFENDER_UI_OFFSET, (void*)&Hook_BestDefenderUi, &orig_BestDefenderUi)
			&& Hook(IS_ENEMY_AT_OFFSET, (void*)&Hook_IsEnemyAt, &orig_IsEnemyAt)
			&& Hook(FRIENDLY_COUNT_OFFSET, (void*)&Hook_FriendlyCount, &orig_FriendlyCount)
			&& Hook(SLOWED_BY_ZOC_OFFSET, (void*)&Hook_SlowedByZoc, &orig_SlowedByZoc)
			&& Hook(SLOWED_BY_ZOC_ATTR_OFFSET, (void*)&Hook_SlowedByZocAttr, &orig_SlowedByZocAttr)
			&& Hook(IS_DEFENSIBLE_OFFSET, (void*)&Hook_IsDefensible, &orig_IsDefensible)
			&& Hook(DESTROY_UNIT_OFFSET, (void*)&Hook_DestroyUnit, &orig_DestroyUnit);
		gInstalled = ok;
		DevBridge::Log("[UnitStealth] hooks %s (%s, %s)", ok ? "installed" : "FAILED", STEALTH_PROPERTY, DETECT_PROPERTY);
	}
}
