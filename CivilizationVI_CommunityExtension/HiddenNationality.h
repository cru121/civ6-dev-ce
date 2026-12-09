// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// Hidden nationality (switched on by the game capability CAPABILITY_DEVCE_HIDDEN_NATIONALITY, see Features.h; without it every
// hook and call-site stub gives the game's own answer). A unit with the unit property DEVCE_HIDDEN_NATIONALITY >= 1 (EFFECT_ADJUST_UNIT_PROPERTY) is treated like
// a barbarian unit by every other player: it and they can attack each other without a war, it enters closed borders, it
// shares no plot with their units and their zones of control apply to it. It cannot capture cities and is no garrison of its
// own cities (no garrison combat strength, no "city has a garrison" effects). Its owner is still shown as usual.
//
// The engine only asks "is player A at war with player B" (Player::Diplomacy::IsAtWarWith). That function is hooked and
// answers yes when one of the two players owns a hidden-nationality unit that the current question is about. Which units a
// question is about is known from:
//   scopes   hooks on functions about a moving / attacking unit (pathfinding, moves, placement, attack checks, combat, pillage)
//            put that unit's owner on a per-thread list for the duration of the call;
//   sites    call sites inside "every unit on this plot" loops (defender, enemy at plot, stacking, ZOC, AI targets) are
//            redirected through a small stub that passes the unit of the current loop step along.
// Plus: closing borders does not expel it (Player::Diplomacy::ExpelFromTerritory's plot check), Rules::Combat::CanCapture (no city capture), District::GetGarrisonedUnit / HasGarrisonedUnit (no garrison) and
// CombatManager.IsAttackChangeWarState (no "declare war?" prompt for an attack or move that involves such a unit).
namespace HiddenNationality {
	constexpr uintptr_t IS_AT_WAR_OFFSET = 0x2a7fb0;                 // bool Player::Diplomacy::IsAtWarWith(diplomacy, PlayerTypes)
	constexpr uintptr_t PLAYER_IS_AT_WAR_OFFSET = 0x2f9790;          // bool Player::Instance::IsAtWarWith(player, PlayerTypes): [player +0x6e0] -> above
	constexpr uintptr_t GENERATE_PATH_OFFSET = 0x1a7bd0;             // bool Formation::Movement::GeneratePath(Formation*, const PlotCoord&, unsigned, bool, int*)
	constexpr uintptr_t GENERATE_PATH_TO_OFFSET = 0x1a7d60;          // bool Formation::Movement::GeneratePath(ResultNodeArray*, const Formation*, const PlotCoord&, unsigned, bool, int*)
	constexpr uintptr_t FORMATION_MOVE_TO_OFFSET = 0x1a8960;         // int Formation::Movement::MoveTo(Formation*, PlotCoord, unsigned)
	constexpr uintptr_t UNIT_VALID_LOCATION_OFFSET = 0x3b01a0;       // int Unit::Placement::IsValidLocation(const Unit*, const PlotCoord&, unsigned, PlotCoord*, int, std::function)
	constexpr uintptr_t CAN_ATTACK_UNIT_UNIT_OFFSET = 0x3672a0;      // bool Rules::Combat::CanAttackTarget(rules, const Unit*, const Unit*, CombatTypes)
	constexpr uintptr_t CAN_ATTACK_DISTRICT_UNIT_OFFSET = 0x367200;  // bool Rules::Combat::CanAttackTarget(rules, const District*, const Unit*, CombatTypes)
	constexpr uintptr_t CAN_ATTACK_UNIT_DISTRICT_OFFSET = 0x367500;  // bool Rules::Combat::CanAttackTarget(rules, const Unit*, const District*, CombatTypes)
	constexpr uintptr_t CAN_CAPTURE_OFFSET = 0x3676d0;               // bool Rules::Combat::CanCapture(rules, const Unit*): melee vs district only
	constexpr uintptr_t EXPEL_TERRITORY_CHECK_OFFSET = 0x290c90;     // bool ExpelFromTerritory's plot check lambda (_Invoke_ret: tag, lambda*, Plot**, Unit**, Def**):
	                                                                 //   true = the unit must leave (plot owned by the player whose borders closed)
	constexpr uintptr_t GET_GARRISON_OFFSET = 0x1918d0;              // Unit* District::Instance::GetGarrisonedUnit(district)
	constexpr uintptr_t HAS_GARRISON_OFFSET = 0x191e00;              // bool District::Instance::HasGarrisonedUnit(district)
	constexpr uintptr_t ATTACK_CHANGE_WAR_OFFSET = 0x5aba00;         // int CombatManager.IsAttackChangeWarState(L): table of players a war would be declared on
	constexpr uintptr_t LUA_GET_UNIT_OFFSET = 0x25be0;               // Unit* Lua::Utility::GetUnitInstance(L, index)
	constexpr uintptr_t UNITS_FIND_OFFSET = 0x2c3cd0;                // Unit* Player::Units::Find(units, id)
	constexpr uintptr_t EDIT_PLAYER_OFFSET = 0x44f00;                // Player::Instance* Context::Globals::EditPlayer(PlayerTypes)
	constexpr uintptr_t GET_UNIT_OFFSET = 0x66b80;                   // Unit* Unit::CManager::GetUnit(const ComponentID*)
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;
	// Unit operations / commands with the unit as 2nd argument (this, unit, ...): pillage and plunder ask about war too.
	constexpr uintptr_t PILLAGE_CAN_START_OFFSET = 0x66d8e0;
	constexpr uintptr_t PILLAGE_XP2_CAN_START_OFFSET = 0x74c1e0;
	constexpr uintptr_t PILLAGE_ROUTE_CAN_START_OFFSET = 0x66e360;
	constexpr uintptr_t PLUNDER_XP2_CAN_START_OFFSET = 0x5e29d0;
	constexpr uintptr_t PLUNDER_XP2_START_OFFSET = 0x5e2e20;

	constexpr uintptr_t DIPLOMACY_PLAYER = 0x90;     // Player::Diplomacy: Player::Instance*
	constexpr uintptr_t PLAYER_ID = 0xd8;            // Player::Instance: PlayerTypes
	constexpr uintptr_t PLAYER_UNITS = 0x6c8;        // Player::Instance: Player::Units*
	constexpr uintptr_t UNIT_OWNER = 0x128;
	constexpr uintptr_t UNIT_PROPERTIES = 0x1f0;     // properties Data::VariantMap (in the FAutoVariable at +0x1e0)
	constexpr uintptr_t FORMATION_OWNER = 0xd8;      // Formation::Instance: PlayerTypes, unit ids, unit count
	constexpr uintptr_t FORMATION_UNIT_IDS = 0x258;
	constexpr uintptr_t FORMATION_UNIT_COUNT = 0x268;

	constexpr const char* PROPERTY = "DEVCE_HIDDEN_NATIONALITY";

	void Create();
	bool Ready();

	// For hooks another feature already installed on shared engine functions (UnitStealth: GetBestDefender, IsEnemyAt,
	// GetFriendlyUnitsOfTypeCount, ResolveCombat): while alive, war questions about these units' owners count them in.
	class UnitScope {
	public:
		explicit UnitScope(const void* a, const void* b = nullptr, const void* c = nullptr);
		~UnitScope();
		UnitScope(const UnitScope&) = delete;
		UnitScope& operator=(const UnitScope&) = delete;
	private:
		int pushed_ = 0;
	};
	void NoteDefender(const void* unit);   // a GetBestDefender result (only recorded inside IsAttackChangeWarState)
}
