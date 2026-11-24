// SPDX-License-Identifier: AGPL-3.0-only
#include "GlobalParametersHook.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <cstring>

namespace GlobalParametersHook {
	static Fn gBase = nullptr;
	static Fn gPost[4];
	static int gPostCount = 0;
	static bool gState = false, gTried = false;

	static void __fastcall Dispatch(void* parameters, void* connection) {
		gBase(parameters, connection);
		for (int i = 0; i < gPostCount; ++i) gPost[i](parameters, connection);
	}

	bool Ensure() {
		if (gTried) return gState;
		gTried = true;
		static const uint8_t kPrologue[16] = { 0x48, 0x8b, 0xc4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x70, 0x10, 0x57, 0x48, 0x81, 0xec, 0x90 };
		const uintptr_t b = Runtime::GameCoreAddress;
		if (memcmp((void*)(b + GLOBAL_PARAMETERS_INITIALIZE_OFFSET), kPrologue, sizeof(kPrologue)) != 0) {
			DevBridge::Log("[GlobalParametersHook] GlobalParameters::Initialize has unexpected bytes at 0x%llx: the features that need it are not available", (unsigned long long)GLOBAL_PARAMETERS_INITIALIZE_OFFSET);
			return false;
		}
		LPVOID target = (LPVOID)(b + GLOBAL_PARAMETERS_INITIALIZE_OFFSET);
		if (MH_CreateHook(target, (LPVOID)&Dispatch, (LPVOID*)&gBase) != MH_OK || MH_EnableHook(target) != MH_OK) {
			DevBridge::Log("[GlobalParametersHook] the hook could not be installed: the features that need it are not available");
			return false;
		}
		gState = true;
		return true;
	}

	void AddPost(Fn fn) { if (gPostCount < 4) gPost[gPostCount++] = fn; }
}
