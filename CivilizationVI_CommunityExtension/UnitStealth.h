// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// True stealth (switched on by the game capability CAPABILITY_DEVCE_UNIT_STEALTH, see Features.h; without it every hook
// gives the game's own answer). A unit with the game's hidden visibility (EFFECT_ADJUST_UNIT_HIDDEN_VISIBILITY, e.g. ABILITY_STEALTH) AND the
// unit property DEVCE_TRUE_STEALTH >= 1 is not seen by other players even from adjacent tiles or by see-hidden units. Another
// player sees it only while one of that player's units with the unit property DEVCE_STEALTH_DETECT = N (N >= 1) is within N
// tiles of it (and the tile is visible to that player as usual). Detection is per player: the stealthed unit itself is never
// changed, so a third player still cannot see it. Both properties are set with EFFECT_ADJUST_UNIT_PROPERTY (Key, Amount).
// Combat: a truly stealthed attacker or defender is seen for the combat only; afterwards the game's ranged-attack reveal
// (unit +0x718) is cleared and the local player's screen gets the unit's real state again.
//
// Hooks (all pass through for units without DEVCE_TRUE_STEALTH):
//   Map::Player::Visibility::Instance::IsVisible(Unit*)   the one "can this player see this unit" (AI targets / knowledge,
//                                                         influence map, ZOC, defenders, operations, unit moves shown to the UI)
//   Combat::Manager::IsUnitVisible(player, unit, flags)   its own copy of the test (enemy-at / ZOC / defender checks)
//   Unit::Placement::GetVisibleOpposingUnits             its own copy too (HasVisibleEnemyUnit): stealthed units are dropped
//   Unit::Placement::Set                                  when a local-player detector moves, stealthed units near its old and new
//                                                         plots whose revealed state changed get the engine's unit-visibility event
//                                                         (the UI only redraws hidden units when the engine's stealth layer changes)
//   Unit::Manager::DestroyUnit                            the same redraw when a local-player detector is removed (killed, deleted,
//                                                         delayed death); a dying unit (+0x2e8) never counts as a detector
//   Combat::Manager::ResolveCombat                        stealthed combatants visible during it; afterwards revealed cleared + redraw
//   Combat::Manager::GetBestDefender (both)               an undetected stealthed unit is no defender / blocker for the moving or
//                                                         attacking player (even with "ignore visibility"), nor for the local
//                                                         player's UI checks (war prompt); Placement::Set then displaces it to
//                                                         the nearest valid plot (IsValidLocation + Set, as ExpelFromTile)
//   Combat::Manager::IsEnemyAt                            same rule (MoveTo::Update stops before a plot with an enemy)
//   Placement::GetFriendlyUnitsOfTypeCount               an undetected stealthed unit does not use up the mover's stacking slot
//                                                         (at peace it otherwise makes the plot unreachable for the pathfinder)
//   Formation::Movement::IsSlowedByZOC (both)             zone of control: while a formation of truly stealthed units is tested,
//                                                         IsVisible (which Rules::Movement::IsInEnemyZOC asks for each enemy unit
//                                                         next to the plot) drops the enemy units whose owner has not detected it,
//                                                         so a hidden stealthed unit ignores their zones of control and a revealed
//                                                         one does not (per player).
//   District::Instance::IsDefensible                      the same for districts (walls, encampments): inside that test a
//                                                         district whose owner has not detected the formation is not defensible
//                                                         (outside it every caller gets the game's answer)
namespace UnitStealth {
	constexpr uintptr_t IS_VISIBLE_UNIT_OFFSET = 0x3578d0;           // bool Visibility::Instance::IsVisible(vis, const Unit*)
	constexpr uintptr_t COMBAT_IS_UNIT_VISIBLE_OFFSET = 0x15a770;    // bool Combat::Manager::IsUnitVisible(PlayerTypes, const Unit*, unsigned flags); 0x100 = ignore visibility
	constexpr uintptr_t GET_VISIBLE_OPPOSING_OFFSET = 0x3afe10;      // unsigned Placement::GetVisibleOpposingUnits(PlayerTypes, const ComponentIDFixedVector&, Vector<const Unit*>* out)
	constexpr uintptr_t EDIT_PLAYER_OFFSET = 0x44f00;                // Player::Instance* Context::Globals::EditPlayer(PlayerTypes)
	constexpr uintptr_t EDIT_MAP_OFFSET = 0x44d40;                   // Map::Instance* Context::Globals::EditMap()
	constexpr uintptr_t PLOT_DISTANCE_OFFSET = 0x15ec0;              // int Map::IInstance::GetPlotDistance(map, x1, y1, x2, y2) (map wrap aware)
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;
	constexpr uintptr_t PLACEMENT_SET_OFFSET = 0x3b0a70;             // int Unit::Placement::Set(unit, const PlotCoord*, unsigned, unsigned): every unit move / placement
	constexpr uintptr_t GET_LOCAL_PLAYER_OFFSET = 0x44e60;           // PlayerTypes Context::Globals::GetLocalPlayer()
	constexpr uintptr_t GET_LOCAL_VISIBILITY_OFFSET = 0x44e80;       // Visibility::Instance* Context::Globals::GetLocalPlayerVisibility()
	constexpr uintptr_t REVEALED_STATE_OFFSET = 0x357390;            // int Visibility::Instance::GetRevealedState(vis, const Unit*): 0 plot unknown, 1 hidden, 2 visible (uses IsVisible)
	constexpr uintptr_t PLAYER_MANAGER_OFFSET = 0x305dc0;            // Player::Manager* Player::Manager::Edit()
	constexpr uintptr_t EVENT_SEND_OFFSET = 0x5fb8c0;                // Reporting::Event::Send(type, const ComponentID*, int)
	constexpr uint64_t UNIT_VISIBILITY_CHANGED_EVENT = 0xc1300ee7;   //   what Unit::Instance::RestoreVisibility sends with the revealed state
	constexpr uintptr_t RESOLVE_COMBAT_OFFSET = 0x15d3d0;            // void Combat::Manager::ResolveCombat(Results*): +0 attacker, +8 defender, +0x10 third unit
	constexpr uintptr_t GET_UNIT_OFFSET = 0x66b80;                   // Unit* Unit::CManager::GetUnit(const ComponentID*)
	constexpr uintptr_t IS_DEAD_OFFSET = 0x3a4020;                   // bool Unit::Instance::IsDead(unit)
	constexpr uintptr_t BEST_DEFENDER_OFFSET = 0x159240;             // Unit* Combat::Manager::GetBestDefender(const PlotCoord*, ownerFilter, attackingPlayer, attackingUnit, flags): 0x100 = ignore visibility
	constexpr uintptr_t BEST_DEFENDER_UI_OFFSET = 0x159450;          // Unit* Combat::Manager::GetBestDefender(const PlotCoord*, ownerFilter, District*, flags): Lua callers only
	constexpr uintptr_t IS_ENEMY_AT_OFFSET = 0x15a300;               // bool Combat::Manager::IsEnemyAt(unit, const PlotCoord*): MoveTo::Update stops before an enemy
	constexpr uintptr_t FRIENDLY_COUNT_OFFSET = 0x3afc30;            // unsigned Placement::GetFriendlyUnitsOfTypeCount(unit, const ComponentIDFixedVector&, bool): stacking
	constexpr uintptr_t GET_UNITS_OFFSET = 0x56a30;                  // ComponentIDFixedVector* Map::UnitContainer::GetUnits(container, x, y, layer)
	constexpr uintptr_t MAP_UNIT_CONTAINER_SLOT = 0xb8;              //   Map::Instance vtable slot -> UnitContainer*
	constexpr uintptr_t IS_VALID_LOCATION_OFFSET = 0x3b0740;         // int Unit::Placement::IsValidLocation(Formation*, plot, flags, PlotCoord* out, int, std::function*): 2 = use *out
	constexpr uintptr_t SET_FORMATION_OFFSET = 0x3b1960;             // int Unit::Placement::Set(Formation*, plot, flags, flags2)
	constexpr uintptr_t SET_BOOL_OFFSET = 0x5102a0;                  // MoveAssignmentDo<bool>(FAutoVariable<bool>*, const bool*, bool) (as RangedAttackInto sets revealed)
	constexpr uintptr_t SLOWED_BY_ZOC_OFFSET = 0x1a8550;             // bool Formation::Movement::IsSlowedByZOC(formation, const Plot*, const Plot*, void*): MoveTo (moved into ZOC), MovementCost, pathfinder, IsInZOC
	constexpr uintptr_t SLOWED_BY_ZOC_ATTR_OFFSET = 0x1a8440;        // bool Formation::Movement::IsSlowedByZOC(formation, const Plot*, const Plot*, void*, attributes*): CalculateMovementPoints
	constexpr uintptr_t ZOC_IS_VISIBLE_CALL = 0x37863a;              //   Rules::Movement::Instance::IsInEnemyZOC: IsVisible(moving player's visibility, enemy unit)
	constexpr uintptr_t ZOC_IS_DEFENSIBLE_CALL = 0x3784fc;           //   ... and IsDefensible(district on a neighbouring plot)
	constexpr uintptr_t IS_DEFENSIBLE_OFFSET = 0x192890;             // bool District::Instance::IsDefensible(district)
	constexpr uintptr_t DISTRICT_OWNER_OFFSET = 0x191b40;            // PlayerTypes District::Instance::GetOwner(district)
	constexpr uintptr_t DESTROY_UNIT_OFFSET = 0x64fc20;              // void Unit::Manager::DestroyUnit(manager, Unit*, bool, int): every unit removal (vtable +0x60; DoDelayedDeath, Kill, combat)
	constexpr uintptr_t DO_DELAYED_DEATH_OFFSET = 0x64ffe0;          //   DoDelayedDeath: cmp byte [unit +0x2e8], 0 ... call [vtable +0x60] (layout check only)

	constexpr uintptr_t VIS_PLAYER = 0x98;           // Visibility::Instance: viewing PlayerTypes
	constexpr uintptr_t UNIT_X = 0xf8;               // Unit::Instance: plot x, y (< -9999 = off the map)
	constexpr uintptr_t UNIT_Y = 0xfc;
	constexpr uintptr_t UNIT_OWNER = 0x128;
	constexpr uintptr_t UNIT_ID = 0xb0;
	constexpr uintptr_t UNIT_PROPERTIES = 0x1f0;     //   properties Data::VariantMap (in the FAutoVariable at +0x1e0)
	constexpr uintptr_t UNIT_HIDDEN = 0x700;         //   bool: hidden visibility (the game's effect)
	constexpr uintptr_t UNIT_REVEALED = 0x718;       //   bool: revealed (set by a ranged attack, cleared at the owner's turn start)
	constexpr uintptr_t UNIT_REVEALED_VAR = 0x708;   //   its FAutoVariable
	constexpr uintptr_t UNIT_FORMATION = 0xbb8;      //   Formation::Instance*
	constexpr uintptr_t UNIT_DYING = 0x2e8;          //   bool: delayed death (Lua IsDelayedDeath), removed at the end of the batch
	constexpr uintptr_t FORMATION_OWNER = 0xd8;      // Formation::Instance: PlayerTypes
	constexpr uintptr_t FORMATION_UNIT_IDS = 0x258;  //   unit ids (uint32*), count at +0x268
	constexpr uintptr_t FORMATION_UNIT_COUNT = 0x268;
	constexpr uintptr_t PLAYER_LIST = 0xa20;          // Player::Manager: PlayerTypes* begin, end (+0xa28)
	constexpr uintptr_t PLAYER_UNITS = 0x6c8;        // Player::Instance: Player::Units*
	constexpr uintptr_t UNITS_LIST = 0xd0;           // Player::Units: list head; node +0 = Unit*, +0x10 = next
	constexpr uintptr_t VECTOR_DATA = 0x50;          // Types::Vector<const Unit*, inline 8>: data, count
	constexpr uintptr_t VECTOR_COUNT = 0x60;

	constexpr const char* STEALTH_PROPERTY = "DEVCE_TRUE_STEALTH";
	constexpr const char* DETECT_PROPERTY = "DEVCE_STEALTH_DETECT";

	void Create();
	bool Installed();   // the hooks are in place (HiddenNationality opens its scopes inside the shared ones)
}
