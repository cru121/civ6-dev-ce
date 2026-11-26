// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>
#include "HavokScript.h"

// Anarchy controls.
//
// 1. Player property DEVCE_NO_ANARCHY >= 1 (EFFECT_ADJUST_PLAYER_PROPERTY): changing government never causes anarchy (and
//    the government screen shows 0 turns), and the policy anarchy below does not apply.
//    The game puts a player in anarchy when they switch to a government they had before (Culture +0x150[gov] != 0), for
//    GOVERNMENT_BASE_ANARCHY_TURNS + 1 turns; the flag is cleared just before SetCurrentGovernment for such a player (the
//    game sets it again).
//
// 2. Lua, gameplay scripts, on Player:GetCulture():
//      SetInAnarchy(turns)   turns > 0: into anarchy for that many turns (as a government change does: the current policies
//                            are kept for later, no government, the same government comes back with them when it ends);
//                            already in anarchy: the end is moved to now + turns. turns <= 0: anarchy ends now (as at the
//                            end of a turn: the waiting government is set). Returns true when something changed.
//                            Not blocked by DEVCE_NO_ANARCHY (an explicit script call).
//      IsInAnarchy()         bool
//      GetAnarchyEndTurn()   the turn anarchy ends, -1 when not in anarchy
//
// 3. Game capability CAPABILITY_ANARCHY_POLICIES (Features::PolicyAnarchy): confirming a policy change that removes or replaces a policy that was
//    slotted (filling an empty slot is free; moving a policy to another slot is free) puts the player in anarchy for
//    DEVCE_POLICY_ANARCHY_TURNS turns (GlobalParameters; default: the government anarchy length). The new policies come
//    back with the government. AI players only when GlobalParameters AI_POLICY_ANARCHY = 1 (default 0).
//
// Hooks: Player::Culture::SetCurrentGovernment / GetAnarchyTurns (1), Messages::CivicsCommand::Execute (3: every human and AI
// policy / government change), GlobalParameters::Initialize through GlobalParametersHook (reads the two parameters). The Lua
// methods (2) are added by the Dev CE bridge's IPlayerCulture registration (DevBridge::HandExtra_IPlayerCulture).
namespace Anarchy {
	constexpr uintptr_t SET_GOVERNMENT_OFFSET = 0x2850c0;        // bool Player::Culture::SetCurrentGovernment(GovernmentTypes)
	constexpr uintptr_t GET_ANARCHY_TURNS_OFFSET = 0x27e510;     // int Player::Culture::GetAnarchyTurns(GovernmentTypes) const
	constexpr uintptr_t PLACE_IN_ANARCHY_OFFSET = 0x283220;      // void Player::Culture::PlaceInAnarchy(int turns)
	constexpr uintptr_t STORE_POLICIES_OFFSET = 0x2861e0;        // void Player::Culture::StorePreviousGovernmentPolicies()
	constexpr uintptr_t CLEAR_POLICIES_OFFSET = 0x27cec0;        // void Player::Culture::ClearPolicies(int)
	constexpr uintptr_t GET_SLOT_POLICY_OFFSET = 0x27eff0;       // PolicyTypes Player::Culture::GetSlotPolicy(int) const
	constexpr uintptr_t GET_NUM_SLOTS_OFFSET = 0x27ec40;         // int Player::Culture::GetNumPolicySlots() const (0 in anarchy)
	constexpr uintptr_t MOVE_ASSIGN_INT_OFFSET = 0x64a700;       // MoveAssignmentDo<int-sized FAutoVariable>(var, const int*, bool)
	constexpr uintptr_t COPY_ASSIGN_INT_OFFSET = 0x2c9a60;       // CopyAssignmentDo<int-sized FAutoVariable>(var, const int*, bool)
	constexpr uintptr_t MOVE_ASSIGN_BOOL_OFFSET = 0x5102a0;      // MoveAssignmentDo<bool FAutoVariable>(var, const bool*, bool)
	constexpr uintptr_t ANARCHY_SIGNAL_OFFSET = 0x27d690;        // ProtoSignal<...>::Dispatch(signal, Player*, newGov, oldGov, turns) (game +0x280 -> first signal)
	constexpr uintptr_t EVENT_SEND_OFFSET = 0x5fc520;            // Reporting::Event::Send(hash, PlayerTypes)
	constexpr uintptr_t CIVICS_COMMAND_OFFSET = 0x34840;         // void Messages::CivicsCommand::Execute(message): +0x18 player, +0x1c kind
	constexpr uintptr_t EDIT_VALID_PLAYER_OFFSET = 0x44d90;      // Player::Instance* Context::Globals::EditValidPlayer(PlayerTypes)
	constexpr uintptr_t IS_HUMAN_OFFSET = 0x2f9830;              // bool Player::Instance::IsHuman() const
	constexpr uintptr_t GET_INSTANCE_OFFSET = 0x6f0510;          // Player::Culture* ScopedInstance<IPlayerCulture, Culture>::GetInstance(L, index, bool)
	constexpr uintptr_t GOVERNMENT_DEFINITIONS_OFFSET = 0x7d0c20;   // DefinitionCollection* Definitions::GetGovernmentDefinitions()
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;
	constexpr uintptr_t CURRENT_GAME_GLOBAL = 0xb8aa68;          // Context::Globals::ms_pkCurrentGame
	constexpr uintptr_t PARAMETERS_GLOBAL = 0xb8aa70;            // Context::Globals::ms_pkParameters

	constexpr uintptr_t CULTURE_PLAYER = 0x90;
	constexpr uintptr_t CULTURE_GOVERNMENT_VAR = 0xb0;    // FAutoVariable<int>: value at +0x10 (+0xc0): current government, -1 in anarchy
	constexpr uintptr_t CULTURE_GOVERNMENT = 0xc0;
	constexpr uintptr_t CULTURE_PENDING_VAR = 0xc8;       // the government that comes back when anarchy ends (+0xd8)
	constexpr uintptr_t CULTURE_PENDING = 0xd8;
	constexpr uintptr_t CULTURE_CHANGE_TURN_VAR = 0xe0;
	constexpr uintptr_t CULTURE_ANARCHY_END_VAR = 0xf8;   // anarchy end turn (+0x108), -1 = not in anarchy
	constexpr uintptr_t CULTURE_ANARCHY_END = 0x108;
	constexpr uintptr_t CULTURE_ADOPTED = 0x150;          // int* per government: had it before (a switch to it costs anarchy)
	constexpr uintptr_t CULTURE_POLICY_CHANGE_FREE_VAR = 0x450;   // set by the game when anarchy ends
	constexpr uintptr_t CULTURE_CONSIDERED_VAR = 0x7c8;
	constexpr uintptr_t GAME_SIGNALS = 0x280;
	constexpr uintptr_t GAME_TURN = 0xc0;
	constexpr uintptr_t PARAMETERS_ANARCHY_TURNS = 0x3a8; // GOVERNMENT_BASE_ANARCHY_TURNS
	constexpr uintptr_t PLAYER_ID = 0xd8;
	constexpr uintptr_t PLAYER_CULTURE = 0x6f0;
	constexpr uintptr_t PLAYER_PROPERTIES = 0x528;
	constexpr uint32_t EVENT_ANARCHY_BEGINS = 0x862d3681;
	constexpr uint32_t EVENT_ANARCHY_ENDS = 0x77838837;

	constexpr const char* PROPERTY = "DEVCE_NO_ANARCHY";
	constexpr const char* CAPABILITY = "CAPABILITY_ANARCHY_POLICIES";
	constexpr const char* PARAM_TURNS = "DEVCE_POLICY_ANARCHY_TURNS";
	constexpr const char* PARAM_AI = "AI_POLICY_ANARCHY";

	void Create();
	void PushMethods(hks::lua_State* L, int t);   // the Lua methods (2), from DevBridge::HandExtra_IPlayerCulture
}
