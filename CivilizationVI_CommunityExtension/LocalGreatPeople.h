// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// Local great people. In a game with the capability CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE great person points are earned
// per city instead of per player, and a city that reaches a threshold spawns that great person itself.
//
// Points. Every turn each class's points are worked out the game's way (Player::GreatPeoplePoints::CalculatePointsPerTurn)
// and split by city: what the city's districts, citizens in districts and buildings give (district and city % included),
// plus the city's happiness bonus, then the player's % bonus for the class. Player-level flat bonuses go to the capital.
// One-off points (district projects such as Campus Research Grants go to the project's city; combat, Lua
// ChangePointsTotal and anything else go to the capital). The player's own point totals stay at 0, so the base
// "recruit at the cost" never happens.
//
// Threshold of a class in a city = the class's current candidate's cost (the base game's recruit cost: era cost, game
// speed) + DevCE_GreatPeopleThresholds.Threshold for the number already earned (Standard speed values, scaled by game
// speed; past the last row the last step repeats). A class with no candidate the player can earn has no threshold.
//
// Without CAPABILITY_DEVCE_CHANCE_GREAT_PEOPLE each class counts separately: a class's points reaching its threshold
// spawn its candidate in the city; that class's points go to 0 and its earned count goes up, other classes keep theirs.
//
// With CAPABILITY_DEVCE_CHANCE_GREAT_PEOPLE the city has one earned count. When the city's total points (all classes)
// reach the lowest threshold among the classes it has points in, those classes roll: chance = their points / the
// points of all classes still in the running. A class that loses drops out until the next great person; the next
// threshold up rolls next, and the last class left is certain. On a great person all points go to 0.
//
// City properties (whole numbers; points are FixedPoint: 256 = 1 point):
//   DEVCE_LGP_POINTS_<GreatPersonClassType>   points of that class
//   DEVCE_LGP_EARNED_<GreatPersonClassType>   great people of that class earned (per-class mode)
//   DEVCE_LGP_EARNED                          great people earned (chance mode)
//   DEVCE_LGP_FAILED                          chance mode: bit per class index that lost its roll this round
//
// The great person spawns in the city (land classes; sea classes use the game's usual harbour choice).
//
// Buying (city purchase list, gold or faith, never production):
//   per-class mode  each class's great person unit (GreatPersonClasses.UnitType) whose class has a candidate the player can
//                   earn; price from the points the city still needs for that class's threshold;
//   chance mode     the unit UNIT_DEVCE_GREAT_PERSON (defined by the schema mod): the class is rolled like the ladder
//                   (classes still in the running, weighted by the city's points; evenly when it has none); price from
//                   the points the city still needs for the expected threshold (the thresholds weighted the same way).
// Price = base + per missing whole point (GlobalParameters DEVCE_GREAT_PERSON_PURCHASE_GOLD_BASE / _GOLD_PER_POINT /
// _FAITH_BASE / _FAITH_PER_POINT, default 200 / 15 / 150 / 10, as the base game's patronage), minus the player's patronage
// discount %. A purchase counts as earning: the same resets and counters as reaching the threshold.
// The AI buys the cheapest one it can afford (gold within its economic budget, faith below its balance), replacing its
// patronage (AI::Economic / AI::Religious::PurchaseGreatPeople) while the capability is on.
namespace LocalGreatPeople {
	// hooks
	constexpr uintptr_t GPP_DO_TURN_OFFSET = 0x2e2f80;           // void Player::GreatPeoplePoints::DoTurn(gpp)
	constexpr uintptr_t GPP_CHANGE_TOTAL_OFFSET = 0x2e2bc0;      // void Player::GreatPeoplePoints::ChangePointsTotal(gpp, GreatPersonClassTypes, const FixedPointT<8>*)
	constexpr uintptr_t GPP_PROJECT_OFFSET = 0x2e3750;           // void Player::GreatPeoplePoints::OnProjectAdvanced(gpp, ProjectTypes, city id, ...)
	constexpr uintptr_t SPAWN_LOCATION_OFFSET = 0x20c6a0;        // PlotCoord* Game::GreatPeople::GetBestSpawnLocation(gp, PlotCoord* out, GreatPersonClassTypes, PlayerTypes)
	constexpr uintptr_t BUILD_CLASSES_OFFSET = 0x75da80;         // BuildCollection<GreatPersonClass>(builder, collection); builder +0 = IDatabaseConnection1*
	// calls
	constexpr uintptr_t GPP_CALCULATE_OFFSET = 0x2e20b0;         // FixedPointT<8>* CalculatePointsPerTurn(gpp, FixedPointT<8>* out, GreatPersonClassTypes)
	constexpr uintptr_t CITY_HAPPINESS_OFFSET = 0x1240c0;        // int City::Growth::GetHappiness(growth = city +0x970)
	constexpr uintptr_t CITY_HAPPY_GPP_OFFSET = 0x132a90;        // FixedPointT<8>* City::Instance::GetCityHappinessGreatPersonModifier(city, out, HappinessTypes, GreatPersonClassTypes)
	constexpr uintptr_t GET_CAPITAL_OFFSET = 0x265430;           // City* Player::Cities::GetCapitalCity(cities)
	constexpr uintptr_t FIND_BY_ID_OFFSET = 0x2c3cd0;            // object* <collection>::Find(collection, id) (Player::Cities too)
	constexpr uintptr_t GREAT_PEOPLE_GET_OFFSET = 0x20b020;      // Game::GreatPeople* Game::GreatPeople::Get()
	constexpr uintptr_t AVAILABLE_BY_CLASS_OFFSET = 0x20c5c0;    // GreatPersonIndividualTypes GetAvailablePersonByClass(gp, class), -1 = none
	constexpr uintptr_t RECRUIT_COST_OFFSET = 0x20d1e0;          // int GetRecruitCost(gp, player, individual): 0x7fffffff when the player can never earn it
	constexpr uintptr_t AWARD_BY_CLASS_OFFSET = 0x2096d0;        // bool AwardFreePersonByClass(gp, player, class)
	constexpr uintptr_t RAND_NUM_OFFSET = 0xe4190;               // unsigned short Game::Instance::GetRandNum(game, unsigned short range, const char* log)
	constexpr uintptr_t CURRENT_GAME_OFFSET = 0xb8aa68;          // Game::Instance* Context::Globals::ms_pkCurrentGame
	constexpr uintptr_t ECONOMIC_GET_OFFSET = 0x3707f0;          // Rules::Economic::Instance* Rules::Economic::Get()
	constexpr uintptr_t ADJUST_FOR_SPEED_OFFSET = 0x36efb0;      // int AdjustForGameSpeed(rules, int)
	constexpr uintptr_t CLASS_DEFINITIONS_OFFSET = 0x7d0d80;     // collection* Definitions::GetGreatPersonClassDefinitions(): +0 begin, +8 end
	constexpr uintptr_t NAME_TO_DOMAIN_OFFSET = 0x7d8a60;        // DomainTypes Definition::Utility::NameToDomainType(hash): 2 = land
	constexpr uintptr_t PROPERTY_EDIT_OFFSET = 0x72a960;         // VariantMap* FAutoVariable<VariantMap>::edit(var)
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;
	// purchases
	constexpr uintptr_t UNIT_PURCHASE_COST_OFFSET = 0x1216a0;    // int City::Gold::GetUnitPurchaseCost(gold, YieldTypes, UnitTypes, MilitaryFormationTypes); gold +0 = City*
	constexpr uintptr_t XP2_PURCHASE_CAN_START_OFFSET = 0x74ef80; // bool City::Commands::XP2::Purchase::CanStart(handler, city, district, const Command&, bool, results) (hooked through PurchaseCanStartHook)
	constexpr uintptr_t XP2_PURCHASE_START_OFFSET = 0x74f6c0;    // void City::Commands::XP2::Purchase::Start(handler, city, district, const Command&)
	constexpr uintptr_t AI_ECONOMIC_BUY_OFFSET = 0x458110;       // void AI::Economic::PurchaseGreatPeople(economic)
	constexpr uintptr_t AI_RELIGIOUS_BUY_OFFSET = 0x4edf70;      // void AI::Religious::PurchaseGreatPeople(religious)
	constexpr uintptr_t CHANGE_GOLD_OFFSET = 0x342ba0;           // void Player::Treasury::ChangeGoldBalance(treasury, const FixedPointT<8>*)
	constexpr uintptr_t CHANGE_FAITH_OFFSET = 0x313120;          // void Player::Religion::ChangeFaithBalance(religion, const FixedPointT<8>*)
	constexpr uintptr_t PATRONAGE_DISCOUNT_OFFSET = 0x2e33c0;    // int Player::GreatPeoplePoints::GetPatronageDiscountPercent(gpp, YieldTypes)
	constexpr uintptr_t IS_HUMAN_OFFSET = 0x2f9830;              // bool Player::Instance::IsHuman(player)
	constexpr uintptr_t MOVE_ASSIGN_OFFSET = 0x64a700;           // MoveAssignmentDo(FAutoVariable<int-sized>*, const int*, uint8): the AI's spent-gold write
	constexpr uintptr_t EDIT_PLAYER_OFFSET = 0x44f00;            // Player::Instance* Context::Globals::EditPlayer(PlayerTypes)
	constexpr uintptr_t YIELD_GOLD_GLOBAL = 0xb8f650;            // int YIELD_GOLD (YieldTypes, set when the database loads)
	constexpr uintptr_t YIELD_FAITH_GLOBAL = 0xb8f65c;

	// layout
	constexpr uintptr_t GPP_PLAYER = 0x298;          // Player::GreatPeoplePoints: Player::Instance*
	constexpr uintptr_t GPP_PER_TURN = 0xc0;         // FAutoVariable: points per turn per class (FixedPoint vector), shown by the UI
	constexpr uintptr_t GPP_FLAT_BEGIN = 0xf8;       // flat points per turn per class: FixedPoint vector begin / end
	constexpr uintptr_t GPP_FLAT_END = 0x100;
	constexpr uintptr_t PLAYER_ID = 0xd8;
	constexpr uintptr_t PLAYER_CITIES = 0x6d0;       // Player::Cities*: list +0xd0 (node[0] city, node[2] next)
	constexpr uintptr_t CITIES_LIST = 0xd0;
	constexpr uintptr_t CITY_PLOT = 0xc0;            // PlotCoord (int x, int y)
	constexpr uintptr_t CITY_GROWTH = 0x970;
	constexpr uintptr_t CITY_PROPERTY_VAR = 0x190;   // FAutoVariable<VariantMap>; the map itself at +0x1a0
	constexpr uintptr_t CITY_PROPERTIES = 0x1a0;
	constexpr uintptr_t CITY_AI_BUILD = 0x1948;      // AI::CityBuild*: per-class city points (pseudo-yield VariantMap) written by CalculatePointsPerTurn
	constexpr uintptr_t AI_BUILD_PSEUDO_DATA = 0x640;
	constexpr uintptr_t AI_BUILD_PSEUDO_SIZE = 0x650;
	constexpr uintptr_t AI_BUILD_PSEUDO_DEFAULT = 0x658;
	constexpr uintptr_t CLASS_DEF_PSEUDO_YIELD = 0x90; // GreatPersonClass definition: PseudoYield definition* (+0x14 index)
	constexpr uintptr_t CLASS_DEF_UNIT = 0x98;         // Unit definition* (+0x1c domain hash)

	// purchase command parameters (handler vtable +0x40 maps Command +8 to them)
	constexpr uintptr_t HANDLER_VT_PARAMETERS = 0x40;
	constexpr uintptr_t PARAM_KIND = 0x18;           // 0 unit
	constexpr uintptr_t PARAM_TYPE = 0x1c;           // UnitTypes
	constexpr uintptr_t PARAM_YIELD = 0x24;          // YieldTypes
	constexpr uintptr_t CITY_OWNER = 0xd8;
	constexpr uintptr_t PLAYER_GPP = 0x740;          // Player::GreatPeoplePoints*
	constexpr uintptr_t PLAYER_RELIGION = 0x720;     // Player::Religion*: faith balance +0xb0 (FixedPoint)
	constexpr uintptr_t PLAYER_TREASURY = 0x780;     // Player::Treasury*: gold balance +0xa8 (FixedPoint)
	constexpr uintptr_t RELIGION_FAITH = 0xb0;
	constexpr uintptr_t TREASURY_GOLD = 0xa8;
	constexpr uintptr_t AI_PLAYER = 0x98;            // AI::Economic / AI::Religious: Player::Instance*
	constexpr uintptr_t AI_ECONOMIC_BUDGET = 0x220;  // FAutoVariable: edit() +0x20 -> { int reserve; ...; int available at +0xc } (FixedPoint)
	constexpr uintptr_t AI_ECONOMIC_SPENT = 0x110;   // FAutoVariable<int>: value at +0x10

	constexpr const char* GENERIC_UNIT = "UNIT_DEVCE_GREAT_PERSON";
	constexpr const char* LOCAL_CAPABILITY = "CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE";
	constexpr const char* CHANCE_CAPABILITY = "CAPABILITY_DEVCE_CHANCE_GREAT_PEOPLE";

	void Create();
}
