-- ===========================================================================
--	Dev CE AutoTest, UI side. The gameplay runner (Scripts/DevCE_AutoTest.lua) cannot end turns or send city / unit operations,
--	and cannot read operation target lists; those are UI-only. It calls the functions below through ExposedMembers.DevCEAutoTestUI.
--	Only numbers and strings cross between the two Lua states: lists come back as "a,b,c" strings.
-- ===========================================================================

local LOG = "[AutoTest UI] ";

local function City(owner, cityID)
	local player = Players[owner];
	return player ~= nil and player:GetCities():FindID(cityID) or nil;
end

local function Unit(owner, unitID)
	local player = Players[owner];
	return player ~= nil and player:GetUnits():FindID(unitID) or nil;
end

local function Join(list)
	local out = {};
	for _, v in ipairs(list or {}) do out[#out + 1] = tostring(v); end
	return table.concat(out, ",");
end

local API = {};

-- End the local player's turn even when something blocks it (as SHIFT + ENTER does).
function API.EndTurn()
	print(LOG .. "end turn requested on turn " .. Game.GetCurrentGameTurn());
	UI.RequestAction(ActionTypes.ACTION_ENDTURN, { REASON = "UserForced" });
	return true;
end

-- Close every open diplomacy session of the local player (a leader screen, a first meeting, a proposal), as the diplomacy
-- view's goodbye does (DiplomacyManager.FindOpenSessionID / CloseSession). Returns how many were closed.
function API.CloseDiplomacy()
	local me, n = Game.GetLocalPlayer(), 0;
	for i = 0, 63 do
		local p = Players[i];
		if i ~= me and p ~= nil and p:IsAlive() then
			local id = DiplomacyManager.FindOpenSessionID(me, i);
			if id ~= nil and id >= 0 then DiplomacyManager.CloseSession(id); n = n + 1; end
		end
	end
	return tostring(n);
end

-- Exclusive popups that are showing ("A,B"). They hold the engine until closed from their own context (ESC).
local POPUPS = { "NaturalWonderPopup", "WonderBuiltPopup", "EraCompletePopup", "BoostUnlockedPopup", "TechCivicCompletedPopup",
	"InGamePopup", "HistoricMoments", "EventPopup", "NaturalDisasterPopup", "RockBandPopup", "WorldCongressPopup",
	"EraReviewPopup", "ProjectBuiltPopup", "GreatPeoplePopup", "DiplomacyActionView" };
function API.VisiblePopups()
	local open = {};
	for _, name in ipairs(POPUPS) do
		local c = ContextPtr:LookUpControl("/InGame/" .. name);
		if c ~= nil and not c:IsHidden() then open[#open + 1] = name; end
	end
	return table.concat(open, ",");
end

-- Replace the city's production with a unit / building / district (kind = "UNIT", "BUILDING", "DISTRICT", "PROJECT").
function API.Build(owner, cityID, kind, typeName)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = { [CityOperationTypes.PARAM_INSERT_MODE] = CityOperationTypes.VALUE_EXCLUSIVE };
	if kind == "UNIT" then params[CityOperationTypes.PARAM_UNIT_TYPE] = GameInfo.Units[typeName].Hash;
	elseif kind == "BUILDING" then params[CityOperationTypes.PARAM_BUILDING_TYPE] = GameInfo.Buildings[typeName].Hash;
	elseif kind == "DISTRICT" then params[CityOperationTypes.PARAM_DISTRICT_TYPE] = GameInfo.Districts[typeName].Hash;
	elseif kind == "PROJECT" then params[CityOperationTypes.PARAM_PROJECT_TYPE] = GameInfo.Projects[typeName].Hash;
	else return "unknown kind " .. tostring(kind); end
	local ok = CityManager.CanStartOperation(city, CityOperationTypes.BUILD, params, true);
	if not ok then return "refused"; end
	CityManager.RequestOperation(city, CityOperationTypes.BUILD, params);
	return "requested";
end

-- Can the city start production of this item? "true" / "false".
function API.CanBuild(owner, cityID, kind, typeName)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = {};
	if kind == "UNIT" then params[CityOperationTypes.PARAM_UNIT_TYPE] = GameInfo.Units[typeName].Hash;
	elseif kind == "BUILDING" then params[CityOperationTypes.PARAM_BUILDING_TYPE] = GameInfo.Buildings[typeName].Hash;
	elseif kind == "DISTRICT" then params[CityOperationTypes.PARAM_DISTRICT_TYPE] = GameInfo.Districts[typeName].Hash;
	elseif kind == "PROJECT" then params[CityOperationTypes.PARAM_PROJECT_TYPE] = GameInfo.Projects[typeName].Hash; end
	return tostring(CityManager.CanStartOperation(city, CityOperationTypes.BUILD, params, false) == true);
end

-- Plot indices the city could buy (CityCommandTypes.PURCHASE targets), as "i,j,k". Asked as the base UI asks (PlotInfo.lua):
-- without PARAM_PLOT_PURCHASE the results have no PLOTS list at all.
function API.PurchasablePlots(owner, cityID)
	local city = City(owner, cityID);
	if city == nil then return ""; end
	local params = { [CityCommandTypes.PARAM_PLOT_PURCHASE] = UI.GetInterfaceModeParameter(CityCommandTypes.PARAM_PLOT_PURCHASE) };
	local results = CityManager.GetCommandTargets(city, CityCommandTypes.PURCHASE, params);
	return Join(results ~= nil and results[CityCommandResults.PLOTS] or nil);
end

-- Can the player progress this civic? "true" / "false". (Culture:CanProgress exists only on the UI side.)
function API.CanProgressCivic(owner, civicIndex)
	local player = Players[owner];
	if player == nil then return "no player"; end
	return tostring(player:GetCulture():CanProgress(civicIndex) == true);
end

-- Found a city with the player's first settler on the map, where it stands.
function API.FoundCity(owner)
	local player = Players[owner];
	if player == nil then return "no player"; end
	for _, unit in player:GetUnits():Members() do
		local def = GameInfo.Units[unit:GetType()];
		if def ~= nil and def.FoundCity and unit:GetX() >= 0 then
			if not UnitManager.CanStartOperation(unit, UnitOperationTypes.FOUND_CITY, nil, nil) then return "refused"; end
			UnitManager.RequestOperation(unit, UnitOperationTypes.FOUND_CITY, {});
			return "requested";
		end
	end
	return "no settler";
end

-- Plot indices where the city could place a district, as "i,j,k".
function API.DistrictPlots(owner, cityID, districtType)
	local city = City(owner, cityID);
	if city == nil then return ""; end
	local params = { [CityOperationTypes.PARAM_DISTRICT_TYPE] = GameInfo.Districts[districtType].Hash };
	local results = CityManager.GetOperationTargets(city, CityOperationTypes.BUILD, params);
	return Join(results ~= nil and results[CityOperationResults.PLOTS] or nil);
end

-- Move a unit (MOVE_TO operation).
function API.MoveTo(owner, unitID, x, y)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	local params = { [UnitOperationTypes.PARAM_X] = x, [UnitOperationTypes.PARAM_Y] = y };
	if not UnitManager.CanStartOperation(unit, UnitOperationTypes.MOVE_TO, nil, params) then return "refused"; end
	UnitManager.RequestOperation(unit, UnitOperationTypes.MOVE_TO, params);
	return "requested";
end

-- ---- units ------------------------------------------------------------------------------------------------------------------
local function CommandHash(commandType)
	local row = GameInfo.UnitCommands[commandType];
	return row ~= nil and row.Hash or nil;
end

-- Can the unit start the unit command (UnitCommands type, e.g. UNITCOMMAND_DEVCE_TEST_CRASSUS)? "true" / "false" / "no command".
-- testOnly = true asks as the unit panel does for listing the button.
function API.CanCommand(owner, unitID, commandType, testOnly)
	local unit, hash = Unit(owner, unitID), CommandHash(commandType);
	if unit == nil then return "no unit"; end
	if hash == nil then return "no command"; end
	return tostring(UnitManager.CanStartCommand(unit, hash, testOnly == true) == true);
end

function API.DoCommand(owner, unitID, commandType)
	local unit, hash = Unit(owner, unitID), CommandHash(commandType);
	if unit == nil or hash == nil then return "no unit or command"; end
	if not UnitManager.CanStartCommand(unit, hash) then return "refused"; end
	UnitManager.RequestCommand(unit, hash);
	return "requested";
end

-- The UPGRADE command for the default upgrade (choice -1) or an alternative one (choice = unit index), as
-- "canStart|targetUnitType|goldCost|resourceCost". Uses UnitUpgradeRules.PARAM_CHOICE (Dev CE UI Lua) for alternatives.
local function UpgradeParams(choice)
	if choice == nil or choice < 0 then return nil; end
	if UnitUpgradeRules == nil or UnitUpgradeRules.PARAM_CHOICE == nil then return false; end
	return { [UnitUpgradeRules.PARAM_CHOICE] = choice + 1 };
end
function API.UpgradeInfo(owner, unitID, choice)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	local params = UpgradeParams(choice);
	if params == false then return "no UnitUpgradeRules.PARAM_CHOICE"; end
	local ok, results = UnitManager.CanStartCommand(unit, UnitCommandTypes.UPGRADE, params or false, true);
	local target = results ~= nil and results[UnitCommandResults.UNIT_TYPE] or nil;
	local targetType = target ~= nil and GameInfo.Units[target] ~= nil and GameInfo.Units[target].UnitType or "none";
	local cost = results ~= nil and UnitUpgradeRules ~= nil and results[UnitUpgradeRules.RESULT_COST] or "?";
	local resource = results ~= nil and UnitUpgradeRules ~= nil and results[UnitUpgradeRules.RESULT_RESOURCE_COST] or "?";
	return tostring(ok == true) .. "|" .. targetType .. "|" .. tostring(cost) .. "|" .. tostring(resource);
end
function API.Upgrade(owner, unitID, choice)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	local params = UpgradeParams(choice);
	if params == false then return "no UnitUpgradeRules.PARAM_CHOICE"; end
	if not UnitManager.CanStartCommand(unit, UnitCommandTypes.UPGRADE, params or false) then return "refused"; end
	if params ~= nil then UnitManager.RequestCommand(unit, UnitCommandTypes.UPGRADE, params);
	else UnitManager.RequestCommand(unit, UnitCommandTypes.UPGRADE); end
	return "requested";
end

-- Earn a promotion: the first one the unit may take now (as UnitPromotionPopup: PROMOTE with PARAM_PROMOTION_TYPE = its index).
function API.Promote(owner, unitID)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	local ok, results = UnitManager.CanStartCommand(unit, UnitCommandTypes.PROMOTE, true, true);
	local list = results ~= nil and results[UnitCommandResults.PROMOTIONS] or nil;
	if not ok or list == nil then return "no promotion available"; end
	for _, index in pairs(list) do
		UnitManager.RequestCommand(unit, UnitCommandTypes.PROMOTE, { [UnitCommandTypes.PARAM_PROMOTION_TYPE] = index });
		return "requested";
	end
	return "no promotion available";
end

-- Does the viewer see the unit? "true" / "false" (PlayersVisibility:IsUnitVisible, UI only).
function API.IsUnitVisible(viewer, owner, unitID)
	local unit, vis = Unit(owner, unitID), PlayersVisibility[viewer];
	if unit == nil or vis == nil then return "no unit"; end
	return tostring(vis:IsUnitVisible(unit) == true);
end

-- Players a melee attack by this unit on (x, y) would start a war with, as "a,b" ("" = no war needed).
function API.AttackStartsWar(owner, unitID, x, y)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	local results = CombatManager.IsAttackChangeWarState(unit:GetComponentID(), x, y);
	return Join(results);
end

-- What the map shows: the last Events.UnitVisibilityChanged state per unit (the event that drives the unit flags in
-- UnitFlagManager; RevealedState: 0 hidden, 1 revealed, 2 visible). PlayersVisibility:IsUnitVisible does not follow truly
-- stealthed units the way the map does, so the tests ask this. Units that never had the event count as hidden ("0").
local m_UnitVisibility = {};
local function OnUnitVisibilityChanged(playerID, unitID, eVisibility)
	m_UnitVisibility[playerID .. ":" .. unitID] = eVisibility;
end
function API.MapVisibility(owner, unitID)
	local v = m_UnitVisibility[owner .. ":" .. unitID];
	return tostring(v ~= nil and v or 0);
end

-- The same, passing the unit object instead of its component id.
function API.AttackStartsWarObject(owner, unitID, x, y)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	return Join(CombatManager.IsAttackChangeWarState(unit, x, y));
end

-- ---- cities -----------------------------------------------------------------------------------------------------------------
-- Citizens and maximum citizens on a plot of the city (citizen management targets), as "citizens|max" ("-|-" = not a target).
function API.CitizenSlots(owner, cityID, plotIndex)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = { [CityCommandTypes.PARAM_MANAGE_CITIZEN] = UI.GetInterfaceModeParameter(CityCommandTypes.PARAM_MANAGE_CITIZEN) };
	local results = CityManager.GetCommandTargets(city, CityCommandTypes.MANAGE, params);
	local plots = results ~= nil and results[CityCommandResults.PLOTS] or nil;
	if plots == nil then return "-|-"; end
	for i, id in pairs(plots) do
		if id == plotIndex then
			return tostring(results[CityCommandResults.CITIZENS][i]) .. "|" .. tostring(results[CityCommandResults.MAX_CITIZENS][i]);
		end
	end
	return "-|-";
end

-- Put a citizen on a plot (as clicking it in citizen management).
function API.AssignCitizen(owner, cityID, x, y)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = {
		[CityCommandTypes.PARAM_MANAGE_CITIZEN] = UI.GetInterfaceModeParameter(CityCommandTypes.PARAM_MANAGE_CITIZEN),
		[CityCommandTypes.PARAM_X] = x, [CityCommandTypes.PARAM_Y] = y };
	CityManager.RequestCommand(city, CityCommandTypes.MANAGE, params);
	return "requested";
end

-- Can the city buy this unit / building with the yield ("YIELD_GOLD" / "YIELD_FAITH")? "true" / "false".
function API.CanPurchase(owner, cityID, kind, typeName, yieldType)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = { [CityCommandTypes.PARAM_YIELD_TYPE] = GameInfo.Yields[yieldType].Index };
	if kind == "UNIT" then
		params[CityCommandTypes.PARAM_UNIT_TYPE] = GameInfo.Units[typeName].Hash;
		params[CityCommandTypes.PARAM_MILITARY_FORMATION_TYPE] = MilitaryFormationTypes.STANDARD_MILITARY_FORMATION;
	else params[CityCommandTypes.PARAM_BUILDING_TYPE] = GameInfo.Buildings[typeName].Hash; end
	return tostring(CityManager.CanStartCommand(city, CityCommandTypes.PURCHASE, params) == true);
end

-- Purchase parameters for a unit / building with a yield, as the city panel's purchase list builds them.
local function PurchaseParams(kind, typeName, yieldType)
	local params = { [CityCommandTypes.PARAM_YIELD_TYPE] = GameInfo.Yields[yieldType].Index };
	if kind == "UNIT" then
		params[CityCommandTypes.PARAM_UNIT_TYPE] = GameInfo.Units[typeName].Hash;
		params[CityCommandTypes.PARAM_MILITARY_FORMATION_TYPE] = MilitaryFormationTypes.STANDARD_MILITARY_FORMATION;
	else params[CityCommandTypes.PARAM_BUILDING_TYPE] = GameInfo.Buildings[typeName].Hash; end
	return params;
end

-- "canBuy|cost": can the city buy it now, and its price in that yield (CityGold:GetPurchaseCost, as the purchase list shows).
function API.PurchaseInfo(owner, cityID, kind, typeName, yieldType)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local can = CityManager.CanStartCommand(city, CityCommandTypes.PURCHASE, PurchaseParams(kind, typeName, yieldType)) == true;
	local yield = GameInfo.Yields[yieldType].Index;
	local cost;
	if kind == "UNIT" then cost = city:GetGold():GetPurchaseCost(yield, GameInfo.Units[typeName].Hash, MilitaryFormationTypes.STANDARD_MILITARY_FORMATION);
	else cost = city:GetGold():GetPurchaseCost(yield, GameInfo.Buildings[typeName].Hash); end
	return tostring(can) .. "|" .. tostring(cost);
end

-- Buy it (as clicking it in the purchase list).
function API.Purchase(owner, cityID, kind, typeName, yieldType)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = PurchaseParams(kind, typeName, yieldType);
	if not CityManager.CanStartCommand(city, CityCommandTypes.PURCHASE, params) then return "refused"; end
	CityManager.RequestCommand(city, CityCommandTypes.PURCHASE, params);
	return "requested";
end

-- Favour (on = 1) or stop favouring (on = 0) a yield in the city's citizen focus (CityPanel SetYieldFocus).
function API.SetFocus(owner, cityID, yieldType, on)
	local city = City(owner, cityID);
	if city == nil then return "no city"; end
	local params = {
		[CityCommandTypes.PARAM_FLAGS] = 0,
		[CityCommandTypes.PARAM_YIELD_TYPE] = GameInfo.Yields[yieldType].Index,
		[CityCommandTypes.PARAM_DATA0] = on };
	CityManager.RequestCommand(city, CityCommandTypes.SET_FOCUS, params);
	return "requested";
end

-- Send a trader on a trade route to the city at (x, y) (as the trade route chooser does).
function API.MakeTradeRoute(owner, unitID, x, y)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	local params = {
		[UnitOperationTypes.PARAM_X0] = x, [UnitOperationTypes.PARAM_Y0] = y,
		[UnitOperationTypes.PARAM_X1] = unit:GetX(), [UnitOperationTypes.PARAM_Y1] = unit:GetY() };
	if not UnitManager.CanStartOperation(unit, UnitOperationTypes.MAKE_TRADE_ROUTE, nil, params) then return "refused"; end
	UnitManager.RequestOperation(unit, UnitOperationTypes.MAKE_TRADE_ROUTE, params);
	return "requested";
end

-- Found a city with a given settler.
function API.FoundCityWith(owner, unitID)
	local unit = Unit(owner, unitID);
	if unit == nil then return "no unit"; end
	if not UnitManager.CanStartOperation(unit, UnitOperationTypes.FOUND_CITY, nil, nil) then return "refused"; end
	UnitManager.RequestOperation(unit, UnitOperationTypes.FOUND_CITY, {});
	return "requested";
end

if ExposedMembers.DevCEAutoTestUI_OnVis ~= nil then Events.UnitVisibilityChanged.Remove(ExposedMembers.DevCEAutoTestUI_OnVis); end
ExposedMembers.DevCEAutoTestUI_OnVis = OnUnitVisibilityChanged;
Events.UnitVisibilityChanged.Add(OnUnitVisibilityChanged);

ExposedMembers.DevCEAutoTestUI = API;

-- While the gameplay runner waits for a new turn (ExposedMembers.DevCEAutoTestWaitingForTurn, set by AT.EndTurns), close
-- diplomacy screens every 3 seconds. A diplomacy screen holds the engine, so game core events (the runner's own retry) stop;
-- a per-frame update keeps running, but only in a shown context (this one has no controls, so showing it changes nothing).
local m_Elapsed = 0;
local function OnUpdate(dt)
	if not ExposedMembers.DevCEAutoTestWaitingForTurn then m_Elapsed = 0; return; end
	m_Elapsed = m_Elapsed + dt;
	if m_Elapsed < 3 then return; end
	m_Elapsed = 0;
	local closed = API.CloseDiplomacy();
	if closed ~= "0" then print(LOG .. "closed " .. closed .. " diplomacy screen(s) while waiting for the turn"); end
end
ContextPtr:SetHide(false);
ContextPtr:SetUpdate(OnUpdate);
print(LOG .. "ready");
