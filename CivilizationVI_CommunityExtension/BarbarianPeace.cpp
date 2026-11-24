// SPDX-License-Identifier: AGPL-3.0-only
#include "BarbarianPeace.h"
#include "Features.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>
#include <initializer_list>

namespace BarbarianPeace {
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
	static int PlayerProperty(const void* o, uint32_t key) { return o != nullptr ? VariantInt((const char*)o + PLAYER_PROPERTIES, key) : 0; }

	typedef bool(__fastcall* IsAtWarFn)(void* relations, int a, int b);
	typedef bool(__fastcall* HasOpenBordersFn)(void* diplomacy, int other);
	typedef void(__fastcall* OnCitySpottedFn)(void* tribe, void* unit, void* city);
	typedef void(__fastcall* TribeTurnFn)(void* tribe);
	typedef void(__fastcall* StartTreeFn)(void* tribe, void* analysis);
	typedef void* (__fastcall* FindTreeFn)(void* manager, uint32_t id);
	typedef void(__fastcall* RemoveTreeFn)(void* manager, uint32_t id);
	typedef void* (__fastcall* ManagerFn)();
	typedef bool(__fastcall* IsBarbarianFn)(void* manager, int player);

	static IsAtWarFn orig_IsAtWar;
	static HasOpenBordersFn orig_HasOpenBorders;
	static OnCitySpottedFn orig_OnCitySpotted;
	static TribeTurnFn orig_TribeTurn;
	static StartTreeFn orig_StartRaid, orig_StartAttack;
	static FindTreeFn FindTree;
	static RemoveTreeFn RemoveTree;
	static ManagerFn PlayerManager;
	static IsBarbarianFn IsBarbarian;
	static uint32_t gKey = 0;
	static bool gOk = false;

	static const Check kChecks[] = {
		// a == b -> false; pair entry != -1 -> war
		{ "DiplomaticRelations::IsAtWar", IS_AT_WAR_OFFSET, { 0x4c, 0x8b, 0xc9, 0x41, 0x3b, 0xd0, 0x75, 0x03, 0x32, 0xc0, 0xc3, 0x8b, 0x81, 0xb8, 0x00, 0x00 }, 16 },
		{ "Player::Diplomacy::HasOpenBordersFrom", HAS_OPEN_BORDERS_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48 }, 16 },
		{ "HasOpenBordersFrom: diplomacy +0x90 = player, +0xd8 = id", 0x2a6562, { 0x48, 0x8b, 0x81, 0x90, 0x00, 0x00, 0x00, 0x8b, 0x98, 0xd8, 0x00, 0x00, 0x00 }, 13 },
		{ "Barbarian::Instance::OnCitySpotted", ON_CITY_SPOTTED_OFFSET, { 0x40, 0x55, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xb8, 0x48, 0x81, 0xec, 0x48 }, 16 },
		{ "OnCitySpotted: city owner +0xd8", 0xdc497, { 0x41, 0x8b, 0x98, 0xd8, 0x00, 0x00, 0x00 }, 7 },
		{ "Player::Manager::Edit", PLAYER_MANAGER_OFFSET, { 0x48, 0x8b, 0x05 }, 3 },
		// slots +0x2b48 (-1 = none), players +0x20
		{ "Player::Manager::IsBarbarian", IS_BARBARIAN_OFFSET, { 0x4c, 0x8b, 0xc9, 0x83, 0xfa, 0x41, 0x73, 0x21, 0x48, 0x8b, 0x81, 0x48, 0x2b, 0x00, 0x00, 0x44 }, 16 },
		{ "Lua Player:GetProperty: properties map +0x528", 0x6edcb6, { 0x4c, 0x8d, 0x80, 0x28, 0x05, 0x00, 0x00 }, 7 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		{ "Barbarian::Instance::OnTurnActivate", TRIBE_TURN_OFFSET, { 0x48, 0x8b, 0xc4, 0x56, 0x48, 0x81, 0xec, 0x50, 0x01, 0x00, 0x00, 0x80, 0x79, 0x18, 0x00, 0x48 }, 16 },
		{ "Barbarian::Instance::StartCityAttackBehaviorTree", START_ATTACK_OFFSET, { 0x40, 0x55, 0x57, 0x48, 0x83, 0xec, 0x38, 0x83, 0x79, 0x3c, 0xff, 0x48, 0x8b, 0xea, 0x48, 0x8b }, 16 },
		{ "Barbarian::Instance::StartRaidingBehaviorTree", START_RAID_OFFSET, { 0x40, 0x55, 0x57, 0x48, 0x83, 0xec, 0x38, 0x83, 0x79, 0x3c, 0xff, 0x48, 0x8b, 0xea, 0x48, 0x8b }, 16 },
		{ "StartCityAttackBehaviorTree: target city = analysis +0x70", 0xdd290, { 0x48, 0x8b, 0x55, 0x70 }, 4 },
		{ "StartRaidingBehaviorTree: target city = analysis +0x70", 0xdd473, { 0x48, 0x8b, 0x55, 0x70 }, 4 },
		{ "AI::BehaviorTree::Manager::FindById", FIND_TREE_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x8b, 0xfa, 0x83, 0xfa, 0xff, 0x74 }, 16 },
		{ "AI::BehaviorTree::Manager::RemoveTree", REMOVE_TREE_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0xe8, 0xe7, 0xf2, 0xff, 0xff, 0x48, 0x85, 0xc0, 0x74, 0x1c }, 14 },
		// SetPlayerBribeTurnsRemaining (the game's own "leave this player alone"): tree manager = player +0x6a8, tree target
		// city +0x2f0 (owner +0xd8) or player +0x290
		{ "bribe: tree manager +0x6a8", 0xdd0d1, { 0x48, 0x8b, 0xa8, 0xa8, 0x06, 0x00, 0x00 }, 7 },
		{ "bribe: tree target city +0x2f0", 0xdd0ea, { 0x48, 0x8b, 0x88, 0xf0, 0x02, 0x00, 0x00 }, 7 },
		{ "bribe: tree target player +0x290", 0xdd0fe, { 0x0f, 0xbf, 0x80, 0x90, 0x02, 0x00, 0x00 }, 7 },
	};

	// ---- the rule --------------------------------------------------------------------------------------------------------
	static void* PlayerAt(void* manager, int player) {
		if (manager == nullptr || player < 0 || player >= MAX_PLAYERS) return nullptr;
		if ((*(const int* const*)((char*)manager + MANAGER_SLOTS))[player] == -1) return nullptr;
		return (*(void* const* const*)((char*)manager + MANAGER_PLAYERS))[player];
	}

	// Without CAPABILITY_DEVCE_BARBARIAN_PEACE nobody is peaceful: every hook below then does what the game does.
	static bool Peaceful(void* manager, int player) {
		if (!Features::On(Features::BarbarianPeace)) return false;
		void* p = PlayerAt(manager, player);
		return p != nullptr && PlayerProperty(p, gKey) >= 1;
	}

	// One side barbarian, the other peaceful.
	static bool Spared(int a, int b) {
		if (!Features::On(Features::BarbarianPeace)) return false;   // IsAtWar is a hot path: decide before any lookup
		void* manager = PlayerManager();
		if (manager == nullptr) return false;
		if (IsBarbarian(manager, a)) return Peaceful(manager, b);
		if (IsBarbarian(manager, b)) return Peaceful(manager, a);
		return false;
	}

	// ---- hooks ------------------------------------------------------------------------------------------------------------
	static bool __fastcall Hook_IsAtWar(void* relations, int a, int b) {
		return orig_IsAtWar(relations, a, b) && !Spared(a, b);
	}

	static bool __fastcall Hook_HasOpenBorders(void* diplomacy, int other) {
		if (orig_HasOpenBorders(diplomacy, other)) return true;
		void* player = diplomacy != nullptr ? *(void**)((char*)diplomacy + DIPLOMACY_PLAYER) : nullptr;
		if (player == nullptr) return false;
		void* manager = PlayerManager();
		const int self = *(const int*)((char*)player + PLAYER_ID);
		return manager != nullptr && IsBarbarian(manager, self) && Peaceful(manager, other);
	}

	static void __fastcall Hook_OnCitySpotted(void* tribe, void* unit, void* city) {
		if (city != nullptr && Peaceful(PlayerManager(), *(const int*)((char*)city + CITY_OWNER))) return;
		orig_OnCitySpotted(tribe, unit, city);
	}

	// ---- raids already planned ----------------------------------------------------------------------------------------------
	// A tribe whose raid / city attack ends starts the next one on the same target straight away (OnBehaviorTreeNotice), not
	// through OnCitySpotted; and a tree that was aimed at a player before the peace keeps its units "besieging" the city.
	// Both are handled the way the game handles a bribe (SetPlayerBribeTurnsRemaining): RemoveTree + clear the tribe's slot.
	static int TargetOf(void* city, short fallback) {
		return city != nullptr ? *(const int*)((char*)city + CITY_OWNER) : (int)fallback;
	}

	static void __fastcall Hook_StartRaid(void* tribe, void* analysis) {
		if (analysis != nullptr
			&& Peaceful(PlayerManager(), TargetOf(*(void**)((char*)analysis + ANALYSIS_CITY), *(const short*)((char*)analysis + ANALYSIS_PLAYER))))
			return;
		orig_StartRaid(tribe, analysis);
	}

	static void __fastcall Hook_StartAttack(void* tribe, void* analysis) {
		if (analysis != nullptr
			&& Peaceful(PlayerManager(), TargetOf(*(void**)((char*)analysis + ANALYSIS_CITY), *(const short*)((char*)analysis + ANALYSIS_PLAYER))))
			return;
		orig_StartAttack(tribe, analysis);
	}

	static void __fastcall Hook_TribeTurn(void* tribe) {
		void* player = tribe != nullptr ? *(void**)tribe : nullptr;
		void* trees = player != nullptr ? *(void**)((char*)player + PLAYER_TREES) : nullptr;
		if (trees != nullptr) {
			void* manager = PlayerManager();
			for (uintptr_t slot : { TRIBE_RAID_TREE, TRIBE_ATTACK_TREE, TRIBE_OTHER_TREE }) {
				uint32_t* id = (uint32_t*)((char*)tribe + slot);
				if (*id == 0xffffffffu) continue;
				char* tree = (char*)FindTree(trees, *id);
				if (tree == nullptr) continue;
				const int target = TargetOf(*(void**)(tree + TREE_TARGET_CITY), *(const short*)(tree + TREE_TARGET_PLAYER));
				if (!Peaceful(manager, target)) continue;
				DevBridge::Log("[BarbarianPeace] a barbarian tribe gives up its plan %u against player %d (at peace)", *id, target);
				RemoveTree(trees, *id);
				*id = 0xffffffffu;
			}
		}
		orig_TribeTurn(tribe);
	}

	// ---- setup ------------------------------------------------------------------------------------------------------------
	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[BarbarianPeace]", "barbarian peace not available")) return;
		PlayerManager = (ManagerFn)(b + PLAYER_MANAGER_OFFSET);
		IsBarbarian = (IsBarbarianFn)(b + IS_BARBARIAN_OFFSET);
		FindTree = (FindTreeFn)(b + FIND_TREE_OFFSET);
		RemoveTree = (RemoveTreeFn)(b + REMOVE_TREE_OFFSET);
		gKey = MakeHash(PROPERTY);
		gOk = true;
		const bool ok = Hook(IS_AT_WAR_OFFSET, (void*)&Hook_IsAtWar, &orig_IsAtWar)
			&& Hook(HAS_OPEN_BORDERS_OFFSET, (void*)&Hook_HasOpenBorders, &orig_HasOpenBorders)
			&& Hook(ON_CITY_SPOTTED_OFFSET, (void*)&Hook_OnCitySpotted, &orig_OnCitySpotted)
			&& Hook(TRIBE_TURN_OFFSET, (void*)&Hook_TribeTurn, &orig_TribeTurn)
			&& Hook(START_RAID_OFFSET, (void*)&Hook_StartRaid, &orig_StartRaid)
			&& Hook(START_ATTACK_OFFSET, (void*)&Hook_StartAttack, &orig_StartAttack);
		DevBridge::Log("[BarbarianPeace] %s: with CAPABILITY_DEVCE_BARBARIAN_PEACE, player property %s >= 1 = at peace with the barbarians", ok ? "installed" : "FAILED", PROPERTY);
	}
}
