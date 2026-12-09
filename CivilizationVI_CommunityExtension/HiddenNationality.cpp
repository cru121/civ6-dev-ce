// SPDX-License-Identifier: AGPL-3.0-only
// Licensed under the GNU Affero General Public License v3.0 (see LICENSE.txt).
#include "HiddenNationality.h"
#include "UnitStealth.h"
#include "Features.h"
#include "HavokScript.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>

namespace HiddenNationality {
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
	// Executable memory within +-2 GB of target (for rel32 jumps into stubs), or null.
	static void* AllocNear(uintptr_t target, size_t size) {
		SYSTEM_INFO si; GetSystemInfo(&si);
		const uintptr_t gran = si.dwAllocationGranularity;
		for (uintptr_t off = gran; off < 0x70000000; off += gran) {
			for (int dir = 0; dir < 2; dir++) {
				const uintptr_t cand = dir == 0 ? (target & ~(gran - 1)) - off : (target & ~(gran - 1)) + off;
				if (dir == 0 && cand > target) continue;
				if (cand < 0x10000) continue;
				void* p = VirtualAlloc((void*)cand, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
				if (p == nullptr) continue;
				const intptr_t dist = (intptr_t)(uintptr_t)p - (intptr_t)target;
				if (dist > 0x7FF00000 || dist < -0x7FF00000) { VirtualFree(p, 0, MEM_RELEASE); continue; }
				return p;
			}
		}
		return nullptr;
	}

	typedef bool(__fastcall* IsAtWarFn)(void* diplomacy, int other);
	typedef bool(__fastcall* PlayerIsAtWarFn)(void* player, int other);
	typedef void* (__fastcall* EditPlayerFn)(int player);
	typedef void* (__fastcall* UnitsFindFn)(void* units, uint32_t id);
	struct ComponentID { int16_t owner; int16_t kind; uint32_t id; };   // kind 1 = unit
	typedef void* (__fastcall* GetUnitFn)(const ComponentID* id);
	typedef bool(__fastcall* GeneratePathFn)(void* formation, const int* plot, unsigned flags, uintptr_t b, int* turns);
	typedef bool(__fastcall* GeneratePathToFn)(void* out, void* formation, const int* plot, unsigned flags, uintptr_t b, int* turns);
	typedef int(__fastcall* FormationMoveToFn)(void* formation, uint64_t plot, unsigned flags);
	typedef int(__fastcall* ValidLocationFn)(void* unit, const int* plot, unsigned flags, int* out, int range, void* fn);
	typedef bool(__fastcall* CanAttackFn)(void* rules, void* a, void* b, unsigned type);
	typedef bool(__fastcall* CanCaptureFn)(void* rules, void* unit);
	typedef void* (__fastcall* GetGarrisonFn)(void* district);
	typedef bool(__fastcall* HasGarrisonFn)(void* district);
	typedef int(__cdecl* LuaFn)(hks::lua_State* L);
	typedef void* (__fastcall* LuaGetUnitFn)(hks::lua_State* L, int index);
	typedef uintptr_t(__fastcall* UnitOpFn)(void* self, void* unit, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8);
	// fallbacks when UnitStealth has not hooked these shared functions
	typedef void* (__fastcall* BestDefenderFn)(const int* plot, int ownerFilter, int attackingPlayer, void* attackingUnit, unsigned flags);
	typedef void* (__fastcall* BestDefenderUiFn)(const int* plot, int ownerFilter, void* district, unsigned flags);
	typedef bool(__fastcall* IsEnemyAtFn)(void* unit, const int* plot);
	typedef unsigned(__fastcall* FriendlyCountFn)(void* unit, const void* units, bool flag);
	typedef void(__fastcall* ResolveCombatFn)(void* results);

	static IsAtWarFn orig_IsAtWar;
	static PlayerIsAtWarFn PlayerIsAtWar;   // the game's entry (jumps into the hooked IsAtWarWith)
	static IsAtWarFn DiplomacyIsAtWar;      // the game's entry of the hooked function itself
	static EditPlayerFn EditPlayer;
	static UnitsFindFn UnitsFind;
	static GetUnitFn GetUnit;
	static LuaGetUnitFn LuaGetUnit;
	static GeneratePathFn orig_GeneratePath;
	static GeneratePathToFn orig_GeneratePathTo;
	static FormationMoveToFn orig_FormationMoveTo;
	static ValidLocationFn orig_ValidLocation;
	static CanAttackFn orig_CanAttackUnitUnit, orig_CanAttackDistrictUnit, orig_CanAttackUnitDistrict;
	static CanCaptureFn orig_CanCapture;
	typedef bool(__fastcall* ExpelCheckFn)(uintptr_t tag, const int* lambda, void* const* plot, void* const* unit, void* const* def);
	static ExpelCheckFn orig_ExpelCheck;
	static GetGarrisonFn orig_GetGarrison;
	static HasGarrisonFn orig_HasGarrison;
	static LuaFn orig_AttackChangeWar;
	static BestDefenderFn orig_BestDefender;
	static BestDefenderUiFn orig_BestDefenderUi;
	static IsEnemyAtFn orig_IsEnemyAt;
	static FriendlyCountFn orig_FriendlyCount;
	static ResolveCombatFn orig_ResolveCombat;
	static uint32_t gKey = 0;
	static bool gOk = false;

	// Owners of the hidden-nationality units the current war question is about (per thread, nested scopes).
	static thread_local int gActing[16];
	static thread_local int gActingCount = 0;
	// Inside IsAttackChangeWarState: the defender GetBestDefender picked.
	static thread_local bool gCaptureDefender = false;
	static thread_local const void* gDefender = nullptr;

	static const Check kChecks[] = {
		{ "Player::Diplomacy::IsAtWarWith", IS_AT_WAR_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x63, 0xfa, 0x48, 0x8b, 0xd9 }, 16 },
		{ "IsAtWarWith: player +0x90, id +0xd8", 0x2a7ff1, { 0x48, 0x8b, 0x83, 0x90, 0x00, 0x00, 0x00, 0x8b, 0x98, 0xd8, 0x00, 0x00, 0x00 }, 13 },
		{ "Player::Instance::IsAtWarWith", PLAYER_IS_AT_WAR_OFFSET, { 0x48, 0x8b, 0x89, 0xe0, 0x06, 0x00, 0x00, 0xe9, 0x14, 0xe8, 0xfa, 0xff }, 12 },
		{ "Formation::Movement::GeneratePath", GENERATE_PATH_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57 }, 16 },
		{ "Formation::Movement::GeneratePath(out)", GENERATE_PATH_TO_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57 }, 16 },
		{ "Formation::Movement::MoveTo", FORMATION_MOVE_TO_OFFSET, { 0x44, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x53, 0x41, 0x55, 0x41, 0x56 }, 16 },
		{ "Unit::Placement::IsValidLocation(unit)", UNIT_VALID_LOCATION_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x44, 0x89, 0x44, 0x24, 0x18, 0x48 }, 16 },
		{ "Rules::Combat::CanAttackTarget(unit, unit)", CAN_ATTACK_UNIT_UNIT_OFFSET, { 0x48, 0x89, 0x6c, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56, 0x48, 0x83, 0xec, 0x20, 0x41, 0x8b, 0xe9 }, 16 },
		{ "Rules::Combat::CanAttackTarget(district, unit)", CAN_ATTACK_DISTRICT_UNIT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57 }, 16 },
		{ "Rules::Combat::CanAttackTarget(unit, district)", CAN_ATTACK_UNIT_DISTRICT_OFFSET, { 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7c, 0x24, 0x20, 0x41 }, 16 },
		{ "ExpelFromTerritory plot check", EXPEL_TERRITORY_CHECK_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48 }, 16 },
		{ "ExpelFromTerritory plot check: owner test", EXPEL_TERRITORY_CHECK_OFFSET + 0x26, { 0x0f, 0xbe, 0x48, 0x1c, 0x3b, 0x0f, 0x75, 0x38, 0x48, 0x85, 0xdb }, 11 },
		{ "Rules::Combat::CanCapture", CAN_CAPTURE_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xfa, 0x33, 0xd2, 0x48 }, 16 },
		{ "District::Instance::GetGarrisonedUnit", GET_GARRISON_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x80, 0xb9, 0xf8, 0x03, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xd9 }, 16 },
		{ "District::Instance::HasGarrisonedUnit", HAS_GARRISON_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x80, 0xb9, 0xf8, 0x03, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xd9 }, 16 },
		{ "CombatManager.IsAttackChangeWarState", ATTACK_CHANGE_WAR_OFFSET, { 0x48, 0x8b, 0xc4, 0x48, 0x89, 0x48, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41 }, 16 },
		{ "Lua::Utility::GetUnitInstance", LUA_GET_UNIT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x4c, 0x8d, 0x05 }, 13 },
		{ "Player::Units::Find", UNITS_FIND_OFFSET, { 0x83, 0xfa, 0xff, 0x74, 0x3d, 0x4c, 0x8b, 0x91, 0x98, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x81, 0xa0 }, 16 },
		{ "Globals::EditPlayer", EDIT_PLAYER_OFFSET, { 0x8b, 0xd1, 0x48, 0x8b, 0x0d }, 5 },
		{ "Unit::CManager::GetUnit", GET_UNIT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x0f, 0xb7, 0x01, 0x48, 0x8b, 0xd9 }, 16 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		{ "Pillage::CanStart", PILLAGE_CAN_START_OFFSET, { 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48, 0x81, 0xec, 0xa0, 0x00, 0x00, 0x00, 0x49, 0x8b, 0xf9 }, 16 },
		{ "XP2::Pillage::CanStart", PILLAGE_XP2_CAN_START_OFFSET, { 0x40, 0x55, 0x57, 0x41, 0x56, 0x48, 0x8d, 0x6c, 0x24, 0xc9, 0x48, 0x81, 0xec, 0xd0, 0x00, 0x00 }, 16 },
		{ "PillageRoute::CanStart", PILLAGE_ROUTE_CAN_START_OFFSET, { 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x20, 0x49, 0x8b, 0xf1, 0x48, 0x8b, 0xfa }, 16 },
		{ "XP2::PlunderTradeRoute::CanStart", PLUNDER_XP2_CAN_START_OFFSET, { 0x40, 0x53, 0x56, 0x48, 0x81, 0xec, 0xc8, 0x00, 0x00, 0x00, 0x80, 0xba, 0xe8, 0x02, 0x00, 0x00 }, 16 },
		{ "XP2::PlunderTradeRoute::Start", PLUNDER_XP2_START_OFFSET, { 0x4c, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x53, 0x55, 0x57, 0x41, 0x56, 0x48 }, 16 },
		// layout: unit properties (AdjustUnitProperty::Apply), formation owner / unit ids / count (Placement::IsValidLocation(formation))
		{ "AdjustUnitProperty::Apply: unit +0x1e0", 0x8d9d1d, { 0x48, 0x8d, 0x8a, 0xe0, 0x01, 0x00, 0x00 }, 7 },
		{ "IsValidLocation(formation): owner +0xd8", 0x3b0766, { 0x8b, 0x89, 0xd8, 0x00, 0x00, 0x00 }, 6 },
		{ "IsValidLocation(formation): count +0x268", 0x3b0771, { 0x45, 0x8b, 0xbe, 0x68, 0x02, 0x00, 0x00 }, 7 },
		{ "IsValidLocation(formation): ids +0x258, units +0x6c8", 0x3b07a9, { 0x49, 0x8b, 0x86, 0x58, 0x02, 0x00, 0x00, 0x8b, 0x14, 0x06, 0xeb, 0x03, 0x83, 0xca, 0xff, 0x49 }, 16 },
	};

	// ---- which units are hidden ----------------------------------------------------------------------------------------

	// The owner of a hidden-nationality unit, else -1. Without CAPABILITY_DEVCE_HIDDEN_NATIONALITY no unit is hidden, so every
	// hook and call-site stub gives the game's own answer.
	static int HiddenOwner(const void* unit) {
		if (unit == nullptr || !gOk || !Features::On(Features::HiddenNationality)) return -1;
		const int owner = *(const int*)((const char*)unit + UNIT_OWNER);
		if (owner < 0 || owner >= 64) return -1;
		return UnitProperty(unit, gKey) >= 1 ? owner : -1;
	}

	static int HiddenOwnerById(const ComponentID* id) {
		if (id == nullptr || id->kind != 1 || id->owner < 0) return -1;
		return HiddenOwner(GetUnit(id));
	}

	// A formation moves as hidden only when every unit in it is (an escorted normal civilian keeps the escort honest).
	static int FormationHiddenOwner(const void* formation) {
		if (formation == nullptr || !gOk) return -1;
		const char* f = (const char*)formation;
		const int owner = *(const int*)(f + FORMATION_OWNER);
		const unsigned n = *(const unsigned*)(f + FORMATION_UNIT_COUNT);
		const uint32_t* ids = *(const uint32_t* const*)(f + FORMATION_UNIT_IDS);
		if (owner < 0 || owner >= 64 || n == 0 || n > 16 || ids == nullptr) return -1;
		void* player = EditPlayer(owner);
		if (player == nullptr) return -1;
		void* units = *(void**)((char*)player + PLAYER_UNITS);
		if (units == nullptr) return -1;
		for (unsigned i = 0; i < n; i++) {
			void* u = UnitsFind(units, ids[i]);
			if (u == nullptr || HiddenOwner(u) != owner) return -1;
		}
		return owner;
	}

	static bool Push(int owner) {
		if (owner < 0 || gActingCount >= 16) return false;
		gActing[gActingCount++] = owner;
		return true;
	}

	struct OwnerScope {
		bool pushed;
		explicit OwnerScope(int owner) : pushed(Push(owner)) {}
		~OwnerScope() { if (pushed) gActingCount--; }
	};

	UnitScope::UnitScope(const void* a, const void* b, const void* c) {
		if (!gOk) return;
		pushed_ += Push(HiddenOwner(a)) ? 1 : 0;
		pushed_ += Push(HiddenOwner(b)) ? 1 : 0;
		pushed_ += Push(HiddenOwner(c)) ? 1 : 0;
	}
	UnitScope::~UnitScope() { gActingCount -= pushed_; }

	void NoteDefender(const void* unit) { if (gCaptureDefender && unit != nullptr) gDefender = unit; }
	bool Ready() { return gOk; }

	// ---- the war question ------------------------------------------------------------------------------------------------
	static bool Forced(int self, int other) {
		if (self == other || self < 0 || other < 0) return false;
		for (int i = 0; i < gActingCount; i++) if (gActing[i] == self || gActing[i] == other) return true;
		return false;
	}

	static bool __fastcall Hook_IsAtWar(void* diplomacy, int other) {
		const bool r = orig_IsAtWar(diplomacy, other);
		if (r || gActingCount == 0 || diplomacy == nullptr) return r;
		const char* player = *(const char* const*)((const char*)diplomacy + DIPLOMACY_PLAYER);
		if (player == nullptr) return r;
		return Forced(*(const int*)(player + PLAYER_ID), other);
	}

	// Redirected call sites: the stub put the loop's unit (or its ComponentID) in the 3rd argument register.
	static bool __fastcall Site_PlayerUnit(void* player, int other, const void* unit) {
		OwnerScope s(HiddenOwner(unit));
		return PlayerIsAtWar(player, other);
	}
	static bool __fastcall Site_PlayerId(void* player, int other, const ComponentID* id) {
		OwnerScope s(HiddenOwnerById(id));
		return PlayerIsAtWar(player, other);
	}
	static bool __fastcall Site_DiplomacyUnit(void* diplomacy, int other, const void* unit) {
		OwnerScope s(HiddenOwner(unit));
		return DiplomacyIsAtWar(diplomacy, other);
	}
	static bool __fastcall Site_DiplomacyId(void* diplomacy, int other, const ComponentID* id) {
		OwnerScope s(HiddenOwnerById(id));
		return DiplomacyIsAtWar(diplomacy, other);
	}

	// ---- scopes: the moving / attacking unit ------------------------------------------------------------------------------
	static bool __fastcall Hook_GeneratePath(void* formation, const int* plot, unsigned flags, uintptr_t b, int* turns) {
		OwnerScope s(FormationHiddenOwner(formation));
		return orig_GeneratePath(formation, plot, flags, b, turns);
	}
	static bool __fastcall Hook_GeneratePathTo(void* out, void* formation, const int* plot, unsigned flags, uintptr_t b, int* turns) {
		OwnerScope s(FormationHiddenOwner(formation));
		return orig_GeneratePathTo(out, formation, plot, flags, b, turns);
	}
	static int __fastcall Hook_FormationMoveTo(void* formation, uint64_t plot, unsigned flags) {
		OwnerScope s(FormationHiddenOwner(formation));
		return orig_FormationMoveTo(formation, plot, flags);
	}
	// Also decides territory (closed borders) and keeps a hidden unit from being expelled when borders close.
	static int __fastcall Hook_ValidLocation(void* unit, const int* plot, unsigned flags, int* out, int range, void* fn) {
		OwnerScope s(HiddenOwner(unit));
		return orig_ValidLocation(unit, plot, flags, out, range, fn);
	}
	static bool __fastcall Hook_CanAttackUnitUnit(void* rules, void* attacker, void* defender, unsigned type) {
		UnitScope s(attacker, defender);
		return orig_CanAttackUnitUnit(rules, attacker, defender, type);
	}
	static bool __fastcall Hook_CanAttackDistrictUnit(void* rules, void* district, void* defender, unsigned type) {
		UnitScope s(defender);
		return orig_CanAttackDistrictUnit(rules, district, defender, type);
	}
	static bool __fastcall Hook_CanAttackUnitDistrict(void* rules, void* attacker, void* district, unsigned type) {
		UnitScope s(attacker);
		return orig_CanAttackUnitDistrict(rules, attacker, district, type);
	}

	template <int I> struct UnitOp {
		static UnitOpFn orig;
		static uintptr_t __fastcall Hook(void* self, void* unit, uintptr_t a3, uintptr_t a4, uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
			UnitScope s(unit);
			return orig(self, unit, a3, a4, a5, a6, a7, a8);
		}
	};
	template <int I> UnitOpFn UnitOp<I>::orig = nullptr;

	// ---- closed borders: no expulsion ----------------------------------------------------------------------------------------
	// Closing borders runs ExpelFromTerritory over the other player's units with a plot check that only looks at plot ownership
	// (no war question), so a hidden-nationality unit is exempt here explicitly. Its only caller is that function's std::function.
	static bool __fastcall Hook_ExpelCheck(uintptr_t tag, const int* lambda, void* const* plot, void* const* unit, void* const* def) {
		if (unit && HiddenOwner(*unit) >= 0) return false;
		return orig_ExpelCheck(tag, lambda, plot, unit, def);
	}

	// ---- balance: no capture, no garrison ----------------------------------------------------------------------------------
	static bool __fastcall Hook_CanCapture(void* rules, void* unit) {
		return orig_CanCapture(rules, unit) && HiddenOwner(unit) < 0;
	}
	static void* __fastcall Hook_GetGarrison(void* district) {
		void* u = orig_GetGarrison(district);
		return HiddenOwner(u) >= 0 ? nullptr : u;
	}
	static bool __fastcall Hook_HasGarrison(void* district) {
		return orig_HasGarrison(district) && Hook_GetGarrison(district) != nullptr;
	}

	// ---- the "declare war?" prompt ---------------------------------------------------------------------------------------------
	// CombatManager.IsAttackChangeWarState(attacker, x, y[, wmd]) returns the players an attack / move would declare war on.
	// An attacker with hidden nationality, or a defender with it, declares war on no one.
	static int __cdecl Hook_AttackChangeWar(hks::lua_State* L) {
		const void* attacker = LuaGetUnit(L, 1);
		gCaptureDefender = true;
		gDefender = nullptr;
		const int r = orig_AttackChangeWar(L);
		gCaptureDefender = false;
		const bool hidden = HiddenOwner(attacker) >= 0 || HiddenOwner(gDefender) >= 0;
		gDefender = nullptr;
		if (hidden && r == 1 && hks::pop != nullptr && hks::createtable != nullptr) {
			hks::pop(L, 1);
			hks::createtable(L, 0, 0);
		}
		return r;
	}

	// ---- fallbacks for shared hooks (normally UnitStealth's, which open the same scopes) -------------------------------------
	static void* __fastcall Hook_BestDefender(const int* plot, int ownerFilter, int attackingPlayer, void* attackingUnit, unsigned flags) {
		UnitScope s(attackingUnit);
		void* r = orig_BestDefender(plot, ownerFilter, attackingPlayer, attackingUnit, flags);
		NoteDefender(r);
		return r;
	}
	static void* __fastcall Hook_BestDefenderUi(const int* plot, int ownerFilter, void* district, unsigned flags) {
		void* r = orig_BestDefenderUi(plot, ownerFilter, district, flags);
		NoteDefender(r);
		return r;
	}
	static bool __fastcall Hook_IsEnemyAt(void* unit, const int* plot) {
		UnitScope s(unit);
		return orig_IsEnemyAt(unit, plot);
	}
	static unsigned __fastcall Hook_FriendlyCount(void* unit, const void* units, bool flag) {
		UnitScope s(unit);
		return orig_FriendlyCount(unit, units, flag);
	}
	static void __fastcall Hook_ResolveCombat(void* results) {
		void** u = (void**)results;
		UnitScope s(u ? u[0] : nullptr, u ? u[1] : nullptr, u ? u[2] : nullptr);
		orig_ResolveCombat(results);
	}

	// ---- call-site redirects ---------------------------------------------------------------------------------------------------
	enum Callee { CALLEE_PLAYER, CALLEE_DIPLOMACY };
	enum ArgKind { ARG_UNIT, ARG_COMPONENT_ID };
	enum Source { REG_RBX, REG_RSI, REG_RAX, REG_R15, REG_R14_PLUS_10, REG_RSI_PLUS_10 };
	struct Site { const char* name; uintptr_t rva; Callee callee; ArgKind kind; Source source; uint8_t before[8]; };
	// Each is `call IsAtWarWith(occupant owner side, other side)` inside a loop over a plot's units; `source` holds the unit of
	// the current step at the call (checked against the 8 bytes before the call and the call target).
	static const Site kSites[] = {
		{ "GetBestDefender", 0x159339, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0xbb, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd5 } },
		{ "GetBestDefender(district)", 0x159533, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0xb9, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd6 } },
		{ "IsEnemyAt", 0x15a3c6, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0xab, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd6 } },
		{ "IsEnemyOrZOC", 0x15a5f2, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0xa9, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd6 } },
		{ "RangedAttackInto", 0x15af22, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0x9f, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd6 } },
		{ "TestRangedAttackInto", 0x161ef6, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0x30, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd6 } },
		{ "ResolveMeleeUnitVsUnitCombat", 0x15f28c, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0x5c, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd7 } },
		{ "TryForcedRetreat", 0x162c5f, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0x22, 0xee, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd7 } },
		{ "Formation::Movement::MoveTo", 0x1a9023, CALLEE_PLAYER, ARG_UNIT, REG_RSI, { 0xbe, 0xe9, 0xff, 0x48, 0x8b, 0xc8, 0x8b, 0xd7 } },
		{ "IsOccupiedByEnemy", 0x37886f, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0x93, 0x28, 0x01, 0x00, 0x00, 0x48, 0x8b, 0xce } },
		{ "Alert::IsEnemyVisible", 0x6650aa, CALLEE_PLAYER, ARG_UNIT, REG_RBX, { 0x01, 0x00, 0x00, 0x74, 0x0c, 0x49, 0x8b, 0xcc } },
		{ "HasEnemyUnit", 0x36d51d, CALLEE_DIPLOMACY, ARG_UNIT, REG_RAX, { 0x8b, 0xcd, 0x8b, 0x90, 0x28, 0x01, 0x00, 0x00 } },
		{ "HasEnemyUnit (2)", 0x36d62c, CALLEE_DIPLOMACY, ARG_UNIT, REG_RBX, { 0x8b, 0xcd, 0x8b, 0x93, 0x28, 0x01, 0x00, 0x00 } },
		{ "GetFriendlyUnitsOfTypeCount", 0x3afc9e, CALLEE_DIPLOMACY, ARG_UNIT, REG_RBX, { 0x90, 0x28, 0x01, 0x00, 0x00, 0x49, 0x8b, 0xcc } },
		{ "AI::Targets::CollectTargets (trader)", 0x513a13, CALLEE_DIPLOMACY, ARG_UNIT, REG_R15, { 0x01, 0x00, 0x00, 0x48, 0x8b, 0x4c, 0x24, 0x70 } },
		{ "AI::Targets::CollectTargets (civilian)", 0x513c70, CALLEE_DIPLOMACY, ARG_UNIT, REG_R15, { 0x97, 0x28, 0x01, 0x00, 0x00, 0x48, 0x8b, 0xcb } },
		{ "AI::Targets::CollectTargets (military)", 0x513d5b, CALLEE_DIPLOMACY, ARG_UNIT, REG_R15, { 0x97, 0x28, 0x01, 0x00, 0x00, 0x48, 0x8b, 0xcb } },
		{ "BreadthFirstPathValid", 0x1a768b, CALLEE_DIPLOMACY, ARG_COMPONENT_ID, REG_RBX, { 0x49, 0x8b, 0x8c, 0x24, 0xe0, 0x06, 0x00, 0x00 } },
		{ "IsInEnemyZOC", 0x3785cb, CALLEE_DIPLOMACY, ARG_COMPONENT_ID, REG_RSI, { 0x03, 0x74, 0x12, 0x48, 0x8b, 0x4c, 0x24, 0x38 } },
		{ "AI::Tactical::PlotAttackUnitMoves", 0x509cd4, CALLEE_DIPLOMACY, ARG_COMPONENT_ID, REG_R14_PLUS_10, { 0x10, 0x49, 0x8b, 0x8a, 0xe0, 0x06, 0x00, 0x00 } },
		{ "AI::TargetList filter", 0x56c2be, CALLEE_DIPLOMACY, ARG_COMPONENT_ID, REG_RSI_PLUS_10, { 0xda, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x49, 0x10 } },
	};
	constexpr size_t SITE_COUNT = sizeof(kSites) / sizeof(kSites[0]);
	constexpr size_t STUB_SIZE = 32;

	// stub: <load the unit / ComponentID pointer into r8>; mov rax, handler; jmp rax
	static size_t WriteStub(uint8_t* p, const Site& s) {
		static const uint8_t kLoad[][4] = {
			{ 0x49, 0x89, 0xd8 },          // mov r8, rbx
			{ 0x49, 0x89, 0xf0 },          // mov r8, rsi
			{ 0x49, 0x89, 0xc0 },          // mov r8, rax
			{ 0x4d, 0x89, 0xf8 },          // mov r8, r15
			{ 0x4d, 0x8d, 0x46, 0x10 },    // lea r8, [r14 + 0x10]
			{ 0x4c, 0x8d, 0x46, 0x10 },    // lea r8, [rsi + 0x10]
		};
		static const size_t kLoadLen[] = { 3, 3, 3, 3, 4, 4 };
		void* handler = s.callee == CALLEE_PLAYER
			? (s.kind == ARG_UNIT ? (void*)&Site_PlayerUnit : (void*)&Site_PlayerId)
			: (s.kind == ARG_UNIT ? (void*)&Site_DiplomacyUnit : (void*)&Site_DiplomacyId);
		size_t n = 0;
		memcpy(p, kLoad[s.source], kLoadLen[s.source]); n += kLoadLen[s.source];
		p[n++] = 0x48; p[n++] = 0xb8; memcpy(p + n, &handler, 8); n += 8;   // mov rax, imm64
		p[n++] = 0xff; p[n++] = 0xe0;                                     // jmp rax
		return n;
	}

	static bool SiteMatches(const Site& s) {
		const uint8_t* at = (const uint8_t*)(Runtime::GameCoreAddress + s.rva);
		if (memcmp(at - 8, s.before, 8) != 0 || at[0] != 0xe8) return false;
		const uintptr_t target = (uintptr_t)at + 5 + *(const int32_t*)(at + 1);
		return target == Runtime::GameCoreAddress + (s.callee == CALLEE_PLAYER ? PLAYER_IS_AT_WAR_OFFSET : IS_AT_WAR_OFFSET);
	}

	static bool PatchSites() {
		uint8_t* stubs = (uint8_t*)AllocNear(Runtime::GameCoreAddress + 0x300000, SITE_COUNT * STUB_SIZE);
		if (stubs == nullptr) return false;
		for (size_t i = 0; i < SITE_COUNT; i++) WriteStub(stubs + i * STUB_SIZE, kSites[i]);
		FlushInstructionCache(GetCurrentProcess(), stubs, SITE_COUNT * STUB_SIZE);
		for (size_t i = 0; i < SITE_COUNT; i++) {
			uint8_t* at = (uint8_t*)(Runtime::GameCoreAddress + kSites[i].rva);
			const intptr_t rel = (intptr_t)(stubs + i * STUB_SIZE) - (intptr_t)(at + 5);
			DWORD old;
			if (!VirtualProtect(at + 1, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
			*(int32_t*)(at + 1) = (int32_t)rel;
			VirtualProtect(at + 1, 4, old, &old);
		}
		FlushInstructionCache(GetCurrentProcess(), (void*)Runtime::GameCoreAddress, 0x1000000);
		return true;
	}

	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[HiddenNationality]", "hidden nationality not available")) return;
		for (const Site& s : kSites) {
			if (!SiteMatches(s)) {
				DevBridge::Log("[HiddenNationality] call site %s at 0x%llx has unexpected bytes: hidden nationality not available", s.name, (unsigned long long)s.rva);
				return;
			}
		}
		PlayerIsAtWar = (PlayerIsAtWarFn)(b + PLAYER_IS_AT_WAR_OFFSET);
		DiplomacyIsAtWar = (IsAtWarFn)(b + IS_AT_WAR_OFFSET);
		EditPlayer = (EditPlayerFn)(b + EDIT_PLAYER_OFFSET);
		UnitsFind = (UnitsFindFn)(b + UNITS_FIND_OFFSET);
		GetUnit = (GetUnitFn)(b + GET_UNIT_OFFSET);
		LuaGetUnit = (LuaGetUnitFn)(b + LUA_GET_UNIT_OFFSET);
		gKey = MakeHash(PROPERTY);

		bool ok = Hook(IS_AT_WAR_OFFSET, (void*)&Hook_IsAtWar, &orig_IsAtWar)
			&& Hook(GENERATE_PATH_OFFSET, (void*)&Hook_GeneratePath, &orig_GeneratePath)
			&& Hook(GENERATE_PATH_TO_OFFSET, (void*)&Hook_GeneratePathTo, &orig_GeneratePathTo)
			&& Hook(FORMATION_MOVE_TO_OFFSET, (void*)&Hook_FormationMoveTo, &orig_FormationMoveTo)
			&& Hook(UNIT_VALID_LOCATION_OFFSET, (void*)&Hook_ValidLocation, &orig_ValidLocation)
			&& Hook(CAN_ATTACK_UNIT_UNIT_OFFSET, (void*)&Hook_CanAttackUnitUnit, &orig_CanAttackUnitUnit)
			&& Hook(CAN_ATTACK_DISTRICT_UNIT_OFFSET, (void*)&Hook_CanAttackDistrictUnit, &orig_CanAttackDistrictUnit)
			&& Hook(CAN_ATTACK_UNIT_DISTRICT_OFFSET, (void*)&Hook_CanAttackUnitDistrict, &orig_CanAttackUnitDistrict)
			&& Hook(CAN_CAPTURE_OFFSET, (void*)&Hook_CanCapture, &orig_CanCapture)
			&& Hook(EXPEL_TERRITORY_CHECK_OFFSET, (void*)&Hook_ExpelCheck, &orig_ExpelCheck)
			&& Hook(GET_GARRISON_OFFSET, (void*)&Hook_GetGarrison, &orig_GetGarrison)
			&& Hook(HAS_GARRISON_OFFSET, (void*)&Hook_HasGarrison, &orig_HasGarrison)
			&& Hook(ATTACK_CHANGE_WAR_OFFSET, (void*)&Hook_AttackChangeWar, &orig_AttackChangeWar)
			&& Hook(PILLAGE_CAN_START_OFFSET, (void*)&UnitOp<0>::Hook, &UnitOp<0>::orig)
			&& Hook(PILLAGE_XP2_CAN_START_OFFSET, (void*)&UnitOp<1>::Hook, &UnitOp<1>::orig)
			&& Hook(PILLAGE_ROUTE_CAN_START_OFFSET, (void*)&UnitOp<2>::Hook, &UnitOp<2>::orig)
			&& Hook(PLUNDER_XP2_CAN_START_OFFSET, (void*)&UnitOp<3>::Hook, &UnitOp<3>::orig)
			&& Hook(PLUNDER_XP2_START_OFFSET, (void*)&UnitOp<4>::Hook, &UnitOp<4>::orig);
		// UnitStealth hooks GetBestDefender (both), IsEnemyAt, GetFriendlyUnitsOfTypeCount and ResolveCombat and opens the
		// same scopes there; without it these are hooked here.
		if (ok && !UnitStealth::Installed()) {
			static const Check kShared[] = {
				{ "Combat::Manager::GetBestDefender", UnitStealth::BEST_DEFENDER_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55 }, 16 },
				{ "Combat::Manager::GetBestDefender(district)", UnitStealth::BEST_DEFENDER_UI_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x20, 0x4c }, 16 },
				{ "Combat::Manager::IsEnemyAt", UnitStealth::IS_ENEMY_AT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x48 }, 16 },
				{ "Placement::GetFriendlyUnitsOfTypeCount", UnitStealth::FRIENDLY_COUNT_OFFSET, { 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7c, 0x24, 0x20, 0x41 }, 16 },
				{ "Combat::Manager::ResolveCombat", UnitStealth::RESOLVE_COMBAT_OFFSET, { 0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41 }, 16 },
			};
			if (!VerifyChecks(kShared, "[HiddenNationality]", "hidden nationality not available")) ok = false;
		}
		if (ok && !UnitStealth::Installed()) {
			ok = Hook(UnitStealth::BEST_DEFENDER_OFFSET, (void*)&Hook_BestDefender, &orig_BestDefender)
				&& Hook(UnitStealth::BEST_DEFENDER_UI_OFFSET, (void*)&Hook_BestDefenderUi, &orig_BestDefenderUi)
				&& Hook(UnitStealth::IS_ENEMY_AT_OFFSET, (void*)&Hook_IsEnemyAt, &orig_IsEnemyAt)
				&& Hook(UnitStealth::FRIENDLY_COUNT_OFFSET, (void*)&Hook_FriendlyCount, &orig_FriendlyCount)
				&& Hook(UnitStealth::RESOLVE_COMBAT_OFFSET, (void*)&Hook_ResolveCombat, &orig_ResolveCombat);
		}
		if (ok) ok = PatchSites();
		gOk = ok;
		DevBridge::Log("[HiddenNationality] hooks %s (%s, %d call sites)", ok ? "installed" : "FAILED", PROPERTY, (int)SITE_COUNT);
	}
}
