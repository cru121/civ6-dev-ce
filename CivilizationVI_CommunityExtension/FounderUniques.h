// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// Founder uniques. A city whose property DEVCE_BUILD_FOUNDER_UNIQUES is >= 1 (MODIFIER_SINGLE_CITY_ADJUST_PROPERTY, or
// EFFECT_ADJUST_CITY_PROPERTY with COLLECTION_PLAYER_CITIES) and that was founded by another player can also train the units
// and construct the buildings and districts its founder could, as if its owner were the founder's civilization and leader: the
// founder's unique units, buildings and districts (and generics the founder has not replaced). Nothing is replaced for the owner: a city founded by
// a civilization whose unique unit replaces the Swordsman offers that unit and the owner's Swordsman.
// All other conditions (techs, civics, districts, resources, limits, ...) are the owner's as usual.
//
// The engine keeps per player "which version of this unit / building can I ever build" (Player::Units +0x128,
// Player::Cities +0x150: the item itself, the player's replacement, or -1 for another civilization's unique). The one test of
// it in City::BuildQueue::CanTrain and in the inner City::BuildQueue::CanConstruct is `cmp [version + item*4], item / jne fail`;
// both jne are redirected through a small stub that asks Dev CE first: the city has the property and its founder's table maps
// the item to itself -> go on as if the owner's did. Every caller of those two (production panel, queueing, purchase, the
// per-turn check) follows. The AI does not look for founder uniques by itself (its unit / building lists use the owner's table).
// Keeping captured uniques. When a player whose player property DEVCE_KEEP_CAPTURED_UNIQUES is >= 1 takes a city (any
// City::Manager::Transfer: conquest, gift, loyalty flip), the city's unique districts and buildings stay as they are instead of
// being turned into the new owner's versions (a Hansa stays a Hansa, not an Industrial Zone). Transfer re-creates the city for
// the new owner from a snapshot; two of its decisions are redirected (the new city is in r12 at both):
//   districts: GetBuildDistrict(new owner, saved type) == -1 (another civilization's unique) -> keep the saved type and create it
//              (skipping CanEverZone, which refuses a foreign unique) instead of the district it replaces
//   buildings: the new owner's version of the building's generic != the building -> keep the building instead of swapping it
// Buildings in such districts. A building's district requirement is mapped to the owner's version (France needs a Holy Site)
// and the city is searched for exactly that, so a foreign unique district (a kept Lavra, a founder-built Street Carnival) would
// hold no buildings. In City::BuildQueue::CanConstruct, when neither the required district nor the owner's version is in the
// city, a city with DEVCE_BUILD_FOUNDER_UNIQUES (or whose owner has DEVCE_KEEP_CAPTURED_UNIQUES) also accepts a district of
// its that replaces the required one (district definition +0x200: the list of districts it replaces).
namespace FounderUniques {
	constexpr uintptr_t CAN_TRAIN_OFFSET = 0xf86d0;              // bool City::BuildQueue::CanTrain(queue, UnitTypes, ...): queue in r14, unit in edi
	constexpr uintptr_t CAN_TRAIN_VERSION_JNE = 0xf8762;         //   jne fail after cmp [r9 + rcx], edi (version[unit] != unit)
	constexpr uintptr_t CAN_TRAIN_PASS = 0xf8768;                //   next instruction
	constexpr uintptr_t CAN_TRAIN_FAIL = 0xf979f;                //   jne target
	constexpr uintptr_t CAN_CONSTRUCT_OFFSET = 0xf61c0;          // bool City::BuildQueue::CanConstruct(queue, BuildingTypes, Results*, ...) (inner): queue in r13, building in ebp
	constexpr uintptr_t CAN_CONSTRUCT_VERSION_JNE = 0xf62c0;     //   jne fail after cmp [r8 + rax], ebp
	constexpr uintptr_t CAN_CONSTRUCT_PASS = 0xf62c6;
	constexpr uintptr_t CAN_CONSTRUCT_FAIL = 0xf70e5;
	// Districts: the per-player table is Player::Districts +0x1e8 (DistrictTypes index -> itself / -1), tested by
	// Player::Districts::CanEverZone(districts, DistrictTypes). City::BuildQueue::CanZone (starting a district: production
	// panel, queueing, purchase, the AI) calls it and fails on false; that je is redirected like the two jne above.
	constexpr uintptr_t CAN_ZONE_OFFSET = 0xf9d50;              // bool City::BuildQueue::CanZone(queue, DistrictTypes, ...): queue in rdi, district type in ebx
	constexpr uintptr_t CAN_ZONE_EVER_JE = 0xf9e1f;             //   je fail after call CanEverZone; test al, al
	constexpr uintptr_t CAN_ZONE_PASS = 0xf9e25;                //   next instruction
	constexpr uintptr_t CAN_ZONE_FAIL = 0xfac51;                //   je target
	constexpr uintptr_t CAN_EVER_ZONE_OFFSET = 0x2c3930;        // bool Player::Districts::CanEverZone(districts, DistrictTypes) (layout check only)
	constexpr uintptr_t DISTRICT_INDEX_OFFSET = 0x1b0c50;       // int Types::GetIndex(DistrictTypes)
	constexpr uintptr_t DISTRICT_DEFINITIONS_OFFSET = 0x7d0920; // Definitions::GetDistrictDefinitions(): vector of definitions (begin, end)
	// City::BuildQueue::CanConstruct (inner): the building's required district
	constexpr uintptr_t CONSTRUCT_DISTRICT_SITE = 0xf6650;    //   test rdi, rdi; je none (rdi = the city's district of type ebp or the owner's version)  5 bytes
	constexpr uintptr_t CONSTRUCT_DISTRICT_FOUND = 0xf6655;   //   next instruction: use rdi
	constexpr uintptr_t CONSTRUCT_DISTRICT_NONE = 0xf667d;    //   je target: no such district
	//   (that site covers a building the city already has, e.g. pillaged; a new building takes the path below)
	constexpr uintptr_t NEW_BUILDING_DISTRICT_SITE = 0xf6e19;  //   test rax, rax; je none (rax = rdi = GetDistrict(city, ebx = the owner's version))  9 bytes
	constexpr uintptr_t NEW_BUILDING_DISTRICT_FOUND = 0xf6e22; //   next instruction: cmp byte [rax +0x3f8], 0 (district complete)
	constexpr uintptr_t NEW_BUILDING_DISTRICT_NONE = 0xf6eb3;  //   je target: no such district (CanEverZone, then "requires district")
	constexpr uintptr_t CITY_GET_DISTRICT_OFFSET = 0x11e9e0;   // District* City::Districts::GetDistrict(districts, DistrictTypes, bool)
	constexpr uintptr_t CITY_DISTRICTS = 0xb58;               // City::Instance: City::Districts
	constexpr uintptr_t DISTRICT_DEF_INDEX = 0x14;            // district definition: its DistrictTypes index
	constexpr uintptr_t DISTRICT_DEF_REPLACES = 0x200;        //   replaces list (begin, end +0x208): entries -> +0x30 the replaced definition
	// City::Manager::Transfer (live 0x142da0)
	constexpr uintptr_t TRANSFER_DISTRICT_SITE = 0x143ba7;     //   mov edi, eax; cmp eax, -1; jne own (eax = GetBuildDistrict(new owner, [r14]))  7 bytes
	constexpr uintptr_t TRANSFER_DISTRICT_OWN = 0x143c17;      //   jne target: CanEverZone(new owner, edi), then create edi
	constexpr uintptr_t TRANSFER_DISTRICT_FALLBACK = 0x143bae; //   -1: mov edi, [r14] and look for the district it replaces
	constexpr uintptr_t TRANSFER_DISTRICT_CREATE = 0x143c2d;   //   after the CanEverZone test: City::Districts::Create(..., edi)
	constexpr uintptr_t TRANSFER_BUILDING_SITE = 0x143ef5;     //   cmp r15d, r14d; je keep (r15d = new owner's version, r14d = building)  9 bytes
	constexpr uintptr_t TRANSFER_BUILDING_KEEP = 0x143feb;     //   je target: next building, this one unchanged
	constexpr uintptr_t TRANSFER_BUILDING_SWAP = 0x143efe;     //   next instruction: swap the building for r15d
	constexpr uintptr_t EDIT_PLAYER_OFFSET = 0x44f00;            // Player::Instance* Context::Globals::EditPlayer(PlayerTypes)
	constexpr uintptr_t MAKE_HASH_OFFSET = 0x6062a0;

	constexpr uintptr_t QUEUE_CITY = 0x1e8;          // City::BuildQueue -> City::Instance*
	constexpr uintptr_t CITY_OWNER = 0xd8;
	constexpr uintptr_t CITY_ORIGINAL_OWNER = 0xf0;  // founder (Lua City:GetOriginalOwner)
	constexpr uintptr_t CITY_PROPERTIES = 0x1a0;     // Data::VariantMap (vtable +0x60 = get(key) -> Variant*)
	constexpr uintptr_t PLAYER_UNITS = 0x6c8;        // Player::Units*: version table data +0x128, count +0x138
	constexpr uintptr_t PLAYER_CITIES = 0x6d0;       // Player::Cities*: version table data +0x150, count +0x160
	constexpr uintptr_t UNITS_VERSION = 0x128, UNITS_VERSION_COUNT = 0x138;
	constexpr uintptr_t CITIES_VERSION = 0x150, CITIES_VERSION_COUNT = 0x160;
	constexpr uintptr_t PLAYER_DISTRICTS = 0x6e8;    // Player::Districts*: version table data +0x1e8 (one entry per district definition)
	constexpr uintptr_t DISTRICTS_VERSION = 0x1e8;
	constexpr uintptr_t PLAYER_PROPERTIES = 0x528;    // Player::Instance: properties map (FAutoVariable +0x518, map at +0x10)

	constexpr const char* PROPERTY = "DEVCE_BUILD_FOUNDER_UNIQUES";
	constexpr const char* KEEP_PROPERTY = "DEVCE_KEEP_CAPTURED_UNIQUES";   // player property of the new owner

	void Create();
}
