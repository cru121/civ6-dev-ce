#include <windows.h>
#include <iostream>
#include "HavokScript.h"
#include <set>
#include <cstring>
#include <mutex>
#include "Runtime.h"
#include "MemoryManipulation.h"
#include "ProxyTypes.h"
#include <cmath>
#include <algorithm>
#include "EconomicManager.h"
#include "Plot.h"
#include "PlayerGovernors.h"
#include "PlayerInfluence.h"
#include "GameDiplomacy.h"
#include "EmergencyManager.h"
#include "CultureManager.h"
#include "Game.h"
#include "CityTradeManager.h"
#include "PlayerCities.h"
#include "GovernorManager.h"
#include "Player.h"
#include "UnitManager.h"
#include "Unit.h"
#include "AI.h"
#include "AIDistrictScores.h"
#include "EventSystems.h"
#include "GameProcessor.h"
#include "VetoEvents.h"
#include "TechGates.h"
#include "DistrictCitizens.h"
#include "CitySpecialists.h"
#include "NationalParks.h"
#include "GWArchive.h"
#include "GreatPersonAssign.h"
#include "UnitCommandActions.h"
#include "UnitPropertyRequirement.h"
#include "UnitUpgradeFallback.h"
#include "UnitUpgradeRules.h"
#include "DevBridge.h"
#include "LuaHooks.h"
#include "LuaDebugger.h"
#include "TerrainView.h"
#include "AudioPlayer.h"
#include "BankTrace.h"
#include "Features.h"
#include "BuildingGates.h"
#include "FounderUniques.h"
#include "CityRadius.h"
#include "GoldPurchase.h"
#include "FoodProduction.h"
#include "BarbarianPeace.h"
#include "Anarchy.h"
#include "HiddenNationality.h"
#include "UnitStealth.h"
#include "LocalGreatPeople.h"
#include "MovementRules.h"
#include "TradeRouteCollections.h"
#include "TradeRouteYields.h"

static std::once_flag g_initFlag;
static bool g_consoleAllocated = false;
static bool g_initOk = false;

ProxyTypes::DllCreateGameContext base_DllCreateGameContext;
ProxyTypes::DllDestroyGameContext base_DllDestroyGameContext;

ProxyTypes::SetMaxTurns SetMaxTurns;

ProxyTypes::CCallWithErrorHandling CCallWithErrorHandling;

ProxyTypes::RegisterScriptData base_RegisterScriptData;
ProxyTypes::RegisterScriptData orig_RegisterScriptData;

ProxyTypes::RegisterScriptDataForUI base_RegisterScriptDataForUI;
ProxyTypes::RegisterScriptDataForUI orig_RegisterScriptDataForUI;

ProxyTypes::GlobalParameters_Initialize base_GlobalParameters_Initialize;
ProxyTypes::GlobalParameters_Initialize orig_GlobalParameters_Initialize;

ProxyTypes::GlobalParameters_Get GlobalParameters_Get;

ProxyTypes::ApplyTourism ApplyTourism;
ProxyTypes::GetPlayersToProcess GetPlayersToProcess;

void PushSharedGlobals(hks::lua_State* L) {
    PushLuaMethod(L, MemoryManipulation::LuaExport::lMem, "lMem", hks::LUA_GLOBAL, "Mem");
    PushLuaMethod(L, MemoryManipulation::LuaExport::lObjMem, "lObjMem", hks::LUA_GLOBAL, "ObjMem");
    PushLuaMethod(L, MemoryManipulation::LuaExport::lRegisterCallEvent, "lRegisterCallEvent", hks::LUA_GLOBAL, "RegisterCallEvent");
    PushLuaMethod(L, EventSystems::lRegisterProcessor, "lRegisterProcessor", hks::LUA_GLOBAL, "RegisterProcessor");
    PushLuaMethod(L, EventSystems::lProcessorTest, "lProcessorTest", hks::LUA_GLOBAL, "ProcessorTest");

    MemoryManipulation::LuaExport::PushFieldTypes(L);
    DevBridge::RegisterGlobals(L);
    AudioPlayer::RegisterGlobals(L);
    LuaHooks::RegisterGlobals(L);
    LuaDebugger::RegisterGlobals(L);
}

void __cdecl Hook_RegisterScriptData(hks::lua_State* L) {
    std::cout << "Registering lua globals!\n";
    DevBridgeStates[0] = L;    // main gameplay Lua state (read by the Frida live tool)
    DevBridge::Log("[DevBridge] gameplay lua_State = %p", (void*)L);

    PushSharedGlobals(L);
    AI::DistrictScores::RegisterLua(L);    // CE_AI* district-score API (henno / Civ Supply Chains); inert until a mod publishes a policy
    NationalParks::ResetRules();    // a new game context: the park rules are pushed again by the gameplay script
    CCallWithErrorHandling(L, CityTradeManager::Register, NULL);
    CCallWithErrorHandling(L, CultureManager::Register, NULL);
    CCallWithErrorHandling(L, EmergencyManager::Register, NULL);
    CCallWithErrorHandling(L, EconomicManager::Register, NULL);
    CCallWithErrorHandling(L, GovernorManager::Register, NULL);
    CCallWithErrorHandling(L, AI::CongressSupport::RegisterOutcomeTypes, NULL);
    CCallWithErrorHandling(L, AI::Espionage::RegisterAIEspionageManager, NULL);
    CCallWithErrorHandling(L, NationalParks::Register, NULL);
    CCallWithErrorHandling(L, GWArchive::Register, NULL);
    CCallWithErrorHandling(L, CitySpecialists::Register, NULL);
    Features::NewGame();    // a new game context: read the feature capabilities again
    UnitCommandActions::ResetForNewGame();    // a new game context: the command definitions are pushed again by the gameplay script
    CCallWithErrorHandling(L, UnitCommandActions::Register, NULL);
    UnitUpgradeRules::ResetForNewGame();    // a new game context: the upgrade rules are pushed again by the gameplay script
    CCallWithErrorHandling(L, UnitUpgradeRules::Register, NULL);

    base_RegisterScriptData(L);
}

void __cdecl Hook_RegisterScriptDataForUI(hks::lua_State* _, hks::lua_State* L) {
    std::cout << "Registering cache lua globals!\n";
    DevBridgeStates[1] = L;    // UI cache Lua state
    DevBridge::Log("[DevBridge] ui lua_State = %p", (void*)L);

    PushSharedGlobals(L);
    CCallWithErrorHandling(L, NationalParks::RegisterUI, NULL);
    CCallWithErrorHandling(L, UnitCommandActions::RegisterUI, NULL);
    CCallWithErrorHandling(L, UnitUpgradeRules::RegisterUI, NULL);

    base_RegisterScriptDataForUI(_, L);
}

#pragma region Offsets
constexpr uintptr_t CURRENT_GAME_OFFSET = 0xb8aa60;

constexpr uintptr_t REGISTER_SCRIPT_DATA_OFFSET = 0x5bdb00;
constexpr uintptr_t C_CALL_WITH_ERROR_HANDLING_OFFSET = 0x9ad8e0;
constexpr uintptr_t REGISTER_SCRIPT_DATA_FOR_UI_OFFSET = 0x5bddc0;
constexpr uintptr_t SET_MAX_TURNS_OFFSET = 0x5979a0;
constexpr uintptr_t GLOBAL_PARAMETERS_INITIALIZE_OFFSET = 0x1f0960;
constexpr uintptr_t GLOBAL_PARAMETERS_GET_OFFSET = 0x1f07e0;
constexpr uintptr_t APPLY_TOURISM_OFFSET = 0x27a7b0;
constexpr uintptr_t GET_PLAYERS_TO_PROCESS_OFFSET = 0x49d50;
#pragma endregion

static void InitHooks() {
    std::cout << "Initializing hooks ...\n";
    using namespace Runtime;

    CCallWithErrorHandling = GetGameCoreGlobalAt<ProxyTypes::CCallWithErrorHandling>(C_CALL_WITH_ERROR_HANDLING_OFFSET);

    SetMaxTurns = GetGameCoreGlobalAt<ProxyTypes::SetMaxTurns>(SET_MAX_TURNS_OFFSET);

    GlobalParameters_Get = GetGameCoreGlobalAt<ProxyTypes::GlobalParameters_Get>(GLOBAL_PARAMETERS_GET_OFFSET);
    ApplyTourism = GetGameCoreGlobalAt<ProxyTypes::ApplyTourism>(APPLY_TOURISM_OFFSET);
    GetPlayersToProcess = GetGameCoreGlobalAt<ProxyTypes::GetPlayersToProcess>(GET_PLAYERS_TO_PROCESS_OFFSET);

    // Qualifies the original GameCore image before our registration detours modify it; failure only disables this optional API.
    if (!AI::DistrictScores::Create()) {
        MainLogger->Warn("District-score capability unavailable; its policy remains disabled.");
    }

    orig_RegisterScriptData = GetGameCoreGlobalAt<ProxyTypes::RegisterScriptData>(REGISTER_SCRIPT_DATA_OFFSET);
    CreateHook(orig_RegisterScriptData, &Hook_RegisterScriptData, &base_RegisterScriptData);

    orig_RegisterScriptDataForUI = GetGameCoreGlobalAt<ProxyTypes::RegisterScriptDataForUI>(REGISTER_SCRIPT_DATA_FOR_UI_OFFSET);
    CreateHook(orig_RegisterScriptDataForUI, &Hook_RegisterScriptDataForUI, &base_RegisterScriptDataForUI);

    Features::Init(Runtime::GameCoreAddress);    // before every feature that is switched by a game capability
    EconomicManager::Create();
    Plot::Create();
    PlayerGovernors::Create();
    PlayerInfluence::Create();
    GameDiplomacy::Create();
    EmergencyManager::Create();
    CultureManager::Create();
    Game::Create();
    CityTradeManager::Create();
    PlayerCities::Create();
    Player::Create();
    UnitManager::Create();
    Unit::Create();
    AI::CongressSupport::Create();
    AI::Espionage::Create();
    NationalParks::Create();
    GWArchive::Create();
    GameProcessor::Create();
    VetoEvents::Create();
    TechGates::Create();
    DistrictCitizens::Create();
    CitySpecialists::Create();
    DevBridge::Create();
    GreatPersonAssign::Create();
    UnitCommandActions::Create();
    UnitPropertyRequirement::Create();
    UnitUpgradeFallback::Create();
    UnitUpgradeRules::Create();
    TerrainView::Create();
    BuildingGates::Create();
    FounderUniques::Create();
    CityRadius::Create();
    GoldPurchase::Create();
    FoodProduction::Create();
    BarbarianPeace::Create();
    Anarchy::Create();
    UnitStealth::Create();
    HiddenNationality::Create();
    LocalGreatPeople::Create();
    MovementRules::Create();
    TradeRouteYields::Create();
    TradeRouteCollections::Create();

    std::cout << "Hooks initialized!\n";
}

// Runs once, on the first DllCreateGameContext call (never from DllMain: LoadLibrary is not allowed under the loader lock).
// Loads the original GameCore, resolves its create/destroy entry points, installs the hooks.
static void InitializeProxy() {
    Runtime::Create();
    if (!Runtime::GameCore) {
        return;
    }
    base_DllCreateGameContext = (ProxyTypes::DllCreateGameContext)GetProcAddress(Runtime::GameCore, "DllCreateGameContext");
    base_DllDestroyGameContext = (ProxyTypes::DllDestroyGameContext)GetProcAddress(Runtime::GameCore, "DllDestroyGameContext");
    if (!base_DllCreateGameContext || !base_DllDestroyGameContext) {
        Runtime::MainLogger->Error("Could not find DllCreateGameContext / DllDestroyGameContext in the original GameCore!");
        return;
    }

    Runtime::InitMinHook();
    {
        HMODULE self = nullptr;
        char dllPath[MAX_PATH] = { 0 };
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&InitializeProxy, &self);
        GetModuleFileNameA(self, dllPath, MAX_PATH);
        char* slash = strrchr(dllPath, '\\');
        if (slash) *slash = 0;
        BankTrace::Install(dllPath);
    }
    hks::InitHavokScript();
    InitHooks();
    g_initOk = true;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD  ul_reason_for_call, LPVOID lpReserved) {
    int EnableConsole = GetPrivateProfileIntA("Settings", "EnableConsole", 0, "./CommunityExtension.ini");
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        if (EnableConsole) {
            Runtime::InitConsole();
            g_consoleAllocated = true;
        }
        // Pin this DLL for the life of the process. During the pre-game mod switch the game logs "Failed to load GameCore DLL" and unloads us; MainThread may
        // still be inside LoadLibraryW then, and writing its result into the unloaded module crashed the game (GameCore_XP2_CE_FinalRelease.dl_unloaded, access
        // violation at the instruction after that LoadLibraryW). Our hooks and the original GameCore we load are never safe to unload anyway.
        {
            HMODULE pinned = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&DllMain, &pinned);
        }
        break;
    case DLL_PROCESS_DETACH:
        if (g_consoleAllocated) {
            Runtime::CloseConsole();
        }
        Runtime::Destroy();
        break;
    }
    return TRUE;
}

extern "C" {
    __declspec(dllexport) void* __cdecl DllCreateGameContext(void) {
        std::call_once(g_initFlag, InitializeProxy);
        if (!g_initOk) {
            return nullptr;
        }
        AI::DistrictScores::Reset();    // policy is per game context; hooks stay installed
        return base_DllCreateGameContext();
    }

    // A real export instead of a forwarder (WildW, 2026-11-03): a forwarded export is resolved by the loader when the game looks the
    // name up, which can happen before the original GameCore is loaded (error 127). Our old workaround, loading GameCore on a thread
    // started in DllMain, raced with that lookup. This function always exists; GameCore is loaded on the first DllCreateGameContext.
    __declspec(dllexport) void __cdecl DllDestroyGameContext(void* context) {
        AI::DistrictScores::Reset();
        if (base_DllDestroyGameContext) {
            base_DllDestroyGameContext(context);
        }
    }
}

#pragma region ExportRedirectors
#pragma comment(linker,"/export:??4HksCompilerSettings@@QEAAAEAU0@$$QEAU0@@Z=GameCore_XP2_FinalRelease.??4HksCompilerSettings@@QEAAAEAU0@$$QEAU0@@Z,@1")
#pragma comment(linker,"/export:??4HksCompilerSettings@@QEAAAEAU0@AEBU0@@Z=GameCore_XP2_FinalRelease.??4HksCompilerSettings@@QEAAAEAU0@AEBU0@@Z,@2")
#pragma comment(linker,"/export:??4HksFixedHeapSettings@@QEAAAEAV0@$$QEAV0@@Z=GameCore_XP2_FinalRelease.??4HksFixedHeapSettings@@QEAAAEAV0@$$QEAV0@@Z,@3")
#pragma comment(linker,"/export:??4HksFixedHeapSettings@@QEAAAEAV0@AEBV0@@Z=GameCore_XP2_FinalRelease.??4HksFixedHeapSettings@@QEAAAEAV0@AEBV0@@Z,@4")
#pragma comment(linker,"/export:??4HksStateSettings@@QEAAAEAV0@$$QEAV0@@Z=GameCore_XP2_FinalRelease.??4HksStateSettings@@QEAAAEAV0@$$QEAV0@@Z,@5")
#pragma comment(linker,"/export:??4HksStateSettings@@QEAAAEAV0@AEBV0@@Z=GameCore_XP2_FinalRelease.??4HksStateSettings@@QEAAAEAV0@AEBV0@@Z,@6")
#pragma comment(linker,"/export:?_isHksGlobalMemoTestingMode@HksCompilerSettings@@QEBAHXZ=GameCore_XP2_FinalRelease.?_isHksGlobalMemoTestingMode@HksCompilerSettings@@QEBAHXZ,@7")
#pragma comment(linker,"/export:?_setHksGlobalMemoTestingMode@HksCompilerSettings@@QEAAXH@Z=GameCore_XP2_FinalRelease.?_setHksGlobalMemoTestingMode@HksCompilerSettings@@QEAAXH@Z,@8")
#pragma comment(linker,"/export:?getBytecodeSharingFormat@HksCompilerSettings@@QEBA?AW4BytecodeSharingFormat@1@XZ=GameCore_XP2_FinalRelease.?getBytecodeSharingFormat@HksCompilerSettings@@QEBA?AW4BytecodeSharingFormat@1@XZ,@9")
#pragma comment(linker,"/export:?getIntLiteralsEnabled@HksCompilerSettings@@QEBA?AW4IntLiteralOptions@1@XZ=GameCore_XP2_FinalRelease.?getIntLiteralsEnabled@HksCompilerSettings@@QEBA?AW4IntLiteralOptions@1@XZ,@10")
#pragma comment(linker,"/export:?getStrip@HksCompilerSettings@@QEBAPEAPEBDXZ=GameCore_XP2_FinalRelease.?getStrip@HksCompilerSettings@@QEBAPEAPEBDXZ,@11")
#pragma comment(linker,"/export:?hks_getcontext@@YAPEAXPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?hks_getcontext@@YAPEAXPEAUlua_State@@@Z,@12")
#pragma comment(linker,"/export:?hks_isstruct@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hks_isstruct@@YAHPEAUlua_State@@H@Z,@13")
#pragma comment(linker,"/export:?hks_rawgetslot@@YAXPEAUlua_State@@HPEBDH@Z=GameCore_XP2_FinalRelease.?hks_rawgetslot@@YAXPEAUlua_State@@HPEBDH@Z,@14")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAF@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAF@Z,@15")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAG@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAG@Z,@16")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAH@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAH@Z,@17")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAI@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAI@Z,@18")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAJ@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAJ@Z,@19")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAK@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAK@Z,@20")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAM@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAM@Z,@21")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAN@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAN@Z,@22")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAPEBD@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAPEBD@Z,@23")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_J@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_J@Z,@24")
#pragma comment(linker,"/export:?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_K@Z=GameCore_XP2_FinalRelease.?hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_K@Z,@25")
#pragma comment(linker,"/export:?hks_rawsetslot@@YAXPEAUlua_State@@HPEBDH@Z=GameCore_XP2_FinalRelease.?hks_rawsetslot@@YAXPEAUlua_State@@HPEBDH@Z,@26")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH1@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH1@Z,@27")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHF@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHF@Z,@28")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHG@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHG@Z,@29")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHH@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHH@Z,@30")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHI@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHI@Z,@31")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHJ@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHJ@Z,@32")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHK@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHK@Z,@33")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHM@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHM@Z,@34")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHN@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHN@Z,@35")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHPEBX@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHPEBX@Z,@36")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_J@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_J@Z,@37")
#pragma comment(linker,"/export:?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_K@Z=GameCore_XP2_FinalRelease.?hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_K@Z,@38")
#pragma comment(linker,"/export:?hks_setcontext@@YAXPEAUlua_State@@PEAX@Z=GameCore_XP2_FinalRelease.?hks_setcontext@@YAXPEAUlua_State@@PEAX@Z,@39")
#pragma comment(linker,"/export:?hksi_hks_getcontext@@YAPEAXPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?hksi_hks_getcontext@@YAPEAXPEAUlua_State@@@Z,@40")
#pragma comment(linker,"/export:?hksi_hks_isstruct@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_hks_isstruct@@YAHPEAUlua_State@@H@Z,@41")
#pragma comment(linker,"/export:?hksi_hks_rawgetslot@@YAXPEAUlua_State@@HPEBDH@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslot@@YAXPEAUlua_State@@HPEBDH@Z,@42")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAF@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAF@Z,@43")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAG@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAG@Z,@44")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAH@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAH@Z,@45")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAI@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAI@Z,@46")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAJ@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAJ@Z,@47")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAK@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAK@Z,@48")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAM@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAM@Z,@49")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAN@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAN@Z,@50")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAPEBD@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEAPEBD@Z,@51")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_J@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_J@Z,@52")
#pragma comment(linker,"/export:?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_K@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawgetslotv@@YAHPEAUlua_State@@HPEBDHAEA_K@Z,@53")
#pragma comment(linker,"/export:?hksi_hks_rawsetslot@@YAXPEAUlua_State@@HPEBDH@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslot@@YAXPEAUlua_State@@HPEBDH@Z,@54")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHF@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHF@Z,@55")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHG@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHG@Z,@56")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHI@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHI@Z,@57")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHJ@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHJ@Z,@58")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHK@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHK@Z,@59")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHM@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHM@Z,@60")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHN@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDHN@Z,@61")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_J@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_J@Z,@62")
#pragma comment(linker,"/export:?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_K@Z=GameCore_XP2_FinalRelease.?hksi_hks_rawsetslotv@@YAXPEAUlua_State@@HPEBDH_K@Z,@63")
#pragma comment(linker,"/export:?hksi_hks_setcontext@@YAXPEAUlua_State@@PEAX@Z=GameCore_XP2_FinalRelease.?hksi_hks_setcontext@@YAXPEAUlua_State@@PEAX@Z,@64")
#pragma comment(linker,"/export:?hksi_lua_equal@@YAHPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_equal@@YAHPEAUlua_State@@HH@Z,@65")
#pragma comment(linker,"/export:?hksi_lua_getfenv@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_getfenv@@YAXPEAUlua_State@@H@Z,@66")
#pragma comment(linker,"/export:?hksi_lua_getfield@@YAXPEAUlua_State@@HPEBD@Z=GameCore_XP2_FinalRelease.?hksi_lua_getfield@@YAXPEAUlua_State@@HPEBD@Z,@67")
#pragma comment(linker,"/export:?hksi_lua_getmetatable@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_getmetatable@@YAHPEAUlua_State@@H@Z,@68")
#pragma comment(linker,"/export:?hksi_lua_gettable@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_gettable@@YAXPEAUlua_State@@H@Z,@69")
#pragma comment(linker,"/export:?hksi_lua_gettop@@YAHPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?hksi_lua_gettop@@YAHPEAUlua_State@@@Z,@70")
#pragma comment(linker,"/export:?hksi_lua_insert@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_insert@@YAXPEAUlua_State@@H@Z,@71")
#pragma comment(linker,"/export:?hksi_lua_iscfunction@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_iscfunction@@YAHPEAUlua_State@@H@Z,@72")
#pragma comment(linker,"/export:?hksi_lua_isnumber@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_isnumber@@YAHPEAUlua_State@@H@Z,@73")
#pragma comment(linker,"/export:?hksi_lua_isstring@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_isstring@@YAHPEAUlua_State@@H@Z,@74")
#pragma comment(linker,"/export:?hksi_lua_isuserdata@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_isuserdata@@YAHPEAUlua_State@@H@Z,@75")
#pragma comment(linker,"/export:?hksi_lua_lessthan@@YAHPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_lessthan@@YAHPEAUlua_State@@HH@Z,@76")
#pragma comment(linker,"/export:?hksi_lua_next@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_next@@YAHPEAUlua_State@@H@Z,@77")
#pragma comment(linker,"/export:?hksi_lua_objlen@@YA_KPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_objlen@@YA_KPEAUlua_State@@H@Z,@78")
#pragma comment(linker,"/export:?hksi_lua_pushinteger@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_pushinteger@@YAXPEAUlua_State@@H@Z,@79")
#pragma comment(linker,"/export:?hksi_lua_pushlightuserdata@@YAXPEAUlua_State@@PEAX@Z=GameCore_XP2_FinalRelease.?hksi_lua_pushlightuserdata@@YAXPEAUlua_State@@PEAX@Z,@80")
#pragma comment(linker,"/export:?hksi_lua_pushnil@@YAXPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?hksi_lua_pushnil@@YAXPEAUlua_State@@@Z,@81")
#pragma comment(linker,"/export:?hksi_lua_pushnumber@@YAXPEAUlua_State@@N@Z=GameCore_XP2_FinalRelease.?hksi_lua_pushnumber@@YAXPEAUlua_State@@N@Z,@82")
#pragma comment(linker,"/export:?hksi_lua_pushthread@@YAHPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?hksi_lua_pushthread@@YAHPEAUlua_State@@@Z,@83")
#pragma comment(linker,"/export:?hksi_lua_pushvalue@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_pushvalue@@YAXPEAUlua_State@@H@Z,@84")
#pragma comment(linker,"/export:?hksi_lua_rawequal@@YAHPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawequal@@YAHPEAUlua_State@@HH@Z,@85")
#pragma comment(linker,"/export:?hksi_lua_rawget@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawget@@YAXPEAUlua_State@@H@Z,@86")
#pragma comment(linker,"/export:?hksi_lua_rawget_array_lud@@YAPEAXPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawget_array_lud@@YAPEAXPEAUlua_State@@HH@Z,@87")
#pragma comment(linker,"/export:?hksi_lua_rawgeti@@YAXPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawgeti@@YAXPEAUlua_State@@HH@Z,@88")
#pragma comment(linker,"/export:?hksi_lua_rawlength@@YA_KPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawlength@@YA_KPEAUlua_State@@H@Z,@89")
#pragma comment(linker,"/export:?hksi_lua_rawset@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawset@@YAXPEAUlua_State@@H@Z,@90")
#pragma comment(linker,"/export:?hksi_lua_rawset_array@@YAXPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawset_array@@YAXPEAUlua_State@@HH@Z,@91")
#pragma comment(linker,"/export:?hksi_lua_rawset_array_lud@@YAXPEAUlua_State@@HHPEAX@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawset_array_lud@@YAXPEAUlua_State@@HHPEAX@Z,@92")
#pragma comment(linker,"/export:?hksi_lua_rawseti@@YAXPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?hksi_lua_rawseti@@YAXPEAUlua_State@@HH@Z,@93")
#pragma comment(linker,"/export:?hksi_lua_remove@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_remove@@YAXPEAUlua_State@@H@Z,@94")
#pragma comment(linker,"/export:?hksi_lua_replace@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_replace@@YAXPEAUlua_State@@H@Z,@95")
#pragma comment(linker,"/export:?hksi_lua_setfenv@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_setfenv@@YAHPEAUlua_State@@H@Z,@96")
#pragma comment(linker,"/export:?hksi_lua_setfield@@YAXPEAUlua_State@@HPEBD@Z=GameCore_XP2_FinalRelease.?hksi_lua_setfield@@YAXPEAUlua_State@@HPEBD@Z,@97")
#pragma comment(linker,"/export:?hksi_lua_setmetatable@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_setmetatable@@YAHPEAUlua_State@@H@Z,@98")
#pragma comment(linker,"/export:?hksi_lua_settop@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_settop@@YAXPEAUlua_State@@H@Z,@99")
#pragma comment(linker,"/export:?hksi_lua_toboolean@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_toboolean@@YAHPEAUlua_State@@H@Z,@100")
#pragma comment(linker,"/export:?hksi_lua_tocfunction@@YAP6AHPEAUlua_State@@@Z0H@Z=GameCore_XP2_FinalRelease.?hksi_lua_tocfunction@@YAP6AHPEAUlua_State@@@Z0H@Z,@101")
#pragma comment(linker,"/export:?hksi_lua_tointeger@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_tointeger@@YAHPEAUlua_State@@H@Z,@102")
#pragma comment(linker,"/export:?hksi_lua_tolstring@@YAPEBDPEAUlua_State@@HPEA_K@Z=GameCore_XP2_FinalRelease.?hksi_lua_tolstring@@YAPEBDPEAUlua_State@@HPEA_K@Z,@103")
#pragma comment(linker,"/export:?hksi_lua_tonumber@@YANPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_tonumber@@YANPEAUlua_State@@H@Z,@104")
#pragma comment(linker,"/export:?hksi_lua_topointer@@YAPEBXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_topointer@@YAPEBXPEAUlua_State@@H@Z,@105")
#pragma comment(linker,"/export:?hksi_lua_tothread@@YAPEAUlua_State@@PEAU1@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_tothread@@YAPEAUlua_State@@PEAU1@H@Z,@106")
#pragma comment(linker,"/export:?hksi_lua_touserdata@@YAPEAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_touserdata@@YAPEAXPEAUlua_State@@H@Z,@107")
#pragma comment(linker,"/export:?hksi_lua_type@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?hksi_lua_type@@YAHPEAUlua_State@@H@Z,@108")
#pragma comment(linker,"/export:?isEmitStruct@HksCompilerSettings@@QEBAHXZ=GameCore_XP2_FinalRelease.?isEmitStruct@HksCompilerSettings@@QEBAHXZ,@109")
#pragma comment(linker,"/export:?isGlobalMemoization@HksCompilerSettings@@QEBAHXZ=GameCore_XP2_FinalRelease.?isGlobalMemoization@HksCompilerSettings@@QEBAHXZ,@110")
#pragma comment(linker,"/export:?lua_equal@@YAHPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?lua_equal@@YAHPEAUlua_State@@HH@Z,@111")
#pragma comment(linker,"/export:?lua_getfenv@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_getfenv@@YAXPEAUlua_State@@H@Z,@112")
#pragma comment(linker,"/export:?lua_getfield@@YAXPEAUlua_State@@HPEBD@Z=GameCore_XP2_FinalRelease.?lua_getfield@@YAXPEAUlua_State@@HPEBD@Z,@113")
#pragma comment(linker,"/export:?lua_getmetatable@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_getmetatable@@YAHPEAUlua_State@@H@Z,@114")
#pragma comment(linker,"/export:?lua_gettable@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_gettable@@YAXPEAUlua_State@@H@Z,@115")
#pragma comment(linker,"/export:?lua_gettop@@YAHPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?lua_gettop@@YAHPEAUlua_State@@@Z,@116")
#pragma comment(linker,"/export:?lua_insert@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_insert@@YAXPEAUlua_State@@H@Z,@117")
#pragma comment(linker,"/export:?lua_iscfunction@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_iscfunction@@YAHPEAUlua_State@@H@Z,@118")
#pragma comment(linker,"/export:?lua_isnumber@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_isnumber@@YAHPEAUlua_State@@H@Z,@119")
#pragma comment(linker,"/export:?lua_isstring@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_isstring@@YAHPEAUlua_State@@H@Z,@120")
#pragma comment(linker,"/export:?lua_isuserdata@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_isuserdata@@YAHPEAUlua_State@@H@Z,@121")
#pragma comment(linker,"/export:?lua_lessthan@@YAHPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?lua_lessthan@@YAHPEAUlua_State@@HH@Z,@122")
#pragma comment(linker,"/export:?lua_next@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_next@@YAHPEAUlua_State@@H@Z,@123")
#pragma comment(linker,"/export:?lua_objlen@@YA_KPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_objlen@@YA_KPEAUlua_State@@H@Z,@124")
#pragma comment(linker,"/export:?lua_pushinteger@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_pushinteger@@YAXPEAUlua_State@@H@Z,@125")
#pragma comment(linker,"/export:?lua_pushlightuserdata@@YAXPEAUlua_State@@PEAX@Z=GameCore_XP2_FinalRelease.?lua_pushlightuserdata@@YAXPEAUlua_State@@PEAX@Z,@126")
#pragma comment(linker,"/export:?lua_pushnil@@YAXPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?lua_pushnil@@YAXPEAUlua_State@@@Z,@127")
#pragma comment(linker,"/export:?lua_pushnumber@@YAXPEAUlua_State@@N@Z=GameCore_XP2_FinalRelease.?lua_pushnumber@@YAXPEAUlua_State@@N@Z,@128")
#pragma comment(linker,"/export:?lua_pushthread@@YAHPEAUlua_State@@@Z=GameCore_XP2_FinalRelease.?lua_pushthread@@YAHPEAUlua_State@@@Z,@129")
#pragma comment(linker,"/export:?lua_pushvalue@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_pushvalue@@YAXPEAUlua_State@@H@Z,@130")
#pragma comment(linker,"/export:?lua_rawequal@@YAHPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?lua_rawequal@@YAHPEAUlua_State@@HH@Z,@131")
#pragma comment(linker,"/export:?lua_rawget@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_rawget@@YAXPEAUlua_State@@H@Z,@132")
#pragma comment(linker,"/export:?lua_rawgeti@@YAXPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?lua_rawgeti@@YAXPEAUlua_State@@HH@Z,@133")
#pragma comment(linker,"/export:?lua_rawset@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_rawset@@YAXPEAUlua_State@@H@Z,@134")
#pragma comment(linker,"/export:?lua_rawseti@@YAXPEAUlua_State@@HH@Z=GameCore_XP2_FinalRelease.?lua_rawseti@@YAXPEAUlua_State@@HH@Z,@135")
#pragma comment(linker,"/export:?lua_remove@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_remove@@YAXPEAUlua_State@@H@Z,@136")
#pragma comment(linker,"/export:?lua_replace@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_replace@@YAXPEAUlua_State@@H@Z,@137")
#pragma comment(linker,"/export:?lua_setfenv@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_setfenv@@YAHPEAUlua_State@@H@Z,@138")
#pragma comment(linker,"/export:?lua_setfield@@YAXPEAUlua_State@@HPEBD@Z=GameCore_XP2_FinalRelease.?lua_setfield@@YAXPEAUlua_State@@HPEBD@Z,@139")
#pragma comment(linker,"/export:?lua_setmetatable@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_setmetatable@@YAHPEAUlua_State@@H@Z,@140")
#pragma comment(linker,"/export:?lua_settop@@YAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_settop@@YAXPEAUlua_State@@H@Z,@141")
#pragma comment(linker,"/export:?lua_toboolean@@YA_NPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_toboolean@@YA_NPEAUlua_State@@H@Z,@142")
#pragma comment(linker,"/export:?lua_tocfunction@@YAP6AHPEAUlua_State@@@Z0H@Z=GameCore_XP2_FinalRelease.?lua_tocfunction@@YAP6AHPEAUlua_State@@@Z0H@Z,@143")
#pragma comment(linker,"/export:?lua_tointeger@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_tointeger@@YAHPEAUlua_State@@H@Z,@144")
#pragma comment(linker,"/export:?lua_tolstring@@YAPEBDPEAUlua_State@@HPEA_K@Z=GameCore_XP2_FinalRelease.?lua_tolstring@@YAPEBDPEAUlua_State@@HPEA_K@Z,@145")
#pragma comment(linker,"/export:?lua_tonumber@@YANPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_tonumber@@YANPEAUlua_State@@H@Z,@146")
#pragma comment(linker,"/export:?lua_topointer@@YAPEBXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_topointer@@YAPEBXPEAUlua_State@@H@Z,@147")
#pragma comment(linker,"/export:?lua_tothread@@YAPEAUlua_State@@PEAU1@H@Z=GameCore_XP2_FinalRelease.?lua_tothread@@YAPEAUlua_State@@PEAU1@H@Z,@148")
#pragma comment(linker,"/export:?lua_touserdata@@YAPEAXPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_touserdata@@YAPEAXPEAUlua_State@@H@Z,@149")
#pragma comment(linker,"/export:?lua_type@@YAHPEAUlua_State@@H@Z=GameCore_XP2_FinalRelease.?lua_type@@YAHPEAUlua_State@@H@Z,@150")
#pragma comment(linker,"/export:?setBytecodeSharingFormat@HksCompilerSettings@@QEAAXW4BytecodeSharingFormat@1@@Z=GameCore_XP2_FinalRelease.?setBytecodeSharingFormat@HksCompilerSettings@@QEAAXW4BytecodeSharingFormat@1@@Z,@151")
#pragma comment(linker,"/export:?setEmitStruct@HksCompilerSettings@@QEAAXH@Z=GameCore_XP2_FinalRelease.?setEmitStruct@HksCompilerSettings@@QEAAXH@Z,@152")
#pragma comment(linker,"/export:?setGlobalMemoization@HksCompilerSettings@@QEAAXH@Z=GameCore_XP2_FinalRelease.?setGlobalMemoization@HksCompilerSettings@@QEAAXH@Z,@153")
#pragma comment(linker,"/export:?setIntLiteralsEnabled@HksCompilerSettings@@QEAAXW4IntLiteralOptions@1@@Z=GameCore_XP2_FinalRelease.?setIntLiteralsEnabled@HksCompilerSettings@@QEAAXW4IntLiteralOptions@1@@Z,@154")
// #pragma comment(linker,"/export:DllCreateGameContext=GameCore_XP2_FinalRelease.DllCreateGameContext,@155")
// DllDestroyGameContext is a real function above (not a forwarder).
#pragma comment(linker,"/export:EXP_GetTelemetrySessionHash=GameCore_XP2_FinalRelease.EXP_GetTelemetrySessionHash,@157")
#pragma endregion
