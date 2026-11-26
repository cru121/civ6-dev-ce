// SPDX-License-Identifier: AGPL-3.0-only
#include "Anarchy.h"
#include "Features.h"
#include "GlobalParametersHook.h"
#include "Runtime.h"
#include "DevBridge.h"
#include "HavokScript.h"
#include <Windows.h>
#include <cstring>
#include <cstdio>

namespace Anarchy {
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

	typedef bool(__fastcall* SetGovernmentFn)(void* culture, int government);
	typedef int(__fastcall* GetAnarchyTurnsFn)(void* culture, int government);
	typedef void(__fastcall* CultureIntFn)(void* culture, int value);
	typedef void(__fastcall* CultureFn)(void* culture);
	typedef int(__fastcall* SlotPolicyFn)(void* culture, int slot);
	typedef int(__fastcall* NumSlotsFn)(void* culture);
	typedef void(__fastcall* AssignIntFn)(void* var, const int* value, bool flag);
	typedef void(__fastcall* AssignBoolFn)(void* var, const bool* value, bool flag);
	typedef void(__fastcall* AnarchySignalFn)(void* signal, void* player, int newGovernment, int oldGovernment, int turns);
	typedef void(__fastcall* EventSendFn)(uint64_t hash, int player);
	typedef void(__fastcall* CivicsCommandFn)(void* message);
	typedef void* (__fastcall* PlayerFn)(int player);
	typedef bool(__fastcall* IsHumanFn)(void* player);
	typedef void* (__cdecl* GetInstanceFn)(hks::lua_State* L, int index, bool required);
	typedef void* const* (__fastcall* DefinitionsFn)();
	// Database::IDatabaseConnection1 / IDatabaseQuery1 (as BuildingGates / TechGates use them)
	typedef void* (__fastcall* DbPrepareFn)(void* connection, const char* sql, int length);   // +0x18
	typedef void(__fastcall* DbReleaseFn)(void* query);                                        // +0x08
	typedef bool(__fastcall* DbStepFn)(void* query);                                           // +0x20
	typedef void(__fastcall* DbResetFn)(void* query);                                          // +0x38
	typedef int(__fastcall* DbIntFn)(void* query, int column);                                 // +0x110

	static SetGovernmentFn orig_SetGovernment;
	static GetAnarchyTurnsFn orig_GetAnarchyTurns;
	static CivicsCommandFn orig_CivicsCommand;
	static CultureIntFn PlaceInAnarchy, ClearPolicies;
	static CultureFn StorePolicies;
	static SlotPolicyFn GetSlotPolicy;
	static NumSlotsFn GetNumSlots;
	static AssignIntFn MoveAssignInt, CopyAssignInt;
	static AssignBoolFn MoveAssignBool;
	static AnarchySignalFn AnarchySignal;
	static EventSendFn EventSend;
	static PlayerFn EditValidPlayer;
	static IsHumanFn IsHuman;
	static GetInstanceFn GetInstance;
	static DefinitionsFn GovernmentDefinitions;
	static uint32_t gProperty = 0;
	static int gPolicyTurns = -1;       // DEVCE_POLICY_ANARCHY_TURNS; -1 = the government anarchy length
	static bool gAiPolicyAnarchy = false;
	static bool gOk = false;         // Create ran
	static bool gFeatures = false;   // the anarchy hooks are in (the Lua methods are added only then)

	static const Check kChecks[] = {
		{ "Player::Culture::SetCurrentGovernment", SET_GOVERNMENT_OFFSET, { 0x89, 0x54, 0x24, 0x10, 0x53, 0x56, 0x57, 0x48, 0x83, 0xec, 0x40, 0x48, 0x63, 0xf2, 0x48, 0x8b }, 16 },
		{ "SetCurrentGovernment: adopted flags +0x150", 0x2851be, { 0x48, 0x8b, 0x87, 0x50, 0x01, 0x00, 0x00 }, 7 },
		{ "SetCurrentGovernment: parameters, GOVERNMENT_BASE_ANARCHY_TURNS +0x3a8", 0x2851ca, { 0x48, 0x8b, 0x05, 0x9f, 0x58, 0x90, 0x00, 0x8b, 0x98, 0xa8, 0x03, 0x00, 0x00 }, 13 },
		{ "SetCurrentGovernment: +0x7c8 = -1", 0x285149, { 0x48, 0x8d, 0x8f, 0xc8, 0x07, 0x00, 0x00 }, 7 },
		{ "SetCurrentGovernment: government +0xb0 = -1", 0x2851e7, { 0x48, 0x8d, 0x8f, 0xb0, 0x00, 0x00, 0x00 }, 7 },
		{ "SetCurrentGovernment: pending government +0xc8", 0x285206, { 0x48, 0x8d, 0x8f, 0xc8, 0x00, 0x00, 0x00 }, 7 },
		{ "SetCurrentGovernment: current game", 0x285221, { 0x48, 0x8b, 0x0d, 0x40, 0x58, 0x90, 0x00 }, 7 },
		{ "SetCurrentGovernment: game signals +0x280", 0x285239, { 0x48, 0x8b, 0x89, 0x80, 0x02, 0x00, 0x00 }, 7 },
		{ "SetCurrentGovernment: change turn +0xe0", 0x2852ae, { 0x48, 0x8d, 0x8f, 0xe0, 0x00, 0x00, 0x00 }, 7 },
		{ "SetCurrentGovernment: game turn +0xc0", 0x2852c6, { 0x8b, 0x80, 0xc0, 0x00, 0x00, 0x00 }, 6 },
		{ "Player::Culture::GetAnarchyTurns", GET_ANARCHY_TURNS_OFFSET, { 0x48, 0x8b, 0x81, 0x50, 0x01, 0x00, 0x00, 0x48, 0x63, 0xd2, 0x83, 0x3c, 0x90, 0x00, 0x74, 0x10 }, 16 },
		{ "Player::Culture::PlaceInAnarchy", PLACE_IN_ANARCHY_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x05, 0x37, 0x78, 0x90 }, 16 },
		{ "Player::Culture::StorePreviousGovernmentPolicies", STORE_POLICIES_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x55, 0x56, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xf1, 0x48 }, 16 },
		{ "Player::Culture::ClearPolicies", CLEAR_POLICIES_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48 }, 16 },
		{ "Player::Culture::GetSlotPolicy (slots +0x1a0, count +0x1b0)", GET_SLOT_POLICY_OFFSET, { 0x48, 0x8b, 0xc1, 0x3b, 0x91, 0xb0, 0x01, 0x00, 0x00, 0x7c, 0x04, 0x83, 0xc8, 0xff, 0xc3, 0x48 }, 16 },
		{ "Player::Culture::GetNumPolicySlots", GET_NUM_SLOTS_OFFSET, { 0x83, 0xb9, 0xc0, 0x00, 0x00, 0x00, 0xff, 0x75, 0x03, 0x33, 0xc0, 0xc3, 0x8b, 0x81, 0xb0, 0x01 }, 16 },
		{ "MoveAssignmentDo<int>", MOVE_ASSIGN_INT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b }, 12 },
		{ "CopyAssignmentDo<int>", COPY_ASSIGN_INT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8d }, 12 },
		{ "MoveAssignmentDo<bool>", MOVE_ASSIGN_BOOL_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b }, 12 },
		{ "anarchy-begins signal Dispatch", ANARCHY_SIGNAL_OFFSET, { 0x48, 0x8b, 0xc4, 0x53, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x57, 0x48 }, 12 },
		{ "Reporting::Event::Send", EVENT_SEND_OFFSET, { 0x48, 0x89, 0x4c, 0x24, 0x08, 0x53, 0x48, 0x81, 0xec, 0x80, 0x00, 0x00 }, 12 },
		// DoCulture, end of anarchy: end turn +0xf8 = -1, +0x450 = true, SetCurrentGovernment(+0xd8)
		{ "DoCulture: anarchy end +0xf8", 0x27db21, { 0x48, 0x8d, 0x8f, 0xf8, 0x00, 0x00, 0x00 }, 7 },
		{ "DoCulture: +0x450", 0x27db58, { 0x48, 0x8d, 0x8f, 0x50, 0x04, 0x00, 0x00 }, 7 },
		{ "DoCulture: pending government +0xd8", 0x27db6d, { 0x8b, 0x97, 0xd8, 0x00, 0x00, 0x00 }, 6 },
		{ "Messages::CivicsCommand::Execute", CIVICS_COMMAND_OFFSET, { 0x40, 0x56, 0x48, 0x83, 0xec, 0x50, 0x48, 0x8b, 0xf1, 0x8b, 0x49, 0x18, 0x83, 0xf9, 0x3f, 0x0f }, 16 },
		{ "CivicsCommand: kind +0x1c", 0x3486b, { 0x8b, 0x4e, 0x1c }, 3 },
		{ "CivicsCommand: culture = player +0x6f0", 0x34873, { 0x48, 0x8b, 0x98, 0xf0, 0x06, 0x00, 0x00 }, 7 },
		{ "Context::Globals::EditValidPlayer", EDIT_VALID_PLAYER_OFFSET, { 0x48, 0x8b, 0x05, 0xd1, 0x5c, 0xb4, 0x00, 0x48 }, 8 },
		{ "Player::Instance::IsHuman", IS_HUMAN_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x8b, 0x91, 0xd8, 0x00 }, 8 },
		{ "IPlayerCulture GetInstance", GET_INSTANCE_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c }, 8 },
		{ "Definitions::GetGovernmentDefinitions", GOVERNMENT_DEFINITIONS_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0xe8 }, 5 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		{ "Lua Player:GetProperty: properties map +0x528", 0x6edcb6, { 0x4c, 0x8d, 0x80, 0x28, 0x05, 0x00, 0x00 }, 7 },
	};

	// ---- helpers ------------------------------------------------------------------------------------------------------------
	static char* Game() { return *(char**)(Runtime::GameCoreAddress + CURRENT_GAME_GLOBAL); }
	static char* Parameters() { return *(char**)(Runtime::GameCoreAddress + PARAMETERS_GLOBAL); }
	static int& Field(void* culture, uintptr_t offset) { return *(int*)((char*)culture + offset); }
	static void* PlayerOf(void* culture) { return *(void**)((char*)culture + CULTURE_PLAYER); }

	static bool NoAnarchy(void* culture) {
		void* player = culture != nullptr ? PlayerOf(culture) : nullptr;
		return player != nullptr && PlayerProperty(player, gProperty) >= 1;
	}

	static bool PolicyAnarchyOn() {
		return Features::On(Features::PolicyAnarchy);   // CAPABILITY_ANARCHY_POLICIES
	}

	static int GovernmentCount() {
		void* const* defs = GovernmentDefinitions();
		return defs != nullptr ? (int)(((uintptr_t)defs[1] - (uintptr_t)defs[0]) / sizeof(void*)) : 0;
	}

	// Into anarchy as SetCurrentGovernment does it, with the current government waiting to come back.
	static bool EnterAnarchy(void* culture, int turns) {
		if (culture == nullptr || turns <= 0) return false;
		const int government = Field(culture, CULTURE_GOVERNMENT);
		if (government == -1) {
			if (Field(culture, CULTURE_ANARCHY_END) < 0) return false;   // no government and not in anarchy: nothing to come back to
			PlaceInAnarchy(culture, turns);                               // already in anarchy: new end turn
			return true;
		}
		StorePolicies(culture);     // BuildSlots puts them back when the government returns
		ClearPolicies(culture, -1);
		const int none = -1;
		MoveAssignInt((char*)culture + CULTURE_CONSIDERED_VAR, &none, false);
		MoveAssignInt((char*)culture + CULTURE_GOVERNMENT_VAR, &none, false);
		CopyAssignInt((char*)culture + CULTURE_PENDING_VAR, &government, false);
		PlaceInAnarchy(culture, turns);
		char* game = Game();
		void* player = PlayerOf(culture);
		if (game != nullptr) AnarchySignal(*(void**)(game + GAME_SIGNALS), player, government, government, turns);
		EventSend(EVENT_ANARCHY_BEGINS, *(const int*)((char*)player + PLAYER_ID));
		const int zero = 0;
		MoveAssignInt((char*)culture + CULTURE_CHANGE_TURN_VAR, &zero, false);
		if (game != nullptr) MoveAssignInt((char*)culture + CULTURE_CHANGE_TURN_VAR, (const int*)(game + GAME_TURN), false);
		return true;
	}

	// Out of anarchy as DoCulture does it at the end of the anarchy turns.
	static bool LeaveAnarchy(void* culture) {
		if (culture == nullptr || Field(culture, CULTURE_ANARCHY_END) < 0) return false;
		const int none = -1;
		MoveAssignInt((char*)culture + CULTURE_ANARCHY_END_VAR, &none, false);
		EventSend(EVENT_ANARCHY_ENDS, *(const int*)((char*)PlayerOf(culture) + PLAYER_ID));
		const bool yes = true;
		MoveAssignBool((char*)culture + CULTURE_POLICY_CHANGE_FREE_VAR, &yes, true);
		orig_SetGovernment(culture, Field(culture, CULTURE_PENDING));
		return true;
	}

	// ---- 1: no anarchy for a player with the property ------------------------------------------------------------------------
	static bool __fastcall Hook_SetGovernment(void* culture, int government) {
		if (culture != nullptr && government >= 0 && government < GovernmentCount()) {
			const int current = Field(culture, CULTURE_GOVERNMENT);
			int* adopted = *(int**)((char*)culture + CULTURE_ADOPTED);
			if (current != -1 && current != government && adopted != nullptr && adopted[government] != 0 && NoAnarchy(culture))
				adopted[government] = 0;   // "never had it": no anarchy (the game marks it adopted again)
		}
		return orig_SetGovernment(culture, government);
	}

	static int __fastcall Hook_GetAnarchyTurns(void* culture, int government) {
		return NoAnarchy(culture) ? 0 : orig_GetAnarchyTurns(culture, government);
	}

	// ---- 3: anarchy on a policy switch -------------------------------------------------------------------------------------
	constexpr int MAX_SLOTS = 64;

	static int Snapshot(void* culture, int* out) {
		int n = GetNumSlots(culture);
		if (n > MAX_SLOTS) n = MAX_SLOTS;
		for (int i = 0; i < n; i++) out[i] = GetSlotPolicy(culture, i);
		return n < 0 ? 0 : n;
	}

	static void __fastcall Hook_CivicsCommand(void* message) {
		const int kind = message != nullptr ? *(const int*)((char*)message + 0x1c) : -1;
		const int playerId = message != nullptr ? *(const int*)((char*)message + 0x18) : -1;
		void* player = nullptr;
		void* culture = nullptr;
		int before[MAX_SLOTS], nBefore = 0;
		// 0 slot a policy, 2 clear a slot, 3 confirm a set of changes (1 = government: the game's own anarchy)
		const bool watch = (kind == 0 || kind == 2 || kind == 3) && playerId >= 0 && playerId < 64 && PolicyAnarchyOn();
		if (watch) {
			player = EditValidPlayer(playerId);
			culture = player != nullptr ? *(void**)((char*)player + PLAYER_CULTURE) : nullptr;
			if (culture != nullptr && Field(culture, CULTURE_GOVERNMENT) != -1) nBefore = Snapshot(culture, before);
			else culture = nullptr;
		}
		orig_CivicsCommand(message);
		if (culture == nullptr || nBefore == 0) return;
		if (Field(culture, CULTURE_GOVERNMENT) == -1 || NoAnarchy(culture)) return;
		if (!gAiPolicyAnarchy && !IsHuman(player)) return;
		int after[MAX_SLOTS];
		const int nAfter = Snapshot(culture, after);
		bool removed = false;
		for (int i = 0; i < nBefore && !removed; i++) {
			if (before[i] == -1) continue;
			bool still = false;
			for (int j = 0; j < nAfter && !still; j++) still = after[j] == before[i];
			removed = !still;   // a slotted policy is gone (removed or replaced); moving it to another slot is not a switch
		}
		if (!removed) return;
		const char* parameters = Parameters();
		const int turns = gPolicyTurns >= 0 ? gPolicyTurns : (parameters != nullptr ? *(const int*)(parameters + PARAMETERS_ANARCHY_TURNS) + 1 : 0);
		if (turns > 0 && EnterAnarchy(culture, turns))
			DevBridge::Log("[Anarchy] player %d switched policies: anarchy for %d turns", playerId, turns);
	}

	// ---- 2: Lua ---------------------------------------------------------------------------------------------------------------
	static int lSetInAnarchy(hks::lua_State* L) {
		void* culture = GetInstance(L, 1, true);
		const int turns = hks::checkinteger(L, 2);
		hks::pushboolean(L, turns > 0 ? EnterAnarchy(culture, turns) : LeaveAnarchy(culture));
		return 1;
	}

	static int lIsInAnarchy(hks::lua_State* L) {
		void* culture = GetInstance(L, 1, true);
		hks::pushboolean(L, culture != nullptr && Field(culture, CULTURE_ANARCHY_END) >= 0);
		return 1;
	}

	static int lGetAnarchyEndTurn(hks::lua_State* L) {
		void* culture = GetInstance(L, 1, true);
		hks::pushinteger(L, culture != nullptr ? Field(culture, CULTURE_ANARCHY_END) : -1);
		return 1;
	}

	// Called by the Dev CE bridge's IPlayerCulture registration (DevBridge::HandExtra_IPlayerCulture, below).
	void PushMethods(hks::lua_State* L, int t) {
		if (!gFeatures) return;
		PushLuaMethod(L, lSetInAnarchy, "lDevCESetInAnarchy", t, "SetInAnarchy");
		PushLuaMethod(L, lIsInAnarchy, "lDevCEIsInAnarchy", t, "IsInAnarchy");
		PushLuaMethod(L, lGetAnarchyEndTurn, "lDevCEGetAnarchyEndTurn", t, "GetAnarchyEndTurn");
	}

	// ---- parameters ---------------------------------------------------------------------------------------------------------
	template <typename T> static T Slot(void* object, size_t offset) { return (T)(*(void***)object)[offset / 8]; }

	static int ReadParameter(void* connection, const char* name, int fallback) {
		char sql[160];
		snprintf(sql, sizeof(sql), "SELECT Value FROM GlobalParameters WHERE Name = '%s' LIMIT 1", name);
		void* q = Slot<DbPrepareFn>(connection, 0x18)(connection, sql, -1);
		if (q == nullptr) return fallback;
		const int value = Slot<DbStepFn>(q, 0x20)(q) ? Slot<DbIntFn>(q, 0x110)(q, 0) : fallback;
		Slot<DbResetFn>(q, 0x38)(q);
		Slot<DbReleaseFn>(q, 0x08)(q);
		return value;
	}

	static void SafeReadParameters(void* connection) {
		__try {
			gPolicyTurns = ReadParameter(connection, PARAM_TURNS, -1);
			gAiPolicyAnarchy = ReadParameter(connection, PARAM_AI, 0) != 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER) { gPolicyTurns = -1; gAiPolicyAnarchy = false; }
	}

	// After the game's GlobalParameters::Initialize (GlobalParametersHook)
	static void __fastcall Post_GlobalParametersInit(void* parameters, void* connection) {
		gPolicyTurns = -1;
		gAiPolicyAnarchy = false;
		if (connection != nullptr) SafeReadParameters(connection);
	}

	// ---- setup ------------------------------------------------------------------------------------------------------------
	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		gOk = true;
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[Anarchy]", "anarchy controls not available")) return;
		PlaceInAnarchy = (CultureIntFn)(b + PLACE_IN_ANARCHY_OFFSET);
		ClearPolicies = (CultureIntFn)(b + CLEAR_POLICIES_OFFSET);
		StorePolicies = (CultureFn)(b + STORE_POLICIES_OFFSET);
		GetSlotPolicy = (SlotPolicyFn)(b + GET_SLOT_POLICY_OFFSET);
		GetNumSlots = (NumSlotsFn)(b + GET_NUM_SLOTS_OFFSET);
		MoveAssignInt = (AssignIntFn)(b + MOVE_ASSIGN_INT_OFFSET);
		CopyAssignInt = (AssignIntFn)(b + COPY_ASSIGN_INT_OFFSET);
		MoveAssignBool = (AssignBoolFn)(b + MOVE_ASSIGN_BOOL_OFFSET);
		AnarchySignal = (AnarchySignalFn)(b + ANARCHY_SIGNAL_OFFSET);
		EventSend = (EventSendFn)(b + EVENT_SEND_OFFSET);
		EditValidPlayer = (PlayerFn)(b + EDIT_VALID_PLAYER_OFFSET);
		IsHuman = (IsHumanFn)(b + IS_HUMAN_OFFSET);
		GetInstance = (GetInstanceFn)(b + GET_INSTANCE_OFFSET);
		GovernmentDefinitions = (DefinitionsFn)(b + GOVERNMENT_DEFINITIONS_OFFSET);
		gProperty = MakeHash(PROPERTY);
		const bool ok = Hook(SET_GOVERNMENT_OFFSET, (void*)&Hook_SetGovernment, &orig_SetGovernment)
			&& Hook(GET_ANARCHY_TURNS_OFFSET, (void*)&Hook_GetAnarchyTurns, &orig_GetAnarchyTurns)
			&& Hook(CIVICS_COMMAND_OFFSET, (void*)&Hook_CivicsCommand, &orig_CivicsCommand)
			&& GlobalParametersHook::Ensure();
		if (ok) GlobalParametersHook::AddPost(&Post_GlobalParametersInit);
		gFeatures = ok;
		DevBridge::Log("[Anarchy] %s: property %s, capability %s, Lua Culture:SetInAnarchy / IsInAnarchy / GetAnarchyEndTurn",
			ok ? "installed" : "FAILED", PROPERTY, CAPABILITY);
	}
}

namespace DevBridge {
	void HandExtra_IPlayerCulture(hks::lua_State* L, int t) { Anarchy::PushMethods(L, t); }
}
