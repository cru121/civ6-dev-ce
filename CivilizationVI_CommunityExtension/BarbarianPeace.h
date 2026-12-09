// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// Barbarian peace (switched on by the game capability CAPABILITY_DEVCE_BARBARIAN_PEACE, see Features.h; without it every hook
// passes straight to the game's own code). A player whose property DEVCE_BARBARIAN_PEACE is >= 1 (EFFECT_ADJUST_PLAYER_PROPERTY, e.g.
// MODIFIER_PLAYER_ADJUST_PROPERTY) is at peace with the barbarians: neither side can attack the other or pillage the other's
// tiles, and barbarian scouts that spot that player's cities do not start raids on them. Barbarian units may still walk
// through the player's territory (they count as having open borders from them). It is reversible: when the property drops,
// the barbarians are at war with the player again. May cut this walking through borders as its annoying with 1 unit per turn.
//
// The war question goes to one place for every caller (combat, pillage, zones of control, AI on both sides, the UI cache):
// Game::DiplomaticRelations::IsAtWar. Barbarians are at war with everyone there (pair entry != -1).
//
// Hooks:
//   DiplomaticRelations::IsAtWar(a, b)          barbarian vs a peaceful player: false
//   Player::Diplomacy::HasOpenBordersFrom       barbarians have open borders from a peaceful player (else closed borders
//                                               would keep them out once at peace)
//   Barbarian::Instance::OnCitySpotted          a peaceful player's city: no raid (the scout keeps looking)
//   Barbarian::Instance::StartRaidingBehaviorTree / StartCityAttackBehaviorTree
//                                               a tribe re-plans on the same target when a raid / attack ends (not through
//                                               OnCitySpotted): not on a peaceful player
//   Barbarian::Instance::OnTurnActivate         before the tribe's turn: its trees aimed at a peaceful player are removed, as
//                                               the game does for a bribe (SetPlayerBribeTurnsRemaining: RemoveTree + slot -1);
//                                               otherwise their units stand "besieging" the city they cannot attack
namespace BarbarianPeace {
	constexpr uintptr_t IS_AT_WAR_OFFSET = 0x1d2590;            // bool DiplomaticRelations::IsAtWar(PlayerTypes, PlayerTypes) const
	constexpr uintptr_t HAS_OPEN_BORDERS_OFFSET = 0x2a6540;     // bool Player::Diplomacy::HasOpenBordersFrom(PlayerTypes) const
	constexpr uintptr_t ON_CITY_SPOTTED_OFFSET = 0xdc460;       // void Barbarian::Instance::OnCitySpotted(const Unit*, const City*)
	constexpr uintptr_t PLAYER_MANAGER_OFFSET = 0x305dc0;       // Player::Manager* Player::Manager::Edit()
	constexpr uintptr_t IS_BARBARIAN_OFFSET = 0x306af0;         // bool Player::Manager::IsBarbarian(PlayerTypes) const
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;
	constexpr uintptr_t TRIBE_TURN_OFFSET = 0xdc820;            // void Barbarian::Instance::OnTurnActivate()
	constexpr uintptr_t START_RAID_OFFSET = 0xdd3d0;            // void Barbarian::Instance::StartRaidingBehaviorTree(const GameModifierAnalysis&)
	constexpr uintptr_t START_ATTACK_OFFSET = 0xdd220;          // void Barbarian::Instance::StartCityAttackBehaviorTree(const GameModifierAnalysis&)
	constexpr uintptr_t FIND_TREE_OFFSET = 0x564060;            // BehaviorTree* AI::BehaviorTree::Manager::FindById(unsigned)
	constexpr uintptr_t REMOVE_TREE_OFFSET = 0x564d70;          // void AI::BehaviorTree::Manager::RemoveTree(unsigned) (flags it for removal)

	constexpr uintptr_t PLAYER_TREES = 0x6a8;        // Player::Instance -> AI::BehaviorTree::Manager*
	constexpr uintptr_t TRIBE_RAID_TREE = 0x38;      // Barbarian::Instance: tree ids (-1 = none): raid, city attack, third (as the bribe)
	constexpr uintptr_t TRIBE_ATTACK_TREE = 0x3c;
	constexpr uintptr_t TRIBE_OTHER_TREE = 0x40;
	constexpr uintptr_t TREE_TARGET_CITY = 0x2f0;    // BehaviorTree: GameModifierAnalysis at +0x280: target city (+0x70), else player (+0x10)
	constexpr uintptr_t TREE_TARGET_PLAYER = 0x290;
	constexpr uintptr_t ANALYSIS_CITY = 0x70;
	constexpr uintptr_t ANALYSIS_PLAYER = 0x10;

	constexpr uintptr_t MANAGER_SLOTS = 0x2b48;      // int[65]: -1 = no player
	constexpr uintptr_t MANAGER_PLAYERS = 0x20;      // Player::Instance*[]
	constexpr int MAX_PLAYERS = 0x41;
	constexpr uintptr_t PLAYER_PROPERTIES = 0x528;   // Player::Instance: properties map (FAutoVariable +0x518, map at +0x10)
	constexpr uintptr_t DIPLOMACY_PLAYER = 0x90;     // Player::Diplomacy -> Player::Instance*
	constexpr uintptr_t PLAYER_ID = 0xd8;
	constexpr uintptr_t CITY_OWNER = 0xd8;

	constexpr const char* PROPERTY = "DEVCE_BARBARIAN_PEACE";

	void Create();
}
