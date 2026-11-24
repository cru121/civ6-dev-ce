// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstdint>

// One shared hook on GlobalParameters::Initialize, the game's read of the GlobalParameters table when the gameplay database loads.
// Features that read their own tables or parameters at that moment (city-centre specialists, anarchy) add a callback here, since
// MinHook allows one hook per function and each feature would otherwise see the other's patched prologue and refuse to install.
//   AddPost(fn)    fn(parameters, connection) runs after the game's function, in the order added; connection is the database
//                  connection (Database::IDatabaseConnection1*), may be null
namespace GlobalParametersHook {
	typedef void(__fastcall* Fn)(void* parameters, void* connection);

	constexpr uintptr_t GLOBAL_PARAMETERS_INITIALIZE_OFFSET = 0x1f0960;   // void GlobalParameters::Initialize(this, IDatabaseConnection1*)

	// Checks the function's first bytes and installs the hook (once). False: the function is not the expected one, or hooking failed.
	bool Ensure();
	void AddPost(Fn fn);
}
