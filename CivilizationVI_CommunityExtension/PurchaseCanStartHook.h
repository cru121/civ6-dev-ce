// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// One shared hook on City::Commands::XP2::Purchase::CanStart (the Gathering Storm purchase check: UI listing, the purchase command
// and the AI). Two features need it (local great people answers for its own great person purchases; gold purchase unlocks filters
// the game's answer for everything else), and MinHook allows one hook per function, so each of them used to see the other's
// patched prologue and refuse to install.
//   AddDecider(fn)  fn(...) runs first, in the order added: 1 / 0 = the answer (the purchase is the feature's own), -1 = not its
//                   purchase, ask the next one (LocalGreatPeople)
//   SetAround(fn)   fn(...) answers every purchase no decider took and calls Base() itself (GoldPurchase); at most one
//   Base()          the game's own function
namespace PurchaseCanStartHook {
	typedef bool(__fastcall* Fn)(void* handler, void* city, void* district, void* command, bool testOnly, void* results);
	typedef int(__fastcall* DecideFn)(void* handler, void* city, void* district, void* command, bool testOnly, void* results);

	constexpr uintptr_t XP2_PURCHASE_CAN_START_OFFSET = 0x74ef80;   // bool City::Commands::XP2::Purchase::CanStart(handler, city, district, command, bool, results)

	// Checks the function's first bytes and installs the hook (once). False: the function is not the expected one, or hooking failed.
	bool Ensure();
	void AddDecider(DecideFn fn);
	void SetAround(Fn fn);
	Fn Base();
}
