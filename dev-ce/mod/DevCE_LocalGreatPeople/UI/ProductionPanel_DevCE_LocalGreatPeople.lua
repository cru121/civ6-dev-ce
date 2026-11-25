-- ===========================================================================
--	Production Panel: Dev CE purchase entries
--	Includes the base panel and only wraps GetData, adding to its purchase lists:
--	  * Gold Purchase Unlocks: build-only units and buildings a city property unlocks for gold (GoldPurchase.cpp)
--	  * Local great people: great person units for gold and faith (LocalGreatPeople.cpp)
--	The engine has the last word (CityManager.CanStartCommand) and sets the prices; items it refuses are not listed.
--	To combine with another ProductionPanel replacement (CQUI, BBG, ...), copy the two wrappers below into it.
--	The same script ships in DevCE_GoldPurchase and DevCE_LocalGreatPeople (identical copies: whichever of the two mods
--	replaces ProductionPanel, both sections are there). Keep the copies identical.
-- ===========================================================================
include("ProductionPanel");

-- ---- Gold Purchase Unlocks --------------------------------------------------------------------------------------
local GOLD_PREFIX :string = "DEVCE_GOLD_PURCHASE_";

local function HasGoldUnlock(pCity:table, sName)
	if sName == nil or sName == "" then return false; end
	local value = pCity:GetProperty(GOLD_PREFIX .. sName);
	return type(value) == "number" and value >= 1;
end

-- Same keys as the engine rule (GoldPurchase.cpp).
local function UnitUnlocked(pCity:table, row:table)
	return HasGoldUnlock(pCity, "ALL_UNITS") or HasGoldUnlock(pCity, row.UnitType) or HasGoldUnlock(pCity, row.PromotionClass);
end

local function BuildingUnlocked(pCity:table, row:table)
	return HasGoldUnlock(pCity, "ALL_BUILDINGS") or HasGoldUnlock(pCity, row.BuildingType) or HasGoldUnlock(pCity, row.PrereqDistrict);
end

local function AddGoldUnlocks(data:table, pCity:table, pPlayer:table)
	local pTreasury :table = pPlayer:GetTreasury();
	for row in GameInfo.Buildings() do
		if row.PurchaseYield == nil and not row.IsWonder and BuildingUnlocked(pCity, row) then
			local isAllowed, kBldg = ComposeBldgForPurchase( row, pCity, "YIELD_GOLD", pTreasury, "LOC_BUILDING_INSUFFICIENT_FUNDS" );
			if isAllowed then table.insert( data.BuildingPurchases, kBldg ); end
		end
	end
	for row in GameInfo.Units() do
		if row.PurchaseYield == nil and UnitUnlocked(pCity, row) then
			local isAllowed, kUnit = ComposeUnitForPurchase( row, pCity, "YIELD_GOLD", pTreasury, "LOC_BUILDING_INSUFFICIENT_FUNDS" );
			if isAllowed then table.insert( data.UnitPurchases, kUnit ); end
		end
	end
end

-- ---- Local great people -----------------------------------------------------------------------------------------
-- Every great person unit (and UNIT_DEVCE_GREAT_PERSON) is offered for gold and faith; the engine decides which can be
-- bought in this game and city.
local function IsGreatPersonUnit(row:table)
	if row.UnitType == "UNIT_DEVCE_GREAT_PERSON" then return true; end
	for gp in GameInfo.GreatPersonClasses() do
		if gp.UnitType == row.UnitType then return true; end
	end
	return false;
end

local function AddGreatPeople(data:table, pCity:table, pPlayer:table)
	local pTreasury :table = pPlayer:GetTreasury();
	local pReligion :table = pPlayer:GetReligion();
	for row in GameInfo.Units() do
		if row.PurchaseYield == nil and IsGreatPersonUnit(row) then
			local isAllowed, kUnit = ComposeUnitForPurchase( row, pCity, "YIELD_GOLD", pTreasury, "LOC_BUILDING_INSUFFICIENT_FUNDS" );
			if isAllowed then table.insert( data.UnitPurchases, kUnit ); end
			isAllowed, kUnit = ComposeUnitForPurchase( row, pCity, "YIELD_FAITH", pReligion, "LOC_BUILDING_INSUFFICIENT_FAITH" );
			if isAllowed then table.insert( data.UnitPurchases, kUnit ); end
		end
	end
end

-- ---- GetData ---------------------------------------------------------------------------------------------------------
local BASE_GetData = GetData;

function GetData()
	local data = BASE_GetData();
	if data == nil then return data; end
	local pCity :table = data.City or UI.GetHeadSelectedCity();
	local pPlayer :table = Players[Game.GetLocalPlayer()];
	if pCity == nil or pPlayer == nil then return data; end
	AddGoldUnlocks(data, pCity, pPlayer);
	AddGreatPeople(data, pCity, pPlayer);
	return data;
end
