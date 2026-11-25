// SPDX-License-Identifier: AGPL-3.0-only
#include "PurchaseCanStartHook.h"
#include "Runtime.h"
#include "DevBridge.h"
#include <cstring>

namespace PurchaseCanStartHook {
	static Fn gBase = nullptr;
	static Fn gAround = nullptr;
	static DecideFn gDeciders[4];
	static int gDeciderCount = 0;
	static bool gState = false, gTried = false;

	static bool __fastcall Dispatch(void* handler, void* city, void* district, void* command, bool testOnly, void* results) {
		for (int i = 0; i < gDeciderCount; ++i) {
			const int r = gDeciders[i](handler, city, district, command, testOnly, results);
			if (r >= 0) return r != 0;
		}
		return gAround != nullptr ? gAround(handler, city, district, command, testOnly, results)
			: gBase(handler, city, district, command, testOnly, results);
	}

	bool Ensure() {
		if (gTried) return gState;
		gTried = true;
		static const uint8_t kPrologue[16] = { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };
		const uintptr_t b = Runtime::GameCoreAddress;
		if (memcmp((void*)(b + XP2_PURCHASE_CAN_START_OFFSET), kPrologue, sizeof(kPrologue)) != 0) {
			DevBridge::Log("[PurchaseCanStartHook] XP2 Purchase::CanStart has unexpected bytes at 0x%llx: the features that need it are not available", (unsigned long long)XP2_PURCHASE_CAN_START_OFFSET);
			return false;
		}
		LPVOID target = (LPVOID)(b + XP2_PURCHASE_CAN_START_OFFSET);
		if (MH_CreateHook(target, (LPVOID)&Dispatch, (LPVOID*)&gBase) != MH_OK || MH_EnableHook(target) != MH_OK) {
			DevBridge::Log("[PurchaseCanStartHook] the hook could not be installed: the features that need it are not available");
			return false;
		}
		gState = true;
		return true;
	}

	void AddDecider(DecideFn fn) { if (gDeciderCount < 4) gDeciders[gDeciderCount++] = fn; }
	void SetAround(Fn fn) { gAround = fn; }
	Fn Base() { return gBase; }
}
