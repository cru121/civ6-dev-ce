// SPDX-License-Identifier: AGPL-3.0-only
#include "FounderUniques.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <Windows.h>
#include <cstring>
#include <vector>

namespace FounderUniques {
	// Executable memory within rel32 reach of target (as LuaHooks does it).
	static void* AllocNear(uintptr_t target, size_t size) {
		SYSTEM_INFO si; GetSystemInfo(&si);
		const uintptr_t gran = si.dwAllocationGranularity;
		const uintptr_t limit = 0x70000000;
		for (uintptr_t off = gran; off < limit; off += gran) {
			for (int dir = 0; dir < 2; dir++) {
				const uintptr_t cand = dir == 0 ? (target & ~(gran - 1)) - off : (target & ~(gran - 1)) + off;
				if (dir == 0 && cand > target) continue;   // wrapped around
				if (cand < 0x10000) continue;
				void* p = VirtualAlloc((void*)cand, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
				if (!p) continue;
				const intptr_t dist = (intptr_t)(uintptr_t)p - (intptr_t)target;
				if (dist > 0x7FF00000 || dist < -0x7FF00000) { VirtualFree(p, 0, MEM_RELEASE); continue; }
				return p;
			}
		}
		return nullptr;
	}

	typedef void* (__fastcall* EditPlayerFn)(int player);
	typedef uint32_t(__fastcall* MakeHashFn)(const char*);
	typedef const uint8_t* (__fastcall* VariantGetFn)(void* map, uint32_t key);
	typedef int(__fastcall* DistrictIndexFn)(uint32_t districtType);
	typedef void** (__fastcall* DefinitionsFn)();
	typedef void* (__fastcall* GetDistrictFn)(void* districts, int districtType, bool flag);

	static EditPlayerFn EditPlayer;
	static DistrictIndexFn DistrictIndex;
	static DefinitionsFn DistrictDefinitions;
	static GetDistrictFn CityGetDistrict;
	static uint32_t gKey = 0;
	static uint32_t gKeepKey = 0;
	static bool gOk = false;

	struct Check { const char* name; uintptr_t rva; uint8_t bytes[16]; size_t n; };
	static const Check kChecks[] = {
		// CanTrain: mov edi, edx; mov r14, rcx (unit, queue)
		{ "CanTrain: unit in edi, queue in r14", CAN_TRAIN_OFFSET + 0x2d, { 0x8b, 0xfa, 0x4c, 0x8b, 0xf1 }, 5 },
		// mov rax,[rax+0x6c8]; ... mov rcx,[rax+0x128]; ... cmp [r9+rcx], edi; jne fail
		{ "CanTrain: player units +0x6c8", 0xf873e, { 0x48, 0x8b, 0x80, 0xc8, 0x06, 0x00, 0x00 }, 7 },
		{ "CanTrain: version table +0x128", 0xf874a, { 0x48, 0x8b, 0x88, 0x28, 0x01, 0x00, 0x00 }, 7 },
		{ "CanTrain: version test", CAN_TRAIN_VERSION_JNE - 4, { 0x41, 0x39, 0x3c, 0x09, 0x0f, 0x85, 0x37, 0x10, 0x00, 0x00 }, 10 },
		// inner CanConstruct: movsxd rbp, edx; mov r13, rcx (building, queue)
		{ "CanConstruct: building in ebp, queue in r13", CAN_CONSTRUCT_OFFSET + 0x23, { 0x48, 0x63, 0xea, 0x4c, 0x8b, 0xe9 }, 6 },
		{ "CanConstruct: player cities +0x6d0, version table +0x150", 0xf629e, { 0x48, 0x8b, 0x8f, 0xd0, 0x06, 0x00, 0x00, 0x4c, 0x63, 0xe5, 0x48, 0x8b, 0x81, 0x50, 0x01, 0x00 }, 16 },
		{ "CanConstruct: version test", CAN_CONSTRUCT_VERSION_JNE - 4, { 0x41, 0x39, 0x2c, 0x00, 0x0f, 0x85, 0x1f, 0x0e, 0x00, 0x00 }, 10 },
		{ "CanConstruct: after the test (IsCityProductionBanned)", CAN_CONSTRUCT_PASS, { 0x8b, 0xd5, 0xe8, 0x93, 0xf9, 0x16, 0x00 }, 7 },
		// version tables: FAutoVariable at +0x118 / +0x140; edit() = +0x10 -> data +0x128 / +0x150, count +0x138 / +0x160
		{ "SetCanEverTrain: version FAutoVariable +0x118", 0x350699, { 0x4d, 0x8d, 0xa5, 0x18, 0x01, 0x00, 0x00 }, 7 },
		{ "SetCanEverConstruct: version table +0x150", 0x266754, { 0x49, 0x8b, 0x87, 0x50, 0x01, 0x00, 0x00 }, 7 },
		{ "Lua City:GetOriginalOwner: city +0xf0", 0x6c905b, { 0x66, 0x0f, 0x6e, 0x80, 0xf0, 0x00, 0x00, 0x00 }, 8 },
		{ "Lua City:GetProperty: properties +0x1a0", 0x6c92de, { 0x4c, 0x8d, 0x80, 0xa0, 0x01, 0x00, 0x00 }, 7 },
		// CanZone: mov ebx, edx; mov rdi, rcx (district type, queue); the CanEverZone test and its je
		{ "CanZone: district type in ebx, queue in rdi", CAN_ZONE_OFFSET + 0x28, { 0x8b, 0xda, 0x48, 0x8b, 0xf9 }, 5 },
		{ "CanZone: player districts +0x6e8, CanEverZone(type)", CAN_ZONE_EVER_JE - 0x10, { 0x49, 0x8b, 0x8d, 0xe8, 0x06, 0x00, 0x00, 0x8b, 0xd3, 0xe8 }, 10 },
		{ "CanZone: test al, al; je fail", CAN_ZONE_EVER_JE - 2, { 0x84, 0xc0, 0x0f, 0x84, 0x2c, 0x0e, 0x00, 0x00 }, 8 },
		{ "CanEverZone: GetIndex(type), version table +0x1e8", CAN_EVER_ZONE_OFFSET + 6, { 0x48, 0x8b, 0xd9, 0x8b, 0xca, 0xe8 }, 6 },
		{ "CanEverZone: mov rcx, [districts +0x1e8]", CAN_EVER_ZONE_OFFSET + 0x17, { 0x48, 0x8b, 0x8b, 0xe8, 0x01, 0x00, 0x00 }, 7 },
		{ "Types::GetIndex(DistrictTypes): uses the district definitions", DISTRICT_INDEX_OFFSET, { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x8b, 0xd9, 0xe8 }, 9 },
		{ "Definitions::GetDistrictDefinitions", DISTRICT_DEFINITIONS_OFFSET, { 0x48, 0x83, 0xec, 0x28, 0xe8 }, 5 },
		// CanConstruct: the city's required district (queue r13, district type ebp, district found in rdi)
		{ "CanConstruct: GetDistrict(city +0xb58, ebp) -> rdi", 0xf6605, { 0x49, 0x8b, 0x8d, 0xe8, 0x01, 0x00, 0x00, 0x45, 0x33, 0xc0, 0x48, 0x81, 0xc1, 0x58, 0x0b, 0x00 }, 16 },
		{ "CanConstruct: test rdi, rdi; je none", CONSTRUCT_DISTRICT_SITE, { 0x48, 0x85, 0xff, 0x74, 0x28, 0x49, 0x8b, 0x8e, 0xe8, 0x06, 0x00, 0x00 }, 12 },
		{ "CanConstruct (new building): ebx = owner's version, GetDistrict -> rdi", 0xf6e0f, { 0x8b, 0xd8, 0xe8, 0xca, 0x7b, 0x02, 0x00, 0x48, 0x8b, 0xf8 }, 10 },
		{ "CanConstruct (new building): test rax, rax; je none; complete +0x3f8", NEW_BUILDING_DISTRICT_SITE, { 0x48, 0x85, 0xc0, 0x0f, 0x84, 0x91, 0x00, 0x00, 0x00, 0x80, 0xb8, 0xf8, 0x03, 0x00, 0x00, 0x00 }, 16 },
		{ "CanConstruct (new building): queue r13 +0x1e8", 0xf6dfc, { 0x49, 0x8b, 0x8d, 0xe8, 0x01, 0x00, 0x00 }, 7 },
		{ "City::Districts::GetDistrict", CITY_GET_DISTRICT_OFFSET, { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10 }, 10 },
		// district definitions: replaces list +0x200/+0x208, entry -> +0x30 replaced definition -> +0x14 index (Transfer reads it so)
		{ "Transfer: definition replaces list +0x200 / +0x208", 0x143bd3, { 0x48, 0x8b, 0x81, 0x00, 0x02, 0x00, 0x00, 0x48, 0x8b, 0x89, 0x08, 0x02, 0x00, 0x00 }, 14 },
		{ "Transfer: entry +0x30 -> definition +0x14", 0x143c04, { 0x48, 0x8b, 0x08, 0x48, 0x8b, 0x41, 0x30, 0x8b, 0x78, 0x14 }, 10 },
		// City::Manager::Transfer: the district decision, the building decision, r12 = the new city at both
		{ "Transfer: mov edi, eax; cmp eax, -1; jne own", TRANSFER_DISTRICT_SITE, { 0x8b, 0xf8, 0x83, 0xf8, 0xff, 0x75, 0x69, 0x41, 0x8b, 0x3e }, 10 },
		{ "Transfer: CanEverZone(new owner, edi); je; create", TRANSFER_DISTRICT_OWN, { 0x49, 0x8b, 0x8f, 0xe8, 0x06, 0x00, 0x00, 0x8b, 0xd7, 0xe8 }, 10 },
		{ "Transfer: create the district (after the CanEverZone je)", TRANSFER_DISTRICT_CREATE - 6, { 0x0f, 0x84, 0x43, 0x01, 0x00, 0x00, 0x41, 0x8b, 0x46, 0xf8 }, 10 },
		{ "Transfer: districts of the new city r12 +0xb58", 0x143b7d, { 0x49, 0x8d, 0x8c, 0x24, 0x58, 0x0b, 0x00, 0x00 }, 8 },
		{ "Transfer: cmp r15d, r14d; je keep", TRANSFER_BUILDING_SITE, { 0x45, 0x3b, 0xfe, 0x0f, 0x84, 0xed, 0x00, 0x00, 0x00, 0xe8 }, 10 },
		{ "Transfer: buildings loop, new city r12 +0xb58", 0x143ebc, { 0x49, 0x8d, 0x8c, 0x24, 0x58, 0x0b, 0x00, 0x00 }, 8 },
		{ "Transfer: next building (keep target)", TRANSFER_BUILDING_KEEP, { 0x48, 0x83, 0xc3, 0x08, 0x48, 0x3b, 0xdf }, 7 },
		{ "Globals::EditPlayer", EDIT_PLAYER_OFFSET, { 0x8b, 0xd1, 0x48, 0x8b, 0x0d }, 5 },
		{ "Utilities::MakeHash", MAKE_HASH_OFFSET, { 0x48, 0x8b, 0xd1, 0x41, 0x83, 0xc8, 0xff, 0x48 }, 8 },
	};

	// ---- the rule --------------------------------------------------------------------------------------------------------
	// A whole-number property of a Data::VariantMap (vtable +0x60 = get(key) -> Variant*); 0 when missing, as Lua GetProperty.
	static int MapInt(void* map, uint32_t key) {
		const uint8_t* v = ((VariantGetFn)(*(void***)map)[0x60 / 8])(map, key);
		if (v == nullptr) return 0;
		const uint16_t type = *(const uint16_t*)v;
		const uint32_t flags = *(const uint32_t*)(v + 0x14);
		const bool isNumber = ((flags >> 29) & 1) == 0 && type <= 0x15 && ((0x30002eu >> type) & 1) != 0;
		return isNumber ? *(const int*)(v + 8) : 0;
	}
	static int CityProperty(void* city, uint32_t key) { return MapInt((char*)city + CITY_PROPERTIES, key); }

	// The founder's version table maps the item to itself.
	// count: offset of the table's element count in the component, or 0 to use `bound` instead.
	static bool FounderHas(void* queue, int item, uintptr_t component, uintptr_t table, uintptr_t count, unsigned bound = 0) {
		if (queue == nullptr || item < 0) return false;
		char* city = *(char**)((char*)queue + QUEUE_CITY);
		if (city == nullptr) return false;
		const int owner = *(const int*)(city + CITY_OWNER);
		const int founder = *(const int*)(city + CITY_ORIGINAL_OWNER);
		if (founder < 0 || founder >= 64 || founder == owner) return false;
		if (CityProperty(city, gKey) < 1) return false;
		char* player = (char*)EditPlayer(founder);
		if (player == nullptr) return false;
		char* comp = *(char**)(player + component);
		if (comp == nullptr) return false;
		const int* versions = *(const int* const*)(comp + table);
		const unsigned n = count != 0 ? *(const unsigned*)(comp + count) : bound;
		return versions != nullptr && (unsigned)item < n && versions[item] == item;
	}

	static bool __fastcall AllowUnit(void* queue, int unit) {
		return FounderHas(queue, unit, PLAYER_UNITS, UNITS_VERSION, UNITS_VERSION_COUNT);
	}

	static bool __fastcall AllowBuilding(void* queue, int building) {
		return FounderHas(queue, building, PLAYER_CITIES, CITIES_VERSION, CITIES_VERSION_COUNT);
	}

	// CanZone passes a DistrictTypes value: index it as CanEverZone does; the table has one entry per district definition.
	static bool __fastcall AllowDistrict(void* queue, uint32_t districtType) {
		if (queue == nullptr) return false;
		const int index = DistrictIndex(districtType);
		void** defs = DistrictDefinitions();
		if (index < 0 || defs == nullptr || defs[0] == nullptr) return false;
		const unsigned n = (unsigned)(((uintptr_t)defs[1] - (uintptr_t)defs[0]) / 8);
		return FounderHas(queue, index, PLAYER_DISTRICTS, DISTRICTS_VERSION, 0, n);
	}

	// The new owner of a city being transferred keeps its unique districts and buildings (player property DEVCE_KEEP_CAPTURED_UNIQUES).
	static bool __fastcall KeepUniques(void* city) {
		if (city == nullptr) return false;
		const int owner = *(const int*)((char*)city + CITY_OWNER);
		if (owner < 0 || owner >= 64) return false;
		char* player = (char*)EditPlayer(owner);
		return player != nullptr && MapInt(player + PLAYER_PROPERTIES, gKeepKey) >= 1;
	}

	// CanConstruct found neither the building's required district nor the owner's version in the city: in a city with either
	// property, a district of the city that replaces the required one counts (a kept Lavra for a Shrine's Holy Site).
	static void* __fastcall FindReplacingDistrict(void* queue, int required) {
		if (queue == nullptr || required < 0) return nullptr;
		char* city = *(char**)((char*)queue + QUEUE_CITY);
		if (city == nullptr || (CityProperty(city, gKey) < 1 && !KeepUniques(city))) return nullptr;
		void** defs = DistrictDefinitions();
		if (defs == nullptr || defs[0] == nullptr) return nullptr;
		for (char** d = (char**)defs[0]; d < (char**)defs[1]; d++) {
			const char* def = *d;
			if (def == nullptr) continue;
			char* const* list = *(char* const* const*)(def + DISTRICT_DEF_REPLACES);
			char* const* end = *(char* const* const*)(def + DISTRICT_DEF_REPLACES + 8);
			for (char* const* e = list; list != nullptr && e < end; e++) {
				const char* replaced = *e != nullptr ? *(const char* const*)(*e + 0x30) : nullptr;
				if (replaced == nullptr || *(const int*)(replaced + DISTRICT_DEF_INDEX) != required) continue;
				void* district = CityGetDistrict(city + CITY_DISTRICTS, *(const int*)(def + DISTRICT_DEF_INDEX), false);
				if (district != nullptr) return district;
			}
		}
		return nullptr;
	}

	// ---- the stubs -------------------------------------------------------------------------------------------------------
	// Entered from the redirected jne (owner's version[item] != item). Saves the volatile registers, calls allow(queue, item);
	// true -> continue after the jne, false -> the original fail target. Stack: aligned at the site, 7 pushes + 0x28 keeps it so.
	static void Emit(std::vector<uint8_t>& b, std::initializer_list<uint8_t> l) { b.insert(b.end(), l.begin(), l.end()); }
	static void Emit64(std::vector<uint8_t>& b, uint64_t v) { for (int i = 0; i < 8; i++) b.push_back((uint8_t)(v >> (8 * i))); }

	static std::vector<uint8_t> Stub(std::initializer_list<uint8_t> argMoves, void* allow, uintptr_t pass, uintptr_t fail) {
		std::vector<uint8_t> b;
		Emit(b, { 0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53 });   // push rax rcx rdx r8 r9 r10 r11
		Emit(b, { 0x48, 0x83, 0xec, 0x28 });                                             // sub rsp, 0x28
		Emit(b, argMoves);                                                               // rcx = queue, edx = item
		Emit(b, { 0x48, 0xb8 }); Emit64(b, (uint64_t)allow);                             // mov rax, allow
		Emit(b, { 0xff, 0xd0 });                                                         // call rax
		Emit(b, { 0x48, 0x83, 0xc4, 0x28 });                                             // add rsp, 0x28
		Emit(b, { 0x84, 0xc0 });                                                         // test al, al
		Emit(b, { 0x41, 0x5b, 0x41, 0x5a, 0x41, 0x59, 0x41, 0x58, 0x5a, 0x59, 0x58 });   // pop r11 r10 r9 r8 rdx rcx rax (flags kept)
		Emit(b, { 0x75, 0x0e });                                                         // jnz pass (skip the next 14 bytes)
		Emit(b, { 0xff, 0x25, 0, 0, 0, 0 }); Emit64(b, fail);                            // jmp [rip] fail
		Emit(b, { 0xff, 0x25, 0, 0, 0, 0 }); Emit64(b, pass);                            // jmp [rip] pass
		return b;
	}

	// Calls keep(r12) with the volatile registers saved; leaves ZF clear (jnz) when it said yes.
	static void EmitKeepCall(std::vector<uint8_t>& b) {
		Emit(b, { 0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53 });   // push rax rcx rdx r8 r9 r10 r11
		Emit(b, { 0x48, 0x83, 0xec, 0x28 });                                             // sub rsp, 0x28
		Emit(b, { 0x4c, 0x89, 0xe1 });                                                   // mov rcx, r12 (the new city)
		Emit(b, { 0x48, 0xb8 }); Emit64(b, (uint64_t)&KeepUniques);                     // mov rax, KeepUniques
		Emit(b, { 0xff, 0xd0 });                                                         // call rax
		Emit(b, { 0x48, 0x83, 0xc4, 0x28 });                                             // add rsp, 0x28
		Emit(b, { 0x84, 0xc0 });                                                         // test al, al
		Emit(b, { 0x41, 0x5b, 0x41, 0x5a, 0x41, 0x59, 0x41, 0x58, 0x5a, 0x59, 0x58 });   // pop r11 r10 r9 r8 rdx rcx rax (flags kept)
	}
	static void EmitJmp(std::vector<uint8_t>& b, uintptr_t to) { Emit(b, { 0xff, 0x25, 0, 0, 0, 0 }); Emit64(b, to); }   // jmp [rip] to (14 bytes)

	// CanConstruct, the required district: rdi found -> as the game does; else ask FindReplacingDistrict(queue r13, type ebp).
	static std::vector<uint8_t> ConstructDistrictStub(uintptr_t b0) {
		std::vector<uint8_t> b;
		Emit(b, { 0x48, 0x85, 0xff });                   // test rdi, rdi
		Emit(b, { 0x75, 0x00 });                         // jnz found (rel8 filled below)
		const size_t jnzAt = b.size() - 1, from = b.size();
		Emit(b, { 0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53 });   // push rax rcx rdx r8 r9 r10 r11
		Emit(b, { 0x48, 0x83, 0xec, 0x28 });             // sub rsp, 0x28
		Emit(b, { 0x4c, 0x89, 0xe9 });                   // mov rcx, r13 (queue)
		Emit(b, { 0x8b, 0xd5 });                         // mov edx, ebp (required district)
		Emit(b, { 0x48, 0xb8 }); Emit64(b, (uint64_t)&FindReplacingDistrict);   // mov rax, FindReplacingDistrict
		Emit(b, { 0xff, 0xd0 });                         // call rax
		Emit(b, { 0x48, 0x8b, 0xf8 });                   // mov rdi, rax
		Emit(b, { 0x48, 0x83, 0xc4, 0x28 });             // add rsp, 0x28
		Emit(b, { 0x41, 0x5b, 0x41, 0x5a, 0x41, 0x59, 0x41, 0x58, 0x5a, 0x59, 0x58 });   // pop r11 r10 r9 r8 rdx rcx rax
		Emit(b, { 0x48, 0x85, 0xff });                   // test rdi, rdi
		Emit(b, { 0x74, 0x0e });                         // jz none (skip the found jmp)
		b[jnzAt] = (uint8_t)(b.size() - from);           // found:
		EmitJmp(b, b0 + CONSTRUCT_DISTRICT_FOUND);
		EmitJmp(b, b0 + CONSTRUCT_DISTRICT_NONE);        // none: as the game does
		return b;
	}

	// CanConstruct, a new building's required district: rax found -> as the game does; else FindReplacingDistrict(queue r13,
	// owner's version ebx) into rax and rdi.
	static std::vector<uint8_t> NewBuildingDistrictStub(uintptr_t b0) {
		std::vector<uint8_t> b;
		Emit(b, { 0x48, 0x85, 0xc0 });                   // test rax, rax
		Emit(b, { 0x75, 0x00 });                         // jnz found (rel8 filled below)
		const size_t jnzAt = b.size() - 1, from = b.size();
		Emit(b, { 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x50 });   // push rcx rdx r8 r9 r10 r11 rax (rax slot keeps alignment)
		Emit(b, { 0x48, 0x83, 0xec, 0x28 });             // sub rsp, 0x28
		Emit(b, { 0x4c, 0x89, 0xe9 });                   // mov rcx, r13 (queue)
		Emit(b, { 0x8b, 0xd3 });                         // mov edx, ebx (the owner's version of the required district)
		Emit(b, { 0x48, 0xb8 }); Emit64(b, (uint64_t)&FindReplacingDistrict);   // mov rax, FindReplacingDistrict
		Emit(b, { 0xff, 0xd0 });                         // call rax
		Emit(b, { 0x48, 0x83, 0xc4, 0x28 });             // add rsp, 0x28
		Emit(b, { 0x48, 0x83, 0xc4, 0x08 });             // add rsp, 8 (drop the saved rax: the result stays in rax)
		Emit(b, { 0x41, 0x5b, 0x41, 0x5a, 0x41, 0x59, 0x41, 0x58, 0x5a, 0x59 });   // pop r11 r10 r9 r8 rdx rcx
		Emit(b, { 0x48, 0x8b, 0xf8 });                   // mov rdi, rax
		Emit(b, { 0x48, 0x85, 0xc0 });                   // test rax, rax
		Emit(b, { 0x74, 0x0e });                         // jz none (skip the found jmp)
		b[jnzAt] = (uint8_t)(b.size() - from);           // found:
		EmitJmp(b, b0 + NEW_BUILDING_DISTRICT_FOUND);
		EmitJmp(b, b0 + NEW_BUILDING_DISTRICT_NONE);     // none: as the game does
		return b;
	}

	// Transfer, districts: the replaced instruction run first; a foreign unique (-1) is kept when the new owner says so.
	static std::vector<uint8_t> TransferDistrictStub(uintptr_t b0) {
		std::vector<uint8_t> b;
		Emit(b, { 0x8b, 0xf8 });                         // mov edi, eax
		Emit(b, { 0x83, 0xf8, 0xff });                   // cmp eax, -1
		Emit(b, { 0x0f, 0x85 });                         // jne own (rel32 filled below)
		const size_t jneAt = b.size(); Emit(b, { 0, 0, 0, 0 });
		EmitKeepCall(b);
		Emit(b, { 0x74, 0x11 });                         // jz fallback (skip mov edi + jmp create: 3 + 14 bytes)
		Emit(b, { 0x41, 0x8b, 0x3e });                   // mov edi, [r14] (the saved district)
		EmitJmp(b, b0 + TRANSFER_DISTRICT_CREATE);       // create it
		EmitJmp(b, b0 + TRANSFER_DISTRICT_FALLBACK);     // fallback: the district it replaces, as the game does
		const int32_t rel = (int32_t)(b.size() - (jneAt + 4));
		memcpy(&b[jneAt], &rel, 4);
		EmitJmp(b, b0 + TRANSFER_DISTRICT_OWN);          // own: the new owner's version, as the game does
		return b;
	}

	// Transfer, buildings: same version -> keep as the game does; otherwise keep it too when the new owner says so.
	static std::vector<uint8_t> TransferBuildingStub(uintptr_t b0) {
		std::vector<uint8_t> b;
		Emit(b, { 0x45, 0x3b, 0xfe });                   // cmp r15d, r14d
		Emit(b, { 0x74, 0x2f });                         // je keep (skip the keep call 47 bytes ... see below)
		const size_t jeAt = b.size() - 1;
		const size_t start = b.size();
		EmitKeepCall(b);
		Emit(b, { 0x75, 0x0e });                         // jnz keep (skip the swap jmp)
		EmitJmp(b, b0 + TRANSFER_BUILDING_SWAP);         // swap, as the game does
		b[jeAt] = (uint8_t)(b.size() - start);           // je keep lands here
		EmitJmp(b, b0 + TRANSFER_BUILDING_KEEP);         // keep
		return b;
	}

	// A 5-byte jmp rel32 at site to stub, the rest of `len` bytes nop.
	static bool JumpTo(uintptr_t site, size_t len, uintptr_t stub) {
		const intptr_t rel = (intptr_t)stub - (intptr_t)(site + 5);
		if (rel > INT32_MAX || rel < INT32_MIN || len < 5) return false;
		uint8_t code[16];
		code[0] = 0xe9;
		const int32_t r = (int32_t)rel;
		memcpy(code + 1, &r, 4);
		for (size_t i = 5; i < len; i++) code[i] = 0x90;
		DWORD old = 0;
		if (!VirtualProtect((void*)site, len, PAGE_EXECUTE_READWRITE, &old)) return false;
		memcpy((void*)site, code, len);
		VirtualProtect((void*)site, len, old, &old);
		FlushInstructionCache(GetCurrentProcess(), (void*)site, len);
		return true;
	}

	// Points the 6-byte jne / je (0f 85 / 0f 84 rel32) at site to stub.
	static bool Redirect(uintptr_t site, uintptr_t stub) {
		const intptr_t rel = (intptr_t)stub - (intptr_t)(site + 6);
		if (rel > INT32_MAX || rel < INT32_MIN) return false;
		DWORD old = 0;
		if (!VirtualProtect((void*)site, 6, PAGE_EXECUTE_READWRITE, &old)) return false;
		const int32_t r = (int32_t)rel;
		memcpy((void*)(site + 2), &r, 4);
		VirtualProtect((void*)site, 6, old, &old);
		FlushInstructionCache(GetCurrentProcess(), (void*)site, 6);
		return true;
	}

	void Create() {
		if (gOk) return;   // the patches stay in place when Dev CE starts again in the same process
		const uintptr_t b = Runtime::GameCoreAddress;
		for (const Check& c : kChecks) {
			if (memcmp((void*)(b + c.rva), c.bytes, c.n) != 0) {
				DevBridge::Log("[FounderUniques] %s has unexpected bytes at 0x%llx: founder uniques not available", c.name, (unsigned long long)c.rva);
				return;
			}
		}
		EditPlayer = (EditPlayerFn)(b + EDIT_PLAYER_OFFSET);
		DistrictIndex = (DistrictIndexFn)(b + DISTRICT_INDEX_OFFSET);
		DistrictDefinitions = (DefinitionsFn)(b + DISTRICT_DEFINITIONS_OFFSET);
		CityGetDistrict = (GetDistrictFn)(b + CITY_GET_DISTRICT_OFFSET);
		gKey = ((MakeHashFn)(b + MAKE_HASH_OFFSET))(PROPERTY);
		gKeepKey = ((MakeHashFn)(b + MAKE_HASH_OFFSET))(KEEP_PROPERTY);

		const std::vector<uint8_t> unitStub = Stub({ 0x49, 0x8b, 0xce, 0x8b, 0xd7 },          // mov rcx, r14; mov edx, edi
			(void*)&AllowUnit, b + CAN_TRAIN_PASS, b + CAN_TRAIN_FAIL);
		const std::vector<uint8_t> buildingStub = Stub({ 0x49, 0x8b, 0xcd, 0x8b, 0xd5 },      // mov rcx, r13; mov edx, ebp
			(void*)&AllowBuilding, b + CAN_CONSTRUCT_PASS, b + CAN_CONSTRUCT_FAIL);
		const std::vector<uint8_t> districtStub = Stub({ 0x48, 0x8b, 0xcf, 0x8b, 0xd3 },      // mov rcx, rdi; mov edx, ebx
			(void*)&AllowDistrict, b + CAN_ZONE_PASS, b + CAN_ZONE_FAIL);
		uint8_t* mem = (uint8_t*)AllocNear(b + CAN_TRAIN_VERSION_JNE, 0x1000);
		if (mem == nullptr) {
			DevBridge::Log("[FounderUniques] no memory near GameCore: founder uniques not available");
			return;
		}
		memcpy(mem, unitStub.data(), unitStub.size());
		memcpy(mem + 0x80, buildingStub.data(), buildingStub.size());
		memcpy(mem + 0x100, districtStub.data(), districtStub.size());
		const std::vector<uint8_t> transferDistrictStub = TransferDistrictStub(b);
		const std::vector<uint8_t> transferBuildingStub = TransferBuildingStub(b);
		memcpy(mem + 0x180, transferDistrictStub.data(), transferDistrictStub.size());
		memcpy(mem + 0x200, transferBuildingStub.data(), transferBuildingStub.size());
		const std::vector<uint8_t> constructDistrictStub = ConstructDistrictStub(b);
		memcpy(mem + 0x280, constructDistrictStub.data(), constructDistrictStub.size());
		const std::vector<uint8_t> newBuildingDistrictStub = NewBuildingDistrictStub(b);
		memcpy(mem + 0x300, newBuildingDistrictStub.data(), newBuildingDistrictStub.size());
		FlushInstructionCache(GetCurrentProcess(), mem, 0x1000);
		const bool ok = Redirect(b + CAN_TRAIN_VERSION_JNE, (uintptr_t)mem)
			&& Redirect(b + CAN_CONSTRUCT_VERSION_JNE, (uintptr_t)(mem + 0x80))
			&& Redirect(b + CAN_ZONE_EVER_JE, (uintptr_t)(mem + 0x100))
			&& JumpTo(b + TRANSFER_DISTRICT_SITE, 7, (uintptr_t)(mem + 0x180))
			&& JumpTo(b + TRANSFER_BUILDING_SITE, 9, (uintptr_t)(mem + 0x200))
			&& JumpTo(b + CONSTRUCT_DISTRICT_SITE, 5, (uintptr_t)(mem + 0x280))
			&& JumpTo(b + NEW_BUILDING_DISTRICT_SITE, 9, (uintptr_t)(mem + 0x300));
		gOk = ok;
		DevBridge::Log("[FounderUniques] %s: city property %s >= 1 lets a city build its founder's units, buildings and districts; "
			"player property %s >= 1 keeps the unique districts and buildings of cities the player takes",
			ok ? "installed" : "FAILED", PROPERTY, KEEP_PROPERTY);
	}
}
