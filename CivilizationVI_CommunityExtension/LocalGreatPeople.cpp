// SPDX-License-Identifier: AGPL-3.0-only
// Licensed under the GNU Affero General Public License v3.0 (see LICENSE.txt).
#include "LocalGreatPeople.h"
#include "Features.h"
#include "PurchaseCanStartHook.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace LocalGreatPeople {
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
	static int CityProperty(const void* o, uint32_t key) { return o != nullptr ? VariantInt((const char*)o + CITY_PROPERTIES, key) : 0; }

	typedef void(__fastcall* DoTurnFn)(void* gpp);
	typedef void(__fastcall* ChangeTotalFn)(void* gpp, int greatPersonClass, const int* delta);
	typedef void(__fastcall* ProjectFn)(void* gpp, uintptr_t project, uintptr_t cityId, uintptr_t a4, uintptr_t a5, uintptr_t a6);
	typedef int* (__fastcall* SpawnLocationFn)(void* gp, int* out, int greatPersonClass, int player);
	typedef void(__fastcall* BuildCollectionFn)(void* builder, void* collection);
	typedef int* (__fastcall* CalculateFn)(void* gpp, int* out, int greatPersonClass);
	typedef int(__fastcall* HappinessFn)(void* growth);
	typedef int* (__fastcall* HappyGppFn)(void* city, int* out, int happiness, int greatPersonClass);
	typedef void* (__fastcall* GetCapitalFn)(void* cities);
	typedef void* (__fastcall* FindByIdFn)(void* collection, uint32_t id);
	typedef void* (__fastcall* GreatPeopleGetFn)();
	typedef int(__fastcall* AvailableFn)(void* gp, int greatPersonClass);
	typedef int(__fastcall* RecruitCostFn)(void* gp, int player, int individual);
	typedef bool(__fastcall* AwardFn)(void* gp, int player, int greatPersonClass);
	typedef unsigned short(__fastcall* RandNumFn)(void* game, unsigned short range, const char* log);
	typedef void* (__fastcall* EconomicGetFn)();
	typedef int(__fastcall* AdjustForSpeedFn)(void* rules, int value);
	typedef void* (__fastcall* ClassDefinitionsFn)();
	typedef int(__fastcall* NameToDomainFn)(int hash);
	typedef void* (__fastcall* PropertyEditFn)(void* variable);
	typedef void(__fastcall* VariantSetIntFn)(void* map, uint32_t key, int value);
	typedef int(__fastcall* UnitCostFn)(void* gold, int yield, int unit, int formation);
	typedef bool(__fastcall* CanStartFn)(void* handler, void* city, void* district, void* command, bool flag, void* results);
	typedef void(__fastcall* StartFn)(void* handler, void* city, void* district, void* command);
	typedef void(__fastcall* AiBuyFn)(void* ai);
	typedef void(__fastcall* ChangeBalanceFn)(void* owner, const int* delta);
	typedef int(__fastcall* DiscountFn)(void* gpp, int yield);
	typedef bool(__fastcall* IsHumanFn)(void* player);
	typedef void(__fastcall* MoveAssignFn)(void* variable, const int* value, uint8_t low);
	typedef void* (__fastcall* EditPlayerFn)(int player);
	typedef void* (__fastcall* ParametersFn)(void* handler, void* raw);
	// Database::IDatabaseConnection1 / IDatabaseQuery1
	typedef void* (__fastcall* DbPrepareFn)(void* connection, const char* sql, int length);   // +0x18
	typedef void(__fastcall* DbReleaseFn)(void* query);                                        // +0x08
	typedef bool(__fastcall* DbStepFn)(void* query);                                           // +0x20
	typedef void(__fastcall* DbResetFn)(void* query);                                          // +0x38
	typedef const char* (__fastcall* DbTextFn)(void* query, int column);                       // +0xf0
	typedef int(__fastcall* DbIntFn)(void* query, int column);                                 // +0x110

	static DoTurnFn orig_DoTurn;
	static ChangeTotalFn orig_ChangeTotal;
	static ProjectFn orig_Project;
	static SpawnLocationFn orig_SpawnLocation;
	static BuildCollectionFn orig_BuildClasses;
	static CalculateFn Calculate;
	static HappinessFn Happiness;
	static HappyGppFn HappyGpp;
	static GetCapitalFn GetCapital;
	static FindByIdFn FindById;
	static GreatPeopleGetFn GreatPeopleGet;
	static AvailableFn Available;
	static RecruitCostFn RecruitCost;
	static AwardFn AwardByClass;
	static RandNumFn RandNum;
	static EconomicGetFn EconomicGet;
	static AdjustForSpeedFn AdjustForSpeed;
	static ClassDefinitionsFn ClassDefinitions;
	static NameToDomainFn NameToDomain;
	static PropertyEditFn PropertyEdit;
	static UnitCostFn orig_UnitCost;
	static StartFn orig_Start;
	static AiBuyFn orig_AiGold, orig_AiFaith;
	static ChangeBalanceFn ChangeGold, ChangeFaith;
	static DiscountFn PatronageDiscount;
	static IsHumanFn IsHuman;
	static MoveAssignFn MoveAssign;
	static EditPlayerFn EditPlayer;
	static const int* gYieldGold = nullptr;
	static const int* gYieldFaith = nullptr;
	static bool gOk = false;

	struct ClassInfo { std::string type; uint32_t pointsKey; uint32_t earnedKey; };
	static std::vector<ClassInfo> gClasses;                  // by GreatPersonClassTypes index
	static std::vector<std::pair<int, int>> gThresholds;     // (Earned, Threshold), Standard speed, sorted by Earned
	static uint32_t gEarnedKey = 0, gFailedKey = 0;

	static std::vector<int> gUnitClass;                      // UnitTypes index -> class index (the class's great person unit), else -1
	static int gGenericUnit = -1;                            // UNIT_DEVCE_GREAT_PERSON
	struct Prices { int goldBase, goldPerPoint, faithBase, faithPerPoint; };
	static Prices gPrices = { 200, 15, 150, 10 };

	static thread_local void* gProjectCity = nullptr;        // inside OnProjectAdvanced: the project's city
	static thread_local void* gSpawnCity = nullptr;          // inside our award: the city the great person spawns in

	constexpr int NO_COST = 0x7fffffff;
	constexpr int ONE = 256;                                 // FixedPointT<8>
	constexpr int MAX_CHANCE_CLASSES = 31;                   // DEVCE_LGP_FAILED is a bit mask

	static const Check kChecks[] = {
		{ "Player::GreatPeoplePoints::DoTurn", GPP_DO_TURN_OFFSET, { 0x40, 0x56, 0x48, 0x83, 0xec, 0x40, 0x48, 0x8b, 0xf1, 0x48, 0x8b, 0x89, 0x98, 0x02, 0x00, 0x00 }, 16 },
		{ "Player::GreatPeoplePoints::ChangePointsTotal", GPP_CHANGE_TOTAL_OFFSET, { 0x85, 0xd2, 0x78, 0x71, 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48 }, 16 },
		{ "Player::GreatPeoplePoints::OnProjectAdvanced", GPP_PROJECT_OFFSET, { 0x40, 0x53, 0x56, 0x57, 0x41, 0x57, 0x48, 0x83, 0xec, 0x48, 0x41, 0x8b, 0xf8, 0x8b, 0xda, 0x4c }, 16 },
		{ "OnProjectAdvanced: city = Find(player +0x6d0, r8d)", 0x2e379f, { 0x48, 0x8b, 0x88, 0xd0, 0x06, 0x00, 0x00, 0xe8, 0x25, 0x05, 0xfe, 0xff }, 12 },
		{ "Game::GreatPeople::GetBestSpawnLocation", SPAWN_LOCATION_OFFSET, { 0x40, 0x53, 0x41, 0x54, 0x41, 0x56, 0x48, 0x83, 0xec, 0x40, 0x45, 0x8b, 0xf1, 0x41, 0x8b, 0xd8 }, 16 },
		{ "BuildCollection<GreatPersonClass>", BUILD_CLASSES_OFFSET, { 0x40, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0x5c, 0x24, 0x30, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 16 },
		{ "BuildCollection<GreatPersonClass>: builder +0 = connection", BUILD_CLASSES_OFFSET + 0x17, { 0x48, 0x8b, 0x09, 0x48, 0x8b, 0xf2 }, 6 },
		{ "Player::GreatPeoplePoints::CalculatePointsPerTurn", GPP_CALCULATE_OFFSET, { 0x44, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x53 }, 16 },
		{ "City::Growth::GetHappiness", CITY_HAPPINESS_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x01, 0x48, 0x8b, 0xf9 }, 16 },
		{ "City::Instance::GetCityHappinessGreatPersonModifier", CITY_HAPPY_GPP_OFFSET, { 0x4c, 0x8b, 0x91, 0x28, 0x07, 0x00, 0x00, 0x48, 0x8b, 0x81, 0x20, 0x07, 0x00, 0x00, 0xc7, 0x02 }, 16 },
		{ "Player::Cities::GetCapitalCity", GET_CAPITAL_OFFSET, { 0x48, 0x8b, 0x89, 0xd0, 0x00, 0x00, 0x00, 0x48, 0x85, 0xc9, 0x74, 0x19 }, 12 },
		{ "Find by id", FIND_BY_ID_OFFSET, { 0x83, 0xfa, 0xff, 0x74, 0x3d, 0x4c, 0x8b, 0x91, 0x98, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x81, 0xa0 }, 16 },
		{ "Game::GreatPeople::Get", GREAT_PEOPLE_GET_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x8b, 0x1d }, 8 },
		{ "Game::GreatPeople::GetAvailablePersonByClass", AVAILABLE_BY_CLASS_OFFSET, { 0x44, 0x8b, 0xca, 0x4c, 0x8b, 0xd1, 0x85, 0xd2, 0x78, 0x55, 0x4c, 0x8b, 0x81, 0x08, 0x01, 0x00 }, 16 },
		{ "Game::GreatPeople::GetRecruitCost", RECRUIT_COST_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x45, 0x33, 0xc9, 0x41, 0x8b, 0xd8 }, 16 },
		{ "Game::GreatPeople::AwardFreePersonByClass", AWARD_BY_CLASS_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48 }, 16 },
		{ "Game::Instance::GetRandNum", RAND_NUM_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x81, 0xc1, 0xe0, 0x00, 0x00 }, 16 },
		{ "GrantPerson: ms_pkCurrentGame", 0x20d311, { 0x48, 0x8b, 0x05, 0x50, 0xd7, 0x97, 0x00 }, 7 },
		{ "Rules::Economic::Get", ECONOMIC_GET_OFFSET, { 0x48, 0x8b, 0x05, 0x71, 0xda, 0x81, 0x00, 0xc3 }, 8 },
		{ "Rules::Economic::Instance::AdjustForGameSpeed(int)", ADJUST_FOR_SPEED_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0xc1, 0xe2, 0x08, 0x4c, 0x8d, 0x44, 0x24, 0x38, 0x89, 0x54, 0x24, 0x38 }, 16 },
		{ "Definitions::GetGreatPersonClassDefinitions", CLASS_DEFINITIONS_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0xe8 }, 5 },
		{ "Definition::Utility::NameToDomainType", NAME_TO_DOMAIN_OFFSET, { 0x81, 0xf9, 0xac, 0xba, 0xe1, 0xb6, 0x74, 0x35 }, 8 },
		{ "FAutoVariable<VariantMap>::edit", PROPERTY_EDIT_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b, 0x41, 0x08, 0x48, 0x8b, 0xd9, 0x48, 0x85, 0xc0 }, 16 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
		// layout
		{ "GetCachedPointsPerTurn: player flat bonus vector +0xf8 / +0x100", 0x2e31bb, { 0x49, 0x8b, 0x87, 0x00, 0x01, 0x00, 0x00, 0x49, 0x2b, 0x87, 0xf8, 0x00, 0x00, 0x00 }, 14 },
		{ "CalculatePointsPerTurn: city AI build +0x1948", 0x2e243c, { 0x49, 0x83, 0xbd, 0x48, 0x19, 0x00, 0x00, 0x00 }, 8 },
		{ "GetCachedPointsPerTurn: city AI build +0x1948", 0x2e3158, { 0x48, 0x8b, 0x86, 0x48, 0x19, 0x00, 0x00 }, 7 },
		{ "GetCachedPointsPerTurn: pseudo-yield size +0x650", 0x2e3163, { 0x3b, 0x88, 0x50, 0x06, 0x00, 0x00 }, 6 },
		{ "GetCachedPointsPerTurn: pseudo-yield data +0x640", 0x2e316b, { 0x48, 0x8b, 0x80, 0x40, 0x06, 0x00, 0x00 }, 7 },
		{ "GetCachedPointsPerTurn: pseudo-yield default +0x658", 0x2e3178, { 0x48, 0x05, 0x58, 0x06, 0x00, 0x00 }, 6 },
		{ "GetCachedPointsPerTurn: happiness growth +0x970", 0x2e3182, { 0x48, 0x8d, 0x8e, 0x70, 0x09, 0x00, 0x00 }, 7 },
		{ "AdjustCityProperty::Apply: city properties +0x190", 0x8b4235, { 0x48, 0x8d, 0x8a, 0x90, 0x01, 0x00, 0x00 }, 7 },
		{ "AdjustCityProperty::Apply: set int = vtable +0x130", 0x8b4289, { 0x41, 0xff, 0x91, 0x30, 0x01, 0x00, 0x00 }, 7 },
		{ "Lua City:GetProperty: properties +0x1a0", 0x6c92de, { 0x4c, 0x8d, 0x80, 0xa0, 0x01, 0x00, 0x00 }, 7 },
		{ "GetBestSpawnLocation: city plot +0xc0", 0x20c77d, { 0x48, 0x8b, 0x87, 0xc0, 0x00, 0x00, 0x00 }, 7 },
		{ "DoTurn: per-turn points cache +0xc0", 0x2e3037, { 0x48, 0x8d, 0x8e, 0xc0, 0x00, 0x00, 0x00 }, 7 },
		// purchases
		{ "City::Gold::GetUnitPurchaseCost", UNIT_PURCHASE_COST_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x6c, 0x24, 0x18, 0x56, 0x41, 0x56, 0x41, 0x57, 0x48 }, 16 },
		{ "Treasury::CanAffordUnit: city gold +0x8b8 -> GetUnitPurchaseCost, balance +0xa8", 0x342b56, { 0x48, 0x8d, 0x88, 0xb8, 0x08, 0x00, 0x00, 0x44, 0x8b, 0xcf, 0x44, 0x8b, 0xc6, 0xe8, 0x38, 0xeb }, 16 },
		// XP2 Purchase::CanStart is hooked through PurchaseCanStartHook (shared with gold purchase unlocks), which checks its first bytes
		{ "XP2 Purchase::CanStart: parameters from Command +8 (vtable +0x40)", XP2_PURCHASE_CAN_START_OFFSET + 0x22, { 0x49, 0x8b, 0x51, 0x08, 0xff, 0x50, 0x40 }, 7 },
		{ "City::Commands::XP2::Purchase::Start", XP2_PURCHASE_START_OFFSET, { 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x4c, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48 }, 16 },
		{ "XP2 Purchase::Start: kind +0x18 (0 = unit)", 0x74f747, { 0x41, 0x8b, 0x4d, 0x18, 0x48, 0x8b, 0xf8, 0x85, 0xc9, 0x0f, 0x85, 0x05, 0x01, 0x00, 0x00 }, 15 },
		{ "XP2 Purchase::Start: unit +0x1c", 0x74f756, { 0x4d, 0x63, 0x75, 0x1c }, 4 },
		{ "XP2 Purchase::CanStart: yield +0x24 vs YIELD_GOLD", 0x74f017, { 0x8b, 0x47, 0x24, 0x3b, 0x05, 0x30, 0x06, 0x44, 0x00 }, 9 },
		{ "XP1 Purchase::Start: treasury +0x780, religion +0x720", 0x71c450, { 0x4c, 0x8b, 0xb8, 0x80, 0x07, 0x00, 0x00, 0x48, 0x8b, 0x80, 0x20, 0x07, 0x00, 0x00 }, 14 },
		{ "Player::Treasury::ChangeGoldBalance: balance +0xa8", CHANGE_GOLD_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x44, 0x8b, 0x02, 0x4c, 0x8b, 0xc9, 0x8b, 0x91, 0xa8, 0x00, 0x00, 0x00 }, 16 },
		{ "Player::Religion::ChangeFaithBalance: balance +0xb0", CHANGE_FAITH_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x44, 0x8b, 0x02, 0x4c, 0x8b, 0xc9, 0x8b, 0x91, 0xb0, 0x00, 0x00, 0x00 }, 16 },
		{ "GetPatronageDiscountPercent", PATRONAGE_DISCOUNT_OFFSET, { 0x4c, 0x8b, 0xc1, 0x85, 0xd2, 0x78, 0x23, 0x48, 0x8b, 0x81, 0x90, 0x01, 0x00, 0x00 }, 14 },
		{ "GetPatronizeCost: GetPatronageDiscountPercent(player +0x740, yield)", 0x20d125, { 0x49, 0x8b, 0x8f, 0x40, 0x07, 0x00, 0x00, 0x8b, 0xd6, 0xe8, 0x8d, 0x62, 0x0d, 0x00 }, 14 },
		{ "Player::Instance::IsHuman", IS_HUMAN_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0x8b, 0x91, 0xd8, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x0d }, 13 },
		{ "MoveAssignmentDo (int)", MOVE_ASSIGN_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b, 0x41, 0x08 }, 14 },
		{ "Globals::EditPlayer", EDIT_PLAYER_OFFSET, { 0x8b, 0xd1, 0x48, 0x8b, 0x0d }, 5 },
		{ "AI::Economic::PurchaseGreatPeople", AI_ECONOMIC_BUY_OFFSET, { 0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c }, 16 },
		{ "AI Economic: budget = edit(+0x220) +0x20, available +0xc", 0x458134, { 0x48, 0x81, 0xc1, 0x20, 0x02, 0x00, 0x00, 0xe8, 0x20, 0x28, 0x2d, 0x00, 0x49, 0x8d, 0x8d, 0x20 }, 16 },
		{ "AI Economic: budget pointer +0x20, available +0xc", 0x458147, { 0x48, 0x8b, 0x40, 0x20, 0x48, 0x83, 0xc0, 0x0c }, 8 },
		{ "AI Economic: spent = +0x110 (value +0x10)", 0x45845f, { 0x49, 0x8d, 0x8d, 0x10, 0x01, 0x00, 0x00, 0x41, 0x8b, 0x00, 0x2b, 0xc6, 0x85, 0xc0 }, 14 },
		{ "AI::Religious::PurchaseGreatPeople", AI_RELIGIOUS_BUY_OFFSET, { 0x40, 0x55, 0x41, 0x55, 0x48, 0x8d, 0x6c, 0x24, 0x88, 0x48, 0x81, 0xec, 0x78, 0x01, 0x00, 0x00 }, 16 },
		{ "AI Religious: player +0x98, IsHuman", 0x4edf83, { 0x48, 0x8b, 0x89, 0x98, 0x00, 0x00, 0x00, 0xe8, 0xa1, 0xb8, 0xe0, 0xff }, 12 },
		{ "AI Religious: YIELD_FAITH", 0x4ee054, { 0x44, 0x8b, 0x0d, 0x01, 0x16, 0x6a, 0x00 }, 7 },
	};

	// ---- small helpers ----------------------------------------------------------------------------------------------------
	// CAPABILITY_DEVCE_LOCAL_GREAT_PEOPLE / CAPABILITY_DEVCE_CHANCE_GREAT_PEOPLE (Features.h), read once per game
	static bool Has(Features::Id id) {
		return Features::On(id);
	}

	static void CitySet(void* city, uint32_t key, int value) {
		void* map = PropertyEdit((char*)city + CITY_PROPERTY_VAR);
		if (map != nullptr) ((VariantSetIntFn)(*(void***)map)[0x130 / 8])(map, key, value);
	}

	static int PlayerId(void* player) { return *(const int*)((char*)player + PLAYER_ID); }
	static void* Cities(void* player) { return *(void**)((char*)player + PLAYER_CITIES); }

	template <typename F> static void ForEachCity(void* player, F f) {
		void* cities = Cities(player);
		if (cities == nullptr) return;
		for (void** node = *(void***)((char*)cities + CITIES_LIST); node != nullptr; node = (void**)node[2])
			if (node[0] != nullptr) f(node[0]);
	}

	static void* ClassDefinition(int greatPersonClass) {
		void* defs = ClassDefinitions();
		if (defs == nullptr || greatPersonClass < 0) return nullptr;
		void** begin = *(void***)defs;
		void** end = *(void***)((char*)defs + 8);
		if (begin == nullptr || (size_t)greatPersonClass >= (size_t)(end - begin)) return nullptr;
		return begin[greatPersonClass];
	}

	static int PseudoYieldIndex(int greatPersonClass) {
		const char* def = (const char*)ClassDefinition(greatPersonClass);
		const char* pseudo = def != nullptr ? *(const char* const*)(def + CLASS_DEF_PSEUDO_YIELD) : nullptr;
		return pseudo != nullptr ? *(const int*)(pseudo + 0x14) : -1;
	}

	static bool IsLandClass(int greatPersonClass) {
		const char* def = (const char*)ClassDefinition(greatPersonClass);
		const char* unit = def != nullptr ? *(const char* const*)(def + CLASS_DEF_UNIT) : nullptr;
		return unit != nullptr && NameToDomain(*(const int*)(unit + 0x1c)) == 2;
	}

	// The city's own points of a class from the cache CalculatePointsPerTurn just filled (districts, citizens, buildings, city %).
	static int CachedCityPoints(void* city, int pseudoIndex) {
		const char* build = *(const char* const*)((char*)city + CITY_AI_BUILD);
		if (build == nullptr) return 0;
		const int size = *(const int*)(build + AI_BUILD_PSEUDO_SIZE);
		if (pseudoIndex < 0 || pseudoIndex >= size) return *(const int*)(build + AI_BUILD_PSEUDO_DEFAULT);
		return (*(const int* const*)(build + AI_BUILD_PSEUDO_DATA))[pseudoIndex];
	}

	static int ClassCount() { return (int)gClasses.size(); }

	static void AddPoints(void* city, int greatPersonClass, int fixedPoints) {
		if (city == nullptr || fixedPoints == 0 || greatPersonClass < 0 || greatPersonClass >= ClassCount()) return;
		const uint32_t key = gClasses[greatPersonClass].pointsKey;
		CitySet(city, key, CityProperty(city, key) + fixedPoints);
	}

	// ---- thresholds -------------------------------------------------------------------------------------------------------
	// Extra threshold (Standard) for the number already earned: the row with the largest Earned <= earned; past the last
	// row the last step (last two rows) repeats.
	static int ExtraStandard(int earned) {
		if (gThresholds.empty()) return 0;
		const auto& last = gThresholds.back();
		if (earned > last.first) {
			const int step = gThresholds.size() >= 2 ? last.second - gThresholds[gThresholds.size() - 2].second : 0;
			return last.second + (earned - last.first) * (step > 0 ? step : 0);
		}
		int value = 0;
		for (const auto& row : gThresholds) {
			if (row.first > earned) break;
			value = row.second;
		}
		return value;
	}

	static int Extra(int earned) {
		const int standard = ExtraStandard(earned < 0 ? 0 : earned);
		return standard > 0 ? AdjustForSpeed(EconomicGet(), standard) : 0;
	}

	// Whole points the city needs for its next great person of this class; false when there is no candidate the player can earn.
	static bool Threshold(void* gp, int player, int greatPersonClass, int earned, int* out) {
		const int individual = Available(gp, greatPersonClass);
		if (individual < 0) return false;
		const int cost = RecruitCost(gp, player, individual);
		if (cost == NO_COST || cost < 0) return false;
		*out = cost + Extra(earned);
		return true;
	}

	// ---- earning points ---------------------------------------------------------------------------------------------------
	static void Accrue(void* gpp) {
		void* player = *(void**)((char*)gpp + GPP_PLAYER);
		if (player == nullptr) return;
		void* capital = Cities(player) != nullptr ? GetCapital(Cities(player)) : nullptr;
		std::vector<std::pair<void*, long long>> parts;
		for (int c = 0; c < ClassCount(); c++) {
			int total = 0;
			Calculate(gpp, &total, c);   // also refreshes every city's cached points of the class
			void* perTurn = PropertyEdit((char*)gpp + GPP_PER_TURN);   // as DoTurn does: the UI's points per turn
			if (perTurn != nullptr && *(int**)perTurn != nullptr) (*(int**)perTurn)[c] = total;
			if (total <= 0) continue;
			const int pseudo = PseudoYieldIndex(c);
			parts.clear();
			long long sum = 0;
			ForEachCity(player, [&](void* city) {
				int happy = 0;
				HappyGpp(city, &happy, Happiness((char*)city + CITY_GROWTH), c);
				const long long part = (long long)CachedCityPoints(city, pseudo) + happy;
				parts.push_back({ city, part });
				sum += part;
			});
			long long flat = 0;
			const int* flatBegin = *(const int* const*)((char*)gpp + GPP_FLAT_BEGIN);
			const int* flatEnd = *(const int* const*)((char*)gpp + GPP_FLAT_END);
			if (flatBegin != nullptr && c < (int)(flatEnd - flatBegin)) flat = flatBegin[c] & ~0xff;
			const long long denominator = sum + flat;
			if (denominator <= 0) { AddPoints(capital, c, total); continue; }
			// the player's % bonus (total / (city parts + flat)) applies to every share
			for (const auto& p : parts) if (p.second != 0) AddPoints(p.first, c, (int)(p.second * total / denominator));
			if (flat != 0) AddPoints(capital, c, (int)(flat * total / denominator));
		}
	}

	// ---- great people -----------------------------------------------------------------------------------------------------
	static bool Award(void* gp, void* player, void* city, int greatPersonClass) {
		gSpawnCity = city;
		const bool ok = AwardByClass(gp, PlayerId(player), greatPersonClass);
		gSpawnCity = nullptr;
		DevBridge::Log("[LocalGreatPeople] player %d city %d: %s %s", PlayerId(player), *(const int*)((char*)city + 0xa8),
			gClasses[greatPersonClass].type.c_str(), ok ? "earned" : "award FAILED");
		return ok;
	}

	static void PerClassCity(void* gp, void* player, void* city) {
		for (int c = 0; c < ClassCount(); c++) {
			const ClassInfo& info = gClasses[c];
			const int points = CityProperty(city, info.pointsKey);
			if (points <= 0) continue;
			const int earned = CityProperty(city, info.earnedKey);
			int threshold = 0;
			if (!Threshold(gp, PlayerId(player), c, earned, &threshold)) continue;
			if ((long long)points < (long long)threshold * ONE) continue;
			if (!Award(gp, player, city, c)) continue;
			CitySet(city, info.pointsKey, 0);
			CitySet(city, info.earnedKey, earned + 1);
		}
	}

	static void ChanceCity(void* gp, void* player, void* city) {
		const int n = ClassCount() < MAX_CHANCE_CLASSES ? ClassCount() : MAX_CHANCE_CLASSES;
		int points[MAX_CHANCE_CLASSES] = {};
		int threshold[MAX_CHANCE_CLASSES] = {};
		bool valid[MAX_CHANCE_CLASSES] = {};
		long long total = 0;
		const int earned = CityProperty(city, gEarnedKey);
		for (int c = 0; c < n; c++) {
			points[c] = CityProperty(city, gClasses[c].pointsKey);
			if (points[c] > 0) total += points[c];
			valid[c] = points[c] > 0 && Threshold(gp, PlayerId(player), c, earned, &threshold[c]);
		}
		uint32_t failed = (uint32_t)CityProperty(city, gFailedKey);
		const uint32_t failedBefore = failed;
		for (;;) {
			// still in the running: points, a candidate, not lost this round
			long long weight = 0;
			int lowest = NO_COST, left = 0;
			for (int c = 0; c < n; c++) {
				if (!valid[c] || (failed >> c) & 1) continue;
				weight += points[c];
				left++;
				if (threshold[c] < lowest) lowest = threshold[c];
			}
			if (left == 0) {
				// everyone with points lost (or their candidates went): start a new round
				bool anyValid = false;
				for (int c = 0; c < n; c++) anyValid = anyValid || valid[c];
				if (failed != 0 && anyValid) failed = 0;
				break;
			}
			if (total < (long long)lowest * ONE) break;
			// roll the classes at the lowest threshold against everyone still in the running
			void* game = *(void**)(Runtime::GameCoreAddress + CURRENT_GAME_OFFSET);
			const long long roll = left == 1 ? 0 : (long long)RandNum(game, 10000, "DevCE local great person") * weight / 10000;
			long long acc = 0;
			int won = -1;
			for (int c = 0; c < n && won < 0; c++) {
				if (!valid[c] || (failed >> c) & 1 || threshold[c] != lowest) continue;
				acc += points[c];
				if (roll < acc) won = c;
			}
			if (won < 0) {
				for (int c = 0; c < n; c++)
					if (valid[c] && !((failed >> c) & 1) && threshold[c] == lowest) failed |= 1u << c;
				continue;
			}
			if (!Award(gp, player, city, won)) break;
			for (int c = 0; c < ClassCount(); c++) CitySet(city, gClasses[c].pointsKey, 0);
			CitySet(city, gEarnedKey, earned + 1);
			failed = 0;
			break;
		}
		if (failed != failedBefore) CitySet(city, gFailedKey, (int)failed);
	}

	static void Awards(void* gpp) {
		void* player = *(void**)((char*)gpp + GPP_PLAYER);
		void* gp = GreatPeopleGet();
		if (player == nullptr || gp == nullptr) return;
		const bool chance = Has(Features::ChanceGreatPeople);
		std::vector<void*> cities;   // awards can change the city list's neighbours (signals); walk a copy
		ForEachCity(player, [&](void* city) { cities.push_back(city); });
		for (void* city : cities) {
			if (chance) ChanceCity(gp, player, city);
			else PerClassCity(gp, player, city);
		}
	}

	static void LocalTurn(void* gpp) {
		Accrue(gpp);
		Awards(gpp);
	}

	static void SafeLocalTurn(void* gpp) {
		__try { LocalTurn(gpp); }
		__except (EXCEPTION_EXECUTE_HANDLER) { DevBridge::Log("[LocalGreatPeople] turn faulted"); }
	}

	// ---- hooks ------------------------------------------------------------------------------------------------------------
	static void __fastcall Hook_DoTurn(void* gpp) {
		if (gpp == nullptr || gClasses.empty() || !Has(Features::LocalGreatPeople)) { orig_DoTurn(gpp); return; }
		SafeLocalTurn(gpp);
	}

	// One-off points: the project's city while inside OnProjectAdvanced, else the capital.
	static bool RouteToCity(void* gpp, int greatPersonClass, int amount) {
		void* city = gProjectCity;
		if (city == nullptr) {
			void* player = *(void**)((char*)gpp + GPP_PLAYER);
			void* cities = player != nullptr ? Cities(player) : nullptr;
			city = cities != nullptr ? GetCapital(cities) : nullptr;
		}
		if (city == nullptr) return false;
		AddPoints(city, greatPersonClass, amount);
		return true;
	}

	static bool SafeRouteToCity(void* gpp, int greatPersonClass, int amount) {
		__try { return RouteToCity(gpp, greatPersonClass, amount); }
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	static void __fastcall Hook_ChangeTotal(void* gpp, int greatPersonClass, const int* delta) {
		if (gpp != nullptr && delta != nullptr && *delta > 0 && greatPersonClass >= 0 && greatPersonClass < ClassCount()
			&& Has(Features::LocalGreatPeople) && SafeRouteToCity(gpp, greatPersonClass, *delta)) return;
		orig_ChangeTotal(gpp, greatPersonClass, delta);
	}

	static void* SafeFindCity(void* gpp, uint32_t id) {
		__try {
			void* player = *(void**)((char*)gpp + GPP_PLAYER);
			void* cities = player != nullptr ? Cities(player) : nullptr;
			return cities != nullptr ? FindById(cities, id) : nullptr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
	}

	static void __fastcall Hook_Project(void* gpp, uintptr_t project, uintptr_t cityId, uintptr_t a4, uintptr_t a5, uintptr_t a6) {
		void* previous = gProjectCity;
		gProjectCity = gpp != nullptr ? SafeFindCity(gpp, (uint32_t)cityId) : nullptr;
		orig_Project(gpp, project, cityId, a4, a5, a6);
		gProjectCity = previous;
	}

	static bool SafeIsLandClass(int greatPersonClass) {
		__try { return IsLandClass(greatPersonClass); }
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	static int* __fastcall Hook_SpawnLocation(void* gp, int* out, int greatPersonClass, int player) {
		if (gSpawnCity != nullptr && out != nullptr && SafeIsLandClass(greatPersonClass)) {
			const int* plot = (const int*)((char*)gSpawnCity + CITY_PLOT);
			out[0] = plot[0];
			out[1] = plot[1];
			return out;
		}
		return orig_SpawnLocation(gp, out, greatPersonClass, player);
	}

	// ---- buying great people ----------------------------------------------------------------------------------------------
	constexpr int NOT_OURS = -2;   // PurchaseKind: not a great person purchase in this game
	constexpr int GENERIC = -1;    //               chance mode's UNIT_DEVCE_GREAT_PERSON

	// The class a unit purchase buys (per-class mode), GENERIC (chance mode) or NOT_OURS.
	static int PurchaseKind(int unit, bool chance) {
		if (unit < 0) return NOT_OURS;
		if (chance) return unit == gGenericUnit ? GENERIC : NOT_OURS;
		if ((size_t)unit < gUnitClass.size() && gUnitClass[unit] >= 0) return gUnitClass[unit];
		return NOT_OURS;
	}

	static bool IsPurchaseYield(int yield) { return yield == *gYieldGold || yield == *gYieldFaith; }

	static void* PlayerOf(void* city) {
		const int owner = *(const int*)((char*)city + CITY_OWNER);
		return owner >= 0 && owner < 64 ? EditPlayer(owner) : nullptr;
	}

	// Chance mode: the classes a purchase can give (a candidate the player can earn, not lost this round; all of those
	// when every one lost), weighted by the city's points, or evenly when it has none in them.
	struct Odds {
		int n;
		int points[MAX_CHANCE_CLASSES];
		int threshold[MAX_CHANCE_CLASSES];
		bool in[MAX_CHANCE_CLASSES];
		long long total;     // all the city's points (FixedPoint)
		long long weight;    // the classes in the running's points (FixedPoint); 0 = even odds
	};

	static long long WeightOf(const Odds& o, int c) { return o.weight > 0 ? o.points[c] : 1; }

	static bool PurchaseOdds(void* gp, int player, void* city, Odds& o) {
		o.n = ClassCount() < MAX_CHANCE_CLASSES ? ClassCount() : MAX_CHANCE_CLASSES;
		o.total = 0;
		o.weight = 0;
		const int earned = CityProperty(city, gEarnedKey);
		const uint32_t failed = (uint32_t)CityProperty(city, gFailedKey);
		bool valid[MAX_CHANCE_CLASSES] = {};
		bool any = false, anyIn = false;
		for (int c = 0; c < o.n; c++) {
			const int p = CityProperty(city, gClasses[c].pointsKey);
			o.points[c] = p > 0 ? p : 0;
			o.total += o.points[c];
			valid[c] = Threshold(gp, player, c, earned, &o.threshold[c]);
			o.in[c] = valid[c] && !((failed >> c) & 1);
			any = any || valid[c];
			anyIn = anyIn || o.in[c];
		}
		if (!any) return false;
		if (!anyIn) for (int c = 0; c < o.n; c++) o.in[c] = valid[c];
		for (int c = 0; c < o.n; c++) if (o.in[c]) o.weight += o.points[c];
		return true;
	}

	static int Price(void* player, int yield, long long missing) {
		const bool gold = yield == *gYieldGold;
		long long price = (gold ? gPrices.goldBase : gPrices.faithBase) + (missing > 0 ? missing : 0) * (gold ? gPrices.goldPerPoint : gPrices.faithPerPoint);
		void* gpp = *(void**)((char*)player + PLAYER_GPP);
		const int discount = gpp != nullptr ? PatronageDiscount(gpp, yield) : 0;
		if (discount > 0) price -= price * discount / 100;
		if (price < 1) price = 1;
		return price > 0x7fffff ? 0x7fffff : (int)price;
	}

	// Whole gold / faith for a great person of this kind in the city; false when there is none to buy.
	static bool PurchasePrice(void* city, int kind, int yield, int* price) {
		void* player = PlayerOf(city);
		void* gp = GreatPeopleGet();
		if (player == nullptr || gp == nullptr || !IsPurchaseYield(yield)) return false;
		const int id = PlayerId(player);
		long long missing = 0;
		if (kind >= 0) {
			if (kind >= ClassCount()) return false;
			int threshold = 0;
			if (!Threshold(gp, id, kind, CityProperty(city, gClasses[kind].earnedKey), &threshold)) return false;
			const int points = CityProperty(city, gClasses[kind].pointsKey);
			missing = threshold - (points > 0 ? points / ONE : 0);
		}
		else {
			Odds o;
			if (!PurchaseOdds(gp, id, city, o)) return false;
			long long sum = 0, weights = 0;
			for (int c = 0; c < o.n; c++) {
				if (!o.in[c]) continue;
				sum += WeightOf(o, c) * o.threshold[c];
				weights += WeightOf(o, c);
			}
			if (weights <= 0) return false;
			missing = sum / weights - o.total / ONE;
		}
		*price = Price(player, yield, missing);
		return true;
	}

	static int Balance(void* player, int yield) {
		const bool gold = yield == *gYieldGold;
		const char* owner = *(const char* const*)((char*)player + (gold ? PLAYER_TREASURY : PLAYER_RELIGION));
		return owner != nullptr ? *(const int*)(owner + (gold ? TREASURY_GOLD : RELIGION_FAITH)) : 0;   // FixedPoint
	}

	static bool CanPay(void* player, int yield, int price) { return (long long)Balance(player, yield) >= (long long)price * ONE; }

	static void ChangeBalance(void* player, int yield, int amount) {
		const bool gold = yield == *gYieldGold;
		void* owner = *(void**)((char*)player + (gold ? PLAYER_TREASURY : PLAYER_RELIGION));
		if (owner == nullptr) return;
		const int delta = amount * ONE;
		(gold ? ChangeGold : ChangeFaith)(owner, &delta);
	}

	// Chance mode: which class a purchase gives.
	static int RollPurchase(const Odds& o) {
		long long weights = 0;
		for (int c = 0; c < o.n; c++) if (o.in[c]) weights += WeightOf(o, c);
		if (weights <= 0) return -1;
		void* game = *(void**)(Runtime::GameCoreAddress + CURRENT_GAME_OFFSET);
		const long long roll = (long long)RandNum(game, 10000, "DevCE great person purchase") * weights / 10000;
		long long acc = 0;
		for (int c = 0; c < o.n; c++) {
			if (!o.in[c]) continue;
			acc += WeightOf(o, c);
			if (roll < acc) return c;
		}
		return -1;
	}

	// Pays and spawns the great person in the city; counts as earning it.
	static bool Buy(void* city, int kind, int yield) {
		void* player = PlayerOf(city);
		void* gp = GreatPeopleGet();
		int price = 0;
		if (player == nullptr || gp == nullptr || !PurchasePrice(city, kind, yield, &price) || !CanPay(player, yield, price)) return false;
		int cls = kind;
		Odds o;
		if (kind == GENERIC) {
			if (!PurchaseOdds(gp, PlayerId(player), city, o)) return false;
			cls = RollPurchase(o);
			if (cls < 0) return false;
		}
		ChangeBalance(player, yield, -price);
		if (!Award(gp, player, city, cls)) {
			ChangeBalance(player, yield, price);
			return false;
		}
		if (kind == GENERIC) {
			for (int c = 0; c < ClassCount(); c++) CitySet(city, gClasses[c].pointsKey, 0);
			CitySet(city, gEarnedKey, CityProperty(city, gEarnedKey) + 1);
			CitySet(city, gFailedKey, 0);
		}
		else {
			CitySet(city, gClasses[cls].pointsKey, 0);
			CitySet(city, gClasses[cls].earnedKey, CityProperty(city, gClasses[cls].earnedKey) + 1);
		}
		DevBridge::Log("[LocalGreatPeople] player %d city %d bought %s for %d %s", PlayerId(player), *(const int*)((char*)city + 0xa8),
			gClasses[cls].type.c_str(), price, yield == *gYieldGold ? "gold" : "faith");
		return true;
	}

	// The purchase command's parameters when it buys one of our units in this game.
	static bool OurPurchase(void* handler, void* command, int* kind, int* yield) {
		if (handler == nullptr || command == nullptr || gClasses.empty()) return false;
		const char* p = (const char*)((ParametersFn)(*(void***)handler)[HANDLER_VT_PARAMETERS / 8])(handler, *(void**)((char*)command + 8));
		if (p == nullptr || *(const int*)(p + PARAM_KIND) != 0) return false;
		if (!Has(Features::LocalGreatPeople)) return false;
		*kind = PurchaseKind(*(const int*)(p + PARAM_TYPE), Has(Features::ChanceGreatPeople));
		*yield = *(const int*)(p + PARAM_YIELD);
		return *kind != NOT_OURS;
	}

	// SEH wrappers (no C++ objects with destructors inside __try)
	static bool SafePurchasePrice(void* city, int kind, int yield, int* price) {
		__try { return PurchasePrice(city, kind, yield, price); }
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	static int SafeOurPurchase(void* handler, void* command, int* kind, int* yield) {
		__try { return OurPurchase(handler, command, kind, yield) ? 1 : 0; }
		__except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
	}

	static bool SafeCanBuy(void* city, int kind, int yield, bool checkFunds) {
		__try {
			int price = 0;
			if (city == nullptr || !IsPurchaseYield(yield) || !PurchasePrice(city, kind, yield, &price)) return false;
			void* player = PlayerOf(city);
			return player != nullptr && (!checkFunds || CanPay(player, yield, price));
		}
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	static bool SafeBuy(void* city, int kind, int yield) {
		__try { return Buy(city, kind, yield); }
		__except (EXCEPTION_EXECUTE_HANDLER) { DevBridge::Log("[LocalGreatPeople] purchase faulted"); return false; }
	}

	static int __fastcall Hook_UnitCost(void* gold, int yield, int unit, int formation) {
		if (gold != nullptr && !gClasses.empty() && IsPurchaseYield(yield) && Has(Features::LocalGreatPeople)) {
			const int kind = PurchaseKind(unit, Has(Features::ChanceGreatPeople));
			int price = 0;
			if (kind != NOT_OURS && SafePurchasePrice(*(void**)gold, kind, yield, &price)) return price;
		}
		return orig_UnitCost(gold, yield, unit, formation);
	}

	// PurchaseCanStartHook decider: 1 / 0 for our own purchases, -1 = not ours (the next one / the game answers).
	// flag: the UI's first ask (should it be listed at all) passes true; then funds are not checked.
	static int __fastcall Decide_CanStart(void* handler, void* city, void* district, void* command, bool flag, void* results) {
		int kind = 0, yield = -1;
		if (SafeOurPurchase(handler, command, &kind, &yield) == 1) return SafeCanBuy(city, kind, yield, !flag) ? 1 : 0;
		return -1;
	}

	static void __fastcall Hook_Start(void* handler, void* city, void* district, void* command) {
		int kind = 0, yield = -1;
		if (city != nullptr && SafeOurPurchase(handler, command, &kind, &yield) == 1) {
			SafeBuy(city, kind, yield);
			return;
		}
		orig_Start(handler, city, district, command);
	}

	// ---- the AI buying ----------------------------------------------------------------------------------------------------
	struct Offer { void* city; int kind; int price; };

	// The cheapest great person the player can buy in any of its cities with this yield.
	static bool Cheapest(void* player, int yield, Offer& best) {
		best.city = nullptr;
		const bool chance = Has(Features::ChanceGreatPeople);
		ForEachCity(player, [&](void* city) {
			for (int kind = chance ? GENERIC : 0; kind < (chance ? GENERIC + 1 : ClassCount()); kind++) {
				int price = 0;
				if (!PurchasePrice(city, kind, yield, &price)) continue;
				if (best.city == nullptr || price < best.price) best = { city, kind, price };
			}
		});
		return best.city != nullptr;
	}

	static void AiGold(void* economic) {
		void* player = *(void**)((char*)economic + AI_PLAYER);
		if (player == nullptr || IsHuman(player)) return;
		Offer best;
		if (!Cheapest(player, *gYieldGold, best)) return;
		// the AI's economic budget, as its own patronage uses it (FixedPoint)
		void* budgetVar = PropertyEdit((char*)economic + AI_ECONOMIC_BUDGET);
		int* reserve = budgetVar != nullptr ? *(int**)((char*)budgetVar + 0x20) : nullptr;
		if (reserve == nullptr) return;
		int* available = (int*)((char*)reserve + 0xc);
		const long long cost = (long long)best.price * ONE;
		if (!(cost < (long long)*reserve + *available && cost / 2 < *available)) return;
		if (!Buy(best.city, best.kind, *gYieldGold)) return;
		const int spent = (int)cost;
		const int over = spent - *available;
		*reserve -= over > 0 ? over : 0;
		*available = *available - spent > 0 ? *available - spent : 0;
		const int left = *(const int*)((char*)economic + AI_ECONOMIC_SPENT + 0x10) - spent;
		MoveAssign((char*)economic + AI_ECONOMIC_SPENT, &left, (uint8_t)left);
	}

	static void AiFaith(void* religious) {
		void* player = *(void**)((char*)religious + AI_PLAYER);
		if (player == nullptr || IsHuman(player)) return;
		Offer best;
		if (!Cheapest(player, *gYieldFaith, best)) return;
		if ((long long)best.price * ONE >= Balance(player, *gYieldFaith)) return;
		Buy(best.city, best.kind, *gYieldFaith);
	}

	static void SafeAiGold(void* economic) {
		__try { AiGold(economic); }
		__except (EXCEPTION_EXECUTE_HANDLER) { DevBridge::Log("[LocalGreatPeople] AI gold purchase faulted"); }
	}

	static void SafeAiFaith(void* religious) {
		__try { AiFaith(religious); }
		__except (EXCEPTION_EXECUTE_HANDLER) { DevBridge::Log("[LocalGreatPeople] AI faith purchase faulted"); }
	}

	// While the capability is on, the AI buys through the cities instead of the base game's patronage.
	static void __fastcall Hook_AiGold(void* economic) {
		if (economic == nullptr || gClasses.empty() || !Has(Features::LocalGreatPeople)) { orig_AiGold(economic); return; }
		SafeAiGold(economic);
	}

	static void __fastcall Hook_AiFaith(void* religious) {
		if (religious == nullptr || gClasses.empty() || !Has(Features::LocalGreatPeople)) { orig_AiFaith(religious); return; }
		SafeAiFaith(religious);
	}

	// ---- database ---------------------------------------------------------------------------------------------------------
	template <typename T> static T Slot(void* object, size_t offset) { return (T)(*(void***)object)[offset / 8]; }

	static void LoadTables(void* connection) {
		gClasses.clear();
		gThresholds.clear();
		gUnitClass.clear();
		gGenericUnit = -1;
		gPrices = { 200, 15, 150, 10 };
		if (connection == nullptr) return;
		void* q = Slot<DbPrepareFn>(connection, 0x18)(connection, "SELECT GreatPersonClassType FROM GreatPersonClasses ORDER BY rowid", -1);
		if (q != nullptr) {
			while (Slot<DbStepFn>(q, 0x20)(q)) {
				const char* type = Slot<DbTextFn>(q, 0xf0)(q, 0);
				ClassInfo info;
				info.type = type != nullptr ? type : "";
				info.pointsKey = MakeHash(("DEVCE_LGP_POINTS_" + info.type).c_str());
				info.earnedKey = MakeHash(("DEVCE_LGP_EARNED_" + info.type).c_str());
				gClasses.push_back(info);
			}
			Slot<DbResetFn>(q, 0x38)(q);
			Slot<DbReleaseFn>(q, 0x08)(q);
		}
		q = Slot<DbPrepareFn>(connection, 0x18)(connection, "SELECT Earned, Threshold FROM DevCE_GreatPeopleThresholds WHERE Earned >= 0 ORDER BY Earned", -1);
		if (q != nullptr) {
			while (Slot<DbStepFn>(q, 0x20)(q)) gThresholds.push_back({ Slot<DbIntFn>(q, 0x110)(q, 0), Slot<DbIntFn>(q, 0x110)(q, 1) });
			Slot<DbResetFn>(q, 0x38)(q);
			Slot<DbReleaseFn>(q, 0x08)(q);
		}
		const bool noThresholds = q == nullptr;
		// UnitTypes / class indexes = positions by rowid, as the game numbers them
		q = Slot<DbPrepareFn>(connection, 0x18)(connection,
			"SELECT (SELECT count(*) FROM Units x WHERE x.rowid < u.rowid), (SELECT count(*) FROM GreatPersonClasses x WHERE x.rowid < g.rowid) "
			"FROM GreatPersonClasses g JOIN Units u ON u.UnitType = g.UnitType", -1);
		if (q != nullptr) {
			while (Slot<DbStepFn>(q, 0x20)(q)) {
				const int unit = Slot<DbIntFn>(q, 0x110)(q, 0);
				const int cls = Slot<DbIntFn>(q, 0x110)(q, 1);
				if (unit < 0 || unit > 100000) continue;
				if ((size_t)unit >= gUnitClass.size()) gUnitClass.resize((size_t)unit + 1, -1);
				gUnitClass[unit] = cls;
			}
			Slot<DbResetFn>(q, 0x38)(q);
			Slot<DbReleaseFn>(q, 0x08)(q);
		}
		q = Slot<DbPrepareFn>(connection, 0x18)(connection,
			"SELECT (SELECT count(*) FROM Units x WHERE x.rowid < u.rowid) FROM Units u WHERE u.UnitType = 'UNIT_DEVCE_GREAT_PERSON'", -1);
		if (q != nullptr) {
			if (Slot<DbStepFn>(q, 0x20)(q)) gGenericUnit = Slot<DbIntFn>(q, 0x110)(q, 0);
			Slot<DbResetFn>(q, 0x38)(q);
			Slot<DbReleaseFn>(q, 0x08)(q);
		}
		q = Slot<DbPrepareFn>(connection, 0x18)(connection,
			"SELECT Name, CAST(Value AS INTEGER) FROM GlobalParameters WHERE Name LIKE 'DEVCE_GREAT_PERSON_PURCHASE_%'", -1);
		if (q != nullptr) {
			while (Slot<DbStepFn>(q, 0x20)(q)) {
				const char* name = Slot<DbTextFn>(q, 0xf0)(q, 0);
				const int value = Slot<DbIntFn>(q, 0x110)(q, 1);
				if (name == nullptr || value < 0) continue;
				if (strcmp(name, "DEVCE_GREAT_PERSON_PURCHASE_GOLD_BASE") == 0) gPrices.goldBase = value;
				else if (strcmp(name, "DEVCE_GREAT_PERSON_PURCHASE_GOLD_PER_POINT") == 0) gPrices.goldPerPoint = value;
				else if (strcmp(name, "DEVCE_GREAT_PERSON_PURCHASE_FAITH_BASE") == 0) gPrices.faithBase = value;
				else if (strcmp(name, "DEVCE_GREAT_PERSON_PURCHASE_FAITH_PER_POINT") == 0) gPrices.faithPerPoint = value;
			}
			Slot<DbResetFn>(q, 0x38)(q);
			Slot<DbReleaseFn>(q, 0x08)(q);
		}
		DevBridge::Log("[LocalGreatPeople] %d great person classes, %d threshold rows%s; purchase gold %d + %d, faith %d + %d per point; %s",
			ClassCount(), (int)gThresholds.size(), noThresholds ? " (no DevCE_GreatPeopleThresholds table: thresholds are the candidates' costs only)" : "",
			gPrices.goldBase, gPrices.goldPerPoint, gPrices.faithBase, gPrices.faithPerPoint,
			gGenericUnit >= 0 ? "UNIT_DEVCE_GREAT_PERSON found" : "no UNIT_DEVCE_GREAT_PERSON (chance-mode purchase off)");
	}

	static void SafeLoadTables(void* connection) {
		__try { LoadTables(connection); }
		__except (EXCEPTION_EXECUTE_HANDLER) { DevBridge::Log("[LocalGreatPeople] reading the tables faulted"); }
	}

	static void __fastcall Hook_BuildClasses(void* builder, void* collection) {
		orig_BuildClasses(builder, collection);
		SafeLoadTables(builder != nullptr ? *(void**)builder : nullptr);
	}

	// ---- setup ------------------------------------------------------------------------------------------------------------
	template <typename T> static bool Hook(uintptr_t rva, void* detour, T* original) {
		return InstallHook(rva, detour, original);
	}

	void Create() {
		if (gOk) return;   // the hooks stay installed when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		if (!VerifyChecks(kChecks, "[LocalGreatPeople]", "local great people not available")) return;
		Calculate = (CalculateFn)(b + GPP_CALCULATE_OFFSET);
		Happiness = (HappinessFn)(b + CITY_HAPPINESS_OFFSET);
		HappyGpp = (HappyGppFn)(b + CITY_HAPPY_GPP_OFFSET);
		GetCapital = (GetCapitalFn)(b + GET_CAPITAL_OFFSET);
		FindById = (FindByIdFn)(b + FIND_BY_ID_OFFSET);
		GreatPeopleGet = (GreatPeopleGetFn)(b + GREAT_PEOPLE_GET_OFFSET);
		Available = (AvailableFn)(b + AVAILABLE_BY_CLASS_OFFSET);
		RecruitCost = (RecruitCostFn)(b + RECRUIT_COST_OFFSET);
		AwardByClass = (AwardFn)(b + AWARD_BY_CLASS_OFFSET);
		RandNum = (RandNumFn)(b + RAND_NUM_OFFSET);
		EconomicGet = (EconomicGetFn)(b + ECONOMIC_GET_OFFSET);
		AdjustForSpeed = (AdjustForSpeedFn)(b + ADJUST_FOR_SPEED_OFFSET);
		ClassDefinitions = (ClassDefinitionsFn)(b + CLASS_DEFINITIONS_OFFSET);
		NameToDomain = (NameToDomainFn)(b + NAME_TO_DOMAIN_OFFSET);
		PropertyEdit = (PropertyEditFn)(b + PROPERTY_EDIT_OFFSET);
		ChangeGold = (ChangeBalanceFn)(b + CHANGE_GOLD_OFFSET);
		ChangeFaith = (ChangeBalanceFn)(b + CHANGE_FAITH_OFFSET);
		PatronageDiscount = (DiscountFn)(b + PATRONAGE_DISCOUNT_OFFSET);
		IsHuman = (IsHumanFn)(b + IS_HUMAN_OFFSET);
		MoveAssign = (MoveAssignFn)(b + MOVE_ASSIGN_OFFSET);
		EditPlayer = (EditPlayerFn)(b + EDIT_PLAYER_OFFSET);
		gYieldGold = (const int*)(b + YIELD_GOLD_GLOBAL);
		gYieldFaith = (const int*)(b + YIELD_FAITH_GLOBAL);
		gEarnedKey = MakeHash("DEVCE_LGP_EARNED");
		gFailedKey = MakeHash("DEVCE_LGP_FAILED");
		gOk = true;
		const bool ok = Hook(BUILD_CLASSES_OFFSET, (void*)&Hook_BuildClasses, &orig_BuildClasses)
			&& Hook(GPP_DO_TURN_OFFSET, (void*)&Hook_DoTurn, &orig_DoTurn)
			&& Hook(GPP_CHANGE_TOTAL_OFFSET, (void*)&Hook_ChangeTotal, &orig_ChangeTotal)
			&& Hook(GPP_PROJECT_OFFSET, (void*)&Hook_Project, &orig_Project)
			&& Hook(SPAWN_LOCATION_OFFSET, (void*)&Hook_SpawnLocation, &orig_SpawnLocation)
			&& Hook(UNIT_PURCHASE_COST_OFFSET, (void*)&Hook_UnitCost, &orig_UnitCost)
			&& PurchaseCanStartHook::Ensure()
			&& (PurchaseCanStartHook::AddDecider(&Decide_CanStart), true)
			&& Hook(XP2_PURCHASE_START_OFFSET, (void*)&Hook_Start, &orig_Start)
			&& Hook(AI_ECONOMIC_BUY_OFFSET, (void*)&Hook_AiGold, &orig_AiGold)
			&& Hook(AI_RELIGIOUS_BUY_OFFSET, (void*)&Hook_AiFaith, &orig_AiFaith);
		DevBridge::Log("[LocalGreatPeople] hooks %s (on in games with %s; chance variant with %s)", ok ? "installed" : "FAILED",
			LOCAL_CAPABILITY, CHANCE_CAPABILITY);
	}
}
