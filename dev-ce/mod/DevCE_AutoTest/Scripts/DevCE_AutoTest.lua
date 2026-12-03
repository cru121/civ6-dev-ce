-- ===========================================================================
--	Dev CE AutoTest: scripted tests of the Dev CE features. THROWAWAY GAMES ONLY (the tests change the game).
--
--	From FireTuner, in the Lua state "DevCE_AutoTest":
--	  AT.List()                 test names
--	  AT.Run()                  every test, in order          AT.Run("FoodProduction", "CityRadius")   some tests
--	  AT.Status()               what is running / waiting     AT.Report()                               summary of the last run
--	  AT.Ok() / AT.Fail("why")  answer a check that needs your eyes (the test prints what to look at)
--	  AT.Continue()             resume a test stuck waiting for the game (it should not be needed)
--
--	Results print as "[AutoTest] PASS|FAIL|SKIP|INFO <test>: <check>" (Lua.log and the FireTuner console).
--
--	A test is a function run as a coroutine; it can wait:
--	  AT.Ticks(n)        until the game core has published n more event batches (UI requests applied, yields recomputed)
--	  AT.EndTurns(n)     ends the local player's turn n times (forced, as SHIFT + ENTER) and waits for each new turn
--	  AT.Ask(text)       until AT.Ok() / AT.Fail() from FireTuner
--	AT.Cleanup(fn) registers teardown that runs when the test ends, also after an error.
--	UI-only requests go to the UI script (UI/DevCE_AutoTest_UI.lua) through ExposedMembers.DevCEAutoTestUI.
-- ===========================================================================

AT = AT or {};
local LOG = "[AutoTest] ";

local TESTS = {};       -- name -> function
local ORDER = {};       -- names in registration order
local results = {};     -- { test, status, check, detail }
local queue = {};       -- names still to run
local current = nil;    -- { name, co, cleanups, wait }

local function Print(text) print(LOG .. text); end

local function Record(status, check, detail)
	local name = current ~= nil and current.name or "?";
	results[#results + 1] = { test = name, status = status, check = check, detail = detail };
	Print(string.format("%s %s: %s%s", status, name, check, detail ~= nil and ("  (" .. tostring(detail) .. ")") or ""));
end

-- ---- checks ---------------------------------------------------------------------------------------------------------------
function AT.Check(check, condition, detail) Record(condition and "PASS" or "FAIL", check, detail); return condition; end
function AT.Equal(check, got, want) return AT.Check(check, got == want, "got " .. tostring(got) .. ", want " .. tostring(want)); end
function AT.Near(check, got, want, eps)
	eps = eps or 0.01;
	local ok = type(got) == "number" and type(want) == "number" and math.abs(got - want) <= eps;
	return AT.Check(check, ok, "got " .. tostring(got) .. ", want " .. tostring(want));
end
function AT.Skip(check, why) Record("SKIP", check, why); end
function AT.Info(check, detail) Record("INFO", check, detail); end
function AT.Cleanup(fn) if current ~= nil then table.insert(current.cleanups, 1, fn); end end

-- ---- waiting ----------------------------------------------------------------------------------------------------------------
local function Wait(w)
	if current == nil or coroutine.running() ~= current.co then error("AT waits only work inside a running test"); end
	current.wait = w;
	return coroutine.yield();
end
function AT.Ticks(n) return Wait({ kind = "tick", left = n or 2 }); end
function AT.Ask(text)
	Print("CHECK BY EYE (" .. current.name .. "): " .. text .. "   ->  AT.Ok() or AT.Fail(\"why\")");
	local ok, why = Wait({ kind = "human" });
	Record(ok and "PASS" or "FAIL", "by eye: " .. text, why);
	return ok;
end
function AT.EndTurns(n)
	for _ = 1, (n or 1) do
		local target = Game.GetCurrentGameTurn() + 1;
		ExposedMembers.DevCEAutoTestWaitingForTurn = true;   -- the UI script closes diplomacy screens meanwhile
		AT.UI("EndTurn");
		Wait({ kind = "turn", turn = target });
		ExposedMembers.DevCEAutoTestWaitingForTurn = false;
	end
end

-- ---- helpers for tests --------------------------------------------------------------------------------------------------------
function AT.UI(fn, ...)
	local api = ExposedMembers.DevCEAutoTestUI;
	if api == nil or api[fn] == nil then error("UI helper " .. fn .. " not available (DevCE_AutoTest_UI not loaded?)"); end
	return api[fn](...);
end
-- A property's value, 0 when it is not set (GetProperty returns no value at all for a missing key).
function AT.Prop(object, key) local v = object:GetProperty(key); return v ~= nil and v or 0; end
function AT.Me() return Game.GetLocalPlayer(); end
function AT.Player() return Players[Game.GetLocalPlayer()]; end
function AT.Capital() return AT.Player():GetCities():GetCapitalCity(); end
function AT.Barbarian()
	for i = 0, 63 do
		local p = Players[i];
		if p ~= nil and p:IsBarbarian() then return i, p; end
	end
	return nil, nil;
end
function AT.Split(s)
	local out = {};
	for v in string.gmatch(s or "", "[^,]+") do out[#out + 1] = tonumber(v) or v; end
	return out;
end
-- Largest distance from (x, y) among plot indices.
function AT.MaxDistance(x, y, plotIndices)
	local best = -1;
	for _, i in ipairs(plotIndices) do
		local plot = Map.GetPlotByIndex(i);
		if plot ~= nil then
			local d = Map.GetPlotDistance(x, y, plot:GetX(), plot:GetY());
			if d > best then best = d; end
		end
	end
	return best;
end

-- ---- runner -----------------------------------------------------------------------------------------------------------------
local function Finish(err)
	local t = current;
	current = nil;
	if err ~= nil then
		results[#results + 1] = { test = t.name, status = "FAIL", check = "error", detail = err };
		Print("FAIL " .. t.name .. ": error  (" .. tostring(err) .. ")");
	end
	for _, fn in ipairs(t.cleanups) do
		local ok, e = pcall(fn);
		if not ok then Print("cleanup of " .. t.name .. " failed: " .. tostring(e)); end
	end
	Print("---- " .. t.name .. " done");
end

local StartNext;

local function Step(...)
	if current == nil then return; end
	local ok, err = coroutine.resume(current.co, ...);
	if not ok then
		Finish(tostring(err));
		StartNext();
	elseif coroutine.status(current.co) == "dead" then
		Finish(nil);
		StartNext();
	end
end

StartNext = function()
	if current ~= nil then return; end
	local name = table.remove(queue, 1);
	if name == nil then AT.Report(); return; end
	local fn = TESTS[name];
	Print("==== " .. name .. " (turn " .. Game.GetCurrentGameTurn() .. ")");
	current = { name = name, co = coroutine.create(fn), cleanups = {}, wait = nil };
	Step();
end

local function OnPublishComplete()
	local w = current ~= nil and current.wait or nil;
	if w ~= nil and w.kind == "tick" then
		w.left = w.left - 1;
		if w.left <= 0 then current.wait = nil; Step(); end
	elseif w ~= nil and w.kind == "turn" then
		-- an end turn can be swallowed (a popup or a diplomacy screen was open): ask again while the local turn is still active
		w.ticks = (w.ticks or 0) + 1;
		if w.ticks % 60 == 0 and Players[Game.GetLocalPlayer()]:IsTurnActive() then
			-- diplomacy screens are closed here; other popups hold the engine from their own Lua state (only ESC / their Close()
			-- releases it), so they are named for the human
			local closed = AT.UI("CloseDiplomacy");
			local popups = AT.UI("VisiblePopups");
			Print("end turn re-sent" .. (closed ~= "0" and (" (closed " .. closed .. " diplomacy screen(s))") or "")
				.. (popups ~= "" and (": press ESC on " .. popups .. " in the game") or ""));
			AT.UI("EndTurn");
		end
	end
end

local function OnTurnStarted(playerID)
	local w = current ~= nil and current.wait or nil;
	if w ~= nil and w.kind == "turn" and playerID == Game.GetLocalPlayer() and Game.GetCurrentGameTurn() >= w.turn then
		current.wait = nil;
		Step();
	end
end

function AT.Register(name, fn)
	if TESTS[name] == nil then ORDER[#ORDER + 1] = name; end
	TESTS[name] = fn;
end

function AT.List() return table.concat(ORDER, ", "); end

-- Set-up run before the tests when needed: a fresh game gets its capital from the first settler.
TESTS["Setup"] = function()
	if AT.Capital() ~= nil then return; end
	AT.Equal("found the capital with the settler", AT.UI("FoundCity", AT.Me()), "requested");
	AT.Ticks(3);
	AT.Check("the player has a capital", AT.Capital() ~= nil);
end

function AT.Run(...)
	if current ~= nil then return "a test is running: " .. current.name .. " (AT.Status())"; end
	local names = { ... };
	if #names == 0 then names = ORDER; end
	ExposedMembers.DevCEAutoTestWaitingForTurn = false;
	queue = {};
	results = {};
	if AT.Capital() == nil then queue[1] = "Setup"; end
	for _, n in ipairs(names) do
		if TESTS[n] == nil then return "unknown test " .. tostring(n) .. "; tests: " .. AT.List(); end
		queue[#queue + 1] = n;
	end
	StartNext();
	return current ~= nil and ("running " .. current.name .. "; " .. #queue .. " more queued") or "done";
end

function AT.Ok() if current ~= nil and current.wait ~= nil and current.wait.kind == "human" then current.wait = nil; Step(true); end return AT.Status(); end
function AT.Fail(why) if current ~= nil and current.wait ~= nil and current.wait.kind == "human" then current.wait = nil; Step(false, why or "failed by eye"); end return AT.Status(); end
function AT.Continue() if current ~= nil and current.wait ~= nil and current.wait.kind ~= "human" then current.wait = nil; Step(); end return AT.Status(); end

function AT.Status()
	if current == nil then return "idle; " .. #results .. " results (AT.Report())"; end
	local w = current.wait;
	local what = w == nil and "running" or (w.kind == "tick" and ("waiting for " .. w.left .. " event batches") or
		w.kind == "turn" and ("waiting for turn " .. w.turn) or "waiting for AT.Ok() / AT.Fail()");
	return current.name .. ": " .. what .. "; " .. #queue .. " more queued";
end

-- Every result of the last run, one per line (AT.Report() lists only failures and skips).
function AT.Results(testName)
	local lines = {};
	for _, r in ipairs(results) do
		if testName == nil or r.test == testName then
			lines[#lines + 1] = string.format("%s %s: %s%s", r.status, r.test, r.check, r.detail ~= nil and ("  (" .. tostring(r.detail) .. ")") or "");
		end
	end
	return table.concat(lines, "\n");
end

function AT.Report()
	local counts = { PASS = 0, FAIL = 0, SKIP = 0, INFO = 0 };
	local lines = {};
	for _, r in ipairs(results) do
		counts[r.status] = (counts[r.status] or 0) + 1;
		if r.status == "FAIL" or r.status == "SKIP" then
			lines[#lines + 1] = string.format("  %s %s: %s%s", r.status, r.test, r.check, r.detail ~= nil and ("  (" .. tostring(r.detail) .. ")") or "");
		end
	end
	local head = string.format("%d PASS, %d FAIL, %d SKIP, %d INFO", counts.PASS, counts.FAIL, counts.SKIP, counts.INFO);
	Print("==== summary: " .. head);
	for _, l in ipairs(lines) do Print(l); end
	return head .. (#lines > 0 and ("\n" .. table.concat(lines, "\n")) or "");
end

-- The script can be reloaded in a running game (FireTuner): handlers of the previous load are removed first.
if AT._onPublish ~= nil then Events.GameCoreEventPublishComplete.Remove(AT._onPublish); end
if AT._onTurn ~= nil then GameEvents.PlayerTurnStarted.Remove(AT._onTurn); end
AT._onPublish, AT._onTurn = OnPublishComplete, OnTurnStarted;
Events.GameCoreEventPublishComplete.Add(OnPublishComplete);
GameEvents.PlayerTurnStarted.Add(OnTurnStarted);

-- ===========================================================================
--	Tests
-- ===========================================================================

-- Anarchy: the Lua controls (Culture:SetInAnarchy / IsInAnarchy / GetAnarchyEndTurn) and the end of anarchy on its turn.
AT.Register("Anarchy", function()
	local culture = AT.Player():GetCulture();
	if culture.SetInAnarchy == nil then AT.Check("Culture:SetInAnarchy exists", false); return; end
	AT.Cleanup(function() culture:SetInAnarchy(0); end);
	local turn = Game.GetCurrentGameTurn();
	AT.Equal("not in anarchy at the start", culture:IsInAnarchy(), false);
	AT.Equal("SetInAnarchy(2) reports a change", culture:SetInAnarchy(2), true);
	AT.Equal("in anarchy", culture:IsInAnarchy(), true);
	AT.Equal("anarchy ends in 2 turns", culture:GetAnarchyEndTurn(), turn + 2);
	AT.Equal("SetInAnarchy(0) reports a change", culture:SetInAnarchy(0), true);
	AT.Equal("anarchy over", culture:IsInAnarchy(), false);
	AT.Equal("no end turn", culture:GetAnarchyEndTurn(), -1);
	-- one turn of anarchy ends by itself
	culture:SetInAnarchy(1);
	AT.EndTurns(2);
	AT.Equal("one turn of anarchy has ended after 2 turns", culture:IsInAnarchy(), false);
end);

-- Barbarian peace: the player property switches the war with the barbarians off and on again.
AT.Register("BarbarianPeace", function()
	local me, player = AT.Me(), AT.Player();
	local barb, barbPlayer = AT.Barbarian();
	if barb == nil then AT.Skip("barbarian player", "none in this game"); return; end
	AT.Cleanup(function() player:SetProperty("DEVCE_BARBARIAN_PEACE", 0); end);
	AT.Equal("at war with the barbarians at the start", player:GetDiplomacy():IsAtWarWith(barb), true);
	player:SetProperty("DEVCE_BARBARIAN_PEACE", 1);
	AT.Equal("DEVCE_BARBARIAN_PEACE = 1: not at war (player side)", player:GetDiplomacy():IsAtWarWith(barb), false);
	AT.Equal("DEVCE_BARBARIAN_PEACE = 1: not at war (barbarian side)", barbPlayer:GetDiplomacy():IsAtWarWith(me), false);
	player:SetProperty("DEVCE_BARBARIAN_PEACE", 0);
	AT.Equal("DEVCE_BARBARIAN_PEACE = 0: at war again", player:GetDiplomacy():IsAtWarWith(barb), true);
end);

-- Building gates: the Monument needs the city property DEVCE_AT_BUILDING_GATE (Sql/DevCE_AutoTest.sql). Other mods may gate it
-- too (every gate must be open), so their gate properties are opened for the test and put back afterwards.
AT.Register("BuildingGates", function()
	local city = AT.Capital();
	local me, id = AT.Me(), city:GetID();
	for row in GameInfo.DevCE_BuildingGates() do
		if row.BuildingType == "BUILDING_MONUMENT" and row.Property ~= "DEVCE_AT_BUILDING_GATE" then
			local key, old = row.Property, AT.Prop(city, row.Property);
			city:SetProperty(key, 1);
			AT.Cleanup(function() city:SetProperty(key, old); end);
			AT.Info("other gate opened for the test", key);
		end
	end
	AT.Cleanup(function() city:SetProperty("DEVCE_AT_BUILDING_GATE", 0); end);
	local function can() return AT.UI("CanBuild", me, id, "BUILDING", "BUILDING_MONUMENT"); end
	city:SetProperty("DEVCE_AT_BUILDING_GATE", 0);
	AT.Equal("gate shut: Monument cannot be built", can(), "false");
	city:SetProperty("DEVCE_AT_BUILDING_GATE", 1);
	AT.Equal("gate open: Monument can be built", can(), "true");
	city:SetProperty("DEVCE_AT_BUILDING_GATE", 0);
	AT.Equal("gate shut again: Monument cannot be built", can(), "false");
end);

-- Tech / civic gates: Pottery needs DEVCE_AT_TECH_GATE, Craftsmanship needs DEVCE_AT_CIVIC_GATE (player properties).
AT.Register("TechGates", function()
	local player = AT.Player();
	local techs, culture = player:GetTechs(), player:GetCulture();
	local pottery = GameInfo.Technologies.TECH_POTTERY.Index;
	AT.Cleanup(function() player:SetProperty("DEVCE_AT_TECH_GATE", 0); player:SetProperty("DEVCE_AT_CIVIC_GATE", 0); end);
	if techs:HasTech(pottery) then AT.Skip("Pottery gate", "Pottery is already researched");
	else
		player:SetProperty("DEVCE_AT_TECH_GATE", 0);
		AT.Equal("gate shut: Pottery cannot be researched", techs:CanResearch(pottery), false);
		player:SetProperty("DEVCE_AT_TECH_GATE", 1);
		AT.Equal("gate open: Pottery can be researched", techs:CanResearch(pottery), true);
		player:SetProperty("DEVCE_AT_TECH_GATE", 0);
		AT.Equal("gate shut again", techs:CanResearch(pottery), false);
	end
	-- Craftsmanship needs Code of Laws; Culture:CanProgress exists only on the UI side
	local craft = GameInfo.Civics.CIVIC_CRAFTSMANSHIP.Index;
	culture:SetCivic(GameInfo.Civics.CIVIC_CODE_OF_LAWS.Index, true);
	local function canProgress() AT.Ticks(1); return AT.UI("CanProgressCivic", AT.Me(), craft); end
	player:SetProperty("DEVCE_AT_CIVIC_GATE", 0);
	AT.Equal("civic gate shut: Craftsmanship cannot be progressed", canProgress(), "false");
	player:SetProperty("DEVCE_AT_CIVIC_GATE", 1);
	AT.Equal("civic gate open: Craftsmanship can be progressed", canProgress(), "true");
	player:SetProperty("DEVCE_AT_CIVIC_GATE", 0);
	AT.Equal("civic gate shut again", canProgress(), "false");
end);

-- Food to production: while a unit is built, the excess food goes into production; off again when the property drops.
AT.Register("FoodProduction", function()
	local city = AT.Capital();
	local me, id = AT.Me(), city:GetID();
	AT.Cleanup(function() city:SetProperty("DEVCE_FOOD_TO_PRODUCTION", 0); end);
	city:SetProperty("DEVCE_FOOD_TO_PRODUCTION", 0);
	AT.Equal("Warrior production requested", AT.UI("Build", me, id, "UNIT", "UNIT_WARRIOR"), "requested");
	AT.Ticks(3);
	AT.Equal("the city builds a Warrior", city:GetBuildQueue():CurrentlyBuilding(), "UNIT_WARRIOR");
	local food0, prod0, surplus0 = city:GetYield(YieldTypes.FOOD), city:GetYield(YieldTypes.PRODUCTION), city:GetGrowth():GetFoodSurplus();
	AT.Info("property 0", string.format("food %.2f, production %.2f, surplus %.2f", food0, prod0, surplus0));
	if surplus0 <= 0 then AT.Skip("conversion", "the city has no excess food"); return; end
	city:SetProperty("DEVCE_FOOD_TO_PRODUCTION", 1);
	AT.Ticks(2);
	local food1, prod1, surplus1 = city:GetYield(YieldTypes.FOOD), city:GetYield(YieldTypes.PRODUCTION), city:GetGrowth():GetFoodSurplus();
	AT.Info("property 1", string.format("food %.2f, production %.2f, surplus %.2f", food1, prod1, surplus1));
	AT.Near("property 1: no food surplus left", surplus1, 0);
	AT.Check("property 1: production up by at least the surplus", prod1 >= prod0 + surplus0 - 0.01,
		string.format("%.2f -> %.2f, surplus was %.2f", prod0, prod1, surplus0));
	city:SetProperty("DEVCE_FOOD_TO_PRODUCTION", 0);
	AT.Ticks(2);
	AT.Near("property 0 again: food surplus back", city:GetGrowth():GetFoodSurplus(), surplus0);
	AT.Near("property 0 again: production back", city:GetYield(YieldTypes.PRODUCTION), prod0);
end);

-- Free plots up to `range` from (x, y) become the city's (WorldBuilder.CityManager():SetPlotOwner(plot, city)). Returns how many.
function AT.ClaimPlots(city, range)
	local x, y, n = city:GetX(), city:GetY(), 0;
	for i = 0, Map.GetPlotCount() - 1 do
		local plot = Map.GetPlotByIndex(i);
		if plot ~= nil and plot:GetOwner() == -1 and Map.GetPlotDistance(x, y, plot:GetX(), plot:GetY()) <= range then
			WorldBuilder.CityManager():SetPlotOwner(plot, city);
			n = n + 1;
		end
	end
	return n;
end

-- City radius: DEVCE_CITY_EXTRA_RINGS = 1 lets the city buy tiles in ring 4 and place districts on its ring 4 tiles.
-- A tile can only be bought next to the city's territory, so the city first gets every free tile up to ring 3.
AT.Register("CityRadius", function()
	local player, city = AT.Player(), AT.Capital();
	local me, id, x, y = AT.Me(), city:GetID(), city:GetX(), city:GetY();
	AT.Cleanup(function() city:SetProperty("DEVCE_CITY_EXTRA_RINGS", 0); end);
	-- a district with few placement rules (Astrology)
	player:GetTechs():SetTech(GameInfo.Technologies.TECH_ASTROLOGY.Index, true);
	local function buyRange() AT.Ticks(2); return AT.MaxDistance(x, y, AT.Split(AT.UI("PurchasablePlots", me, id))); end
	local function districtRange() AT.Ticks(2); return AT.MaxDistance(x, y, AT.Split(AT.UI("DistrictPlots", me, id, "DISTRICT_HOLY_SITE"))); end
	city:SetProperty("DEVCE_CITY_EXTRA_RINGS", 0);
	AT.Info("tiles up to ring 3 given to the city", AT.ClaimPlots(city, 3));
	local buy0, district0 = buyRange(), districtRange();
	AT.Check("radius 3: no purchase beyond ring 3", buy0 <= 3, "furthest purchasable tile " .. buy0);
	AT.Check("radius 3: no district beyond ring 3", district0 <= 3, "furthest Holy Site tile " .. district0);
	city:SetProperty("DEVCE_CITY_EXTRA_RINGS", 1);
	local freeRing4 = 0;
	for i = 0, Map.GetPlotCount() - 1 do
		local plot = Map.GetPlotByIndex(i);
		if plot:GetOwner() == -1 and Map.GetPlotDistance(x, y, plot:GetX(), plot:GetY()) == 4 then freeRing4 = freeRing4 + 1; end
	end
	if freeRing4 == 0 then AT.Skip("radius 4: tiles in ring 4 can be bought", "no free tile left in ring 4 (run in a fresh game)");
	else AT.Equal("radius 4: tiles in ring 4 can be bought", buyRange(), 4); end
	AT.Info("ring 4 tiles given to the city", AT.ClaimPlots(city, 4));
	AT.Equal("radius 4: a district can be placed on a ring 4 tile", districtRange(), 4);
	city:SetProperty("DEVCE_CITY_EXTRA_RINGS", 0);
	AT.Check("radius 3 again: no district beyond ring 3", districtRange() <= 3);
end);

-- ===========================================================================
--	Set-up helpers for the unit, trade and city tests
-- ===========================================================================

AT.ByEye = AT.ByEye or false;   -- AT.ByEye = true before AT.Run() adds the checks that need your eyes

function AT.Neighbours(plot)
	local out = {};
	for dir = 0, 5 do
		local p = Map.GetAdjacentPlot(plot:GetX(), plot:GetY(), dir);
		if p ~= nil then out[#out + 1] = p; end
	end
	return out;
end

-- Land a unit can stand on: no water / mountain / impassable / city / district / natural wonder, no units.
function AT.IsFreeLand(plot)
	return plot ~= nil and not plot:IsWater() and not plot:IsMountain() and not plot:IsImpassable() and not plot:IsCity()
		and plot:GetDistrictType() == -1 and not plot:IsNaturalWonder() and plot:GetUnitCount() == 0;
end

-- The nearest plot to (x, y) within [minD, maxD] for which test(plot) is true.
function AT.FindPlot(x, y, minD, maxD, test)
	local best, bestD = nil, 9999;
	for i = 0, Map.GetPlotCount() - 1 do
		local plot = Map.GetPlotByIndex(i);
		local d = Map.GetPlotDistance(x, y, plot:GetX(), plot:GetY());
		if d >= minD and d <= maxD and d < bestD and test(plot) then best, bestD = plot, d; end
	end
	return best;
end

-- A unit placed on a plot; killed again when the test ends (if it still exists).
function AT.Spawn(owner, unitType, plot)
	local unit = UnitManager.InitUnit(owner, unitType, plot:GetX(), plot:GetY());
	if unit == nil then error("InitUnit " .. unitType .. " at " .. plot:GetX() .. "," .. plot:GetY() .. " failed"); end
	local id = unit:GetID();
	AT.Cleanup(function() local u = Players[owner]:GetUnits():FindID(id); if u ~= nil then UnitManager.Kill(u); end end);
	AT.Ticks(2);   -- the UI side sees a new unit only after the game has published its events
	return Players[owner]:GetUnits():FindID(id) or unit;
end

function AT.UnitByID(owner, id) return Players[owner]:GetUnits():FindID(id); end

-- The first unit of the type standing on the plot, or nil.
function AT.UnitAt(owner, unitType, plot)
	for _, u in Players[owner]:GetUnits():Members() do
		if u:GetX() == plot:GetX() and u:GetY() == plot:GetY() and GameInfo.Units[u:GetType()].UnitType == unitType then return u; end
	end
	return nil;
end

function AT.Iron() return GameInfo.Resources.RESOURCE_IRON.Index; end
function AT.SetResource(resourceIndex, amount)
	local res = AT.Player():GetResources();
	res:ChangeResourceAmount(resourceIndex, amount - res:GetResourceAmount(resourceIndex));
end
function AT.Tech(name) AT.Player():GetTechs():SetTech(GameInfo.Technologies[name].Index, true); end
function AT.Civic(name) AT.Player():GetCulture():SetCivic(GameInfo.Civics[name].Index, true); end

-- Another living major civilization, or nil.
function AT.OtherMajor()
	for i = 0, 63 do
		local p = Players[i];
		if i ~= AT.Me() and p ~= nil and p:IsMajor() and p:IsAlive() and p:GetCities():GetCapitalCity() ~= nil then return i, p; end
	end
	return nil, nil;
end
-- The last other major civilization (EnemyRoads uses it: its peace afterwards blocks war with that civilization for
-- DIPLOMACY_PEACE_MIN_TURNS turns, so tests that need a possible war use AT.OtherMajor()).
function AT.LastOtherMajor()
	for i = 63, 0, -1 do
		local p = Players[i];
		if i ~= AT.Me() and p ~= nil and p:IsMajor() and p:IsAlive() and p:GetCities():GetCapitalCity() ~= nil then return i, p; end
	end
	return nil, nil;
end
-- Meet another player if not met yet, then close the first-meeting diplomacy screen it opens (war questions and
-- declarations do nothing while that session is open). Only inside a test.
function AT.Meet(other)
	local dip = AT.Player():GetDiplomacy();
	if not dip:HasMet(other) then dip:SetHasMet(other); AT.Ticks(4); end
	AT.UI("CloseDiplomacy");
	AT.Ticks(2);
	return dip:HasMet(other);
end

-- Plots of the local player's territory (indices), for "next to the territory" searches.
function AT.OwnedPlots()
	local out = {};
	for i = 0, Map.GetPlotCount() - 1 do if Map.GetPlotByIndex(i):GetOwner() == AT.Me() then out[i] = true; end end
	return out;
end
function AT.NextToTerritory(plot, owned)
	for _, n in ipairs(AT.Neighbours(plot)) do if owned[n:GetIndex()] then return true; end end
	return false;
end

-- ===========================================================================
--	Unit tests
-- ===========================================================================

-- REQUIREMENT_UNIT_PROPERTY_MATCHES (DevCE_UnitPropertyRequirements): melee units (ABILITY_ANTI_SPEAR) with slthtest >= 3 get
-- +1 movement. Modifier requirements are checked at the start of a turn.
AT.Register("UnitPropertyRequirement", function()
	local me, capital = AT.Me(), AT.Capital();
	local plot = AT.FindPlot(capital:GetX(), capital:GetY(), 1, 3, function(p) return AT.IsFreeLand(p) and p:GetOwner() == me; end);
	if plot == nil then AT.Skip("set-up", "no free tile in the territory"); return; end
	local id = AT.Spawn(me, "UNIT_WARRIOR", plot):GetID();
	local function maxMoves() local u = AT.UnitByID(me, id); return u ~= nil and u:GetMaxMoves() or nil; end
	local m0 = maxMoves();
	AT.UnitByID(me, id):SetProperty("slthtest", 3);
	AT.EndTurns(1);
	local m1 = maxMoves();
	if m1 == nil then AT.Skip("checks", "the warrior did not survive the turn"); return; end
	AT.Check("slthtest = 3: one more movement", m1 > m0, m0 .. " -> " .. m1);
	AT.UnitByID(me, id):SetProperty("slthtest", 4);
	AT.EndTurns(1);
	AT.Equal("slthtest = 4: still the bonus", maxMoves(), m1);
	AT.UnitByID(me, id):SetProperty("slthtest", 2);
	AT.EndTurns(1);
	AT.Equal("slthtest = 2: bonus gone", maxMoves(), m0);
end);

-- UnitGreatPerson:SetGreatPersonType(individualIndex) (GreatPersonAssign).
AT.Register("GreatPersonAssign", function()
	local me, capital = AT.Me(), AT.Capital();
	local plot = AT.FindPlot(capital:GetX(), capital:GetY(), 1, 3, function(p) return AT.IsFreeLand(p) and p:GetOwner() == me; end);
	if plot == nil then AT.Skip("set-up", "no free tile in the territory"); return; end
	local unit = AT.Spawn(me, "UNIT_GREAT_GENERAL", plot);
	local gp = unit:GetGreatPerson();
	if gp.SetGreatPersonType == nil then AT.Check("UnitGreatPerson:SetGreatPersonType exists", false); return; end
	local class = GameInfo.GreatPersonClasses.GREAT_PERSON_CLASS_GENERAL;
	local individual;
	for row in GameInfo.GreatPersonIndividuals() do
		if row.GreatPersonClassType == class.GreatPersonClassType then individual = row; break; end
	end
	AT.Info("before", "individual " .. tostring(gp:GetIndividual()));
	gp:SetGreatPersonType(individual.Index);
	AT.Equal("the unit is now " .. individual.GreatPersonIndividualType, gp:GetIndividual(), individual.Index);
	AT.Equal("its class is the Great General", gp:GetClass(), class.Index);
end);

-- Unit command actions: Warriors have the Crassus command (+60 gold, claims the unowned tile next to the territory);
-- Battlecry gives the Colaeus command (+100 faith); ABILITY_SLTH_TEST_CAST gives the Boudica command (test mods).
AT.Register("UnitCommandActions", function()
	local me, capital = AT.Me(), AT.Capital();
	local owned = AT.OwnedPlots();
	local plot = AT.FindPlot(capital:GetX(), capital:GetY(), 1, 12, function(p) return AT.IsFreeLand(p) and p:GetOwner() == -1 and AT.NextToTerritory(p, owned); end);
	if plot == nil then AT.Skip("set-up", "no free unowned tile next to the territory"); return; end
	local warrior = AT.Spawn(me, "UNIT_WARRIOR", plot);
	local wid = warrior:GetID();
	AT.Equal("a Warrior can use Crassus", AT.UI("CanCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_CRASSUS"), "true");
	local treasury = AT.Player():GetTreasury();
	local gold0 = treasury:GetGoldBalance();
	AT.Equal("Crassus requested", AT.UI("DoCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_CRASSUS"), "requested");
	AT.Ticks(4);
	AT.Check("Crassus: at least +60 gold", treasury:GetGoldBalance() - gold0 >= 60, "+" .. (treasury:GetGoldBalance() - gold0));
	AT.Equal("Crassus: the tile is claimed", plot:GetOwner(), me);
	-- a Scout does not have the command
	local scoutPlot = AT.FindPlot(capital:GetX(), capital:GetY(), 1, 3, function(p) return AT.IsFreeLand(p) and p:GetOwner() == me; end);
	if scoutPlot ~= nil then
		local scout = AT.Spawn(me, "UNIT_SCOUT", scoutPlot);
		AT.Equal("a Scout cannot use Crassus", AT.UI("CanCommand", me, scout:GetID(), "UNITCOMMAND_DEVCE_TEST_CRASSUS", true), "false");
	end
	-- Battlecry -> Colaeus
	AT.Equal("before Battlecry: no Colaeus", AT.UI("CanCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_COLAEUS", true), "false");
	AT.UnitByID(me, wid):GetExperience():SetPromotion(GameInfo.UnitPromotions.PROMOTION_BATTLECRY.Index);
	AT.Ticks(2);
	AT.Equal("with Battlecry: Colaeus is listed", AT.UI("CanCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_COLAEUS", true), "true");
	if AT.UI("CanCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_COLAEUS") == "true" then
		local religion = AT.Player():GetReligion();
		local faith0 = religion:GetFaithBalance();
		AT.UI("DoCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_COLAEUS");
		AT.Ticks(4);
		AT.Near("Colaeus: +100 faith", religion:GetFaithBalance() - faith0, 100);
	else
		AT.Info("Colaeus not usable here", "(it needs a resource under the unit)");
	end
	-- ability -> Boudica
	AT.Equal("before the ability: no Boudica", AT.UI("CanCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_BOUDICA", true), "false");
	AT.UnitByID(me, wid):GetAbility():ChangeAbilityCount("ABILITY_SLTH_TEST_CAST", 1);
	AT.Ticks(2);
	AT.Equal("with ABILITY_SLTH_TEST_CAST: Boudica is listed", AT.UI("CanCommand", me, wid, "UNITCOMMAND_DEVCE_TEST_BOUDICA", true), "true");
end);

-- Upgrade fallback: with Iron Working but no Iron the city cannot train Swordsmen, so Warriors stay buildable.
AT.Register("UpgradeFallback", function()
	local me, capital = AT.Me(), AT.Capital();
	local old = AT.Player():GetResources():GetResourceAmount(AT.Iron());
	AT.Cleanup(function() AT.SetResource(AT.Iron(), old); end);
	AT.Tech("TECH_BRONZE_WORKING"); AT.Tech("TECH_IRON_WORKING");
	AT.SetResource(AT.Iron(), 0);
	AT.Ticks(2);
	AT.Equal("no Iron: Swordsman cannot be trained", AT.UI("CanBuild", me, capital:GetID(), "UNIT", "UNIT_SWORDSMAN"), "false");
	AT.Equal("no Iron: Warrior can still be trained", AT.UI("CanBuild", me, capital:GetID(), "UNIT", "UNIT_WARRIOR"), "true");
end);

-- Upgrade rules: the alternative upgrade Warrior -> Archer (DevCE_UnitAltUpgrades), and upgrades outside the territory
-- (EFFECT_DEVCE_UNIT_UPGRADE_OUTSIDE_TERRITORY), which should cost the strategic resource as inside.
AT.Register("UnitUpgrades", function()
	local me, capital = AT.Me(), AT.Capital();
	local old = AT.Player():GetResources():GetResourceAmount(AT.Iron());
	AT.Cleanup(function() AT.SetResource(AT.Iron(), old); end);
	AT.Tech("TECH_ARCHERY"); AT.Tech("TECH_BRONZE_WORKING"); AT.Tech("TECH_IRON_WORKING");
	AT.SetResource(AT.Iron(), 100);
	local function inside() return AT.FindPlot(capital:GetX(), capital:GetY(), 1, 3, function(p) return AT.IsFreeLand(p) and p:GetOwner() == me; end); end
	local archerIndex = GameInfo.Units.UNIT_ARCHER.Index;
	-- alternative upgrade
	local plotA = inside();
	if plotA == nil then AT.Skip("set-up", "no free tile in the territory"); return; end
	local a = AT.Spawn(me, "UNIT_WARRIOR", plotA);
	AT.Ticks(1);
	local info = AT.UI("UpgradeInfo", me, a:GetID(), archerIndex);
	AT.Info("alternative upgrade (canStart|target|gold|resource)", info);
	AT.Check("Warrior: the Archer upgrade is offered", string.find(info, "^true|UNIT_ARCHER") ~= nil, info);
	AT.Equal("Archer upgrade requested", AT.UI("Upgrade", me, a:GetID(), archerIndex), "requested");
	AT.Ticks(4);
	local archer = AT.UnitAt(me, "UNIT_ARCHER", plotA);
	AT.Check("the Warrior became an Archer", archer ~= nil);
	if archer ~= nil then local aid = archer:GetID(); AT.Cleanup(function() local u = AT.UnitByID(me, aid); if u then UnitManager.Kill(u); end end); end
	-- the normal upgrade inside the territory takes the Iron
	local function upgradeTakesIron(plot, where)
		local w = AT.Spawn(me, "UNIT_WARRIOR", plot);
		AT.Ticks(1);
		local i = AT.UI("UpgradeInfo", me, w:GetID(), -1);
		AT.Info(where .. ": Swordsman upgrade (canStart|target|gold|resource)", i);
		local cost = tonumber(string.match(i, "|(%-?%d+)$"));
		if string.find(i, "^true|UNIT_SWORDSMAN") == nil then AT.Check(where .. ": the Swordsman upgrade is possible", false, i); return; end
		local res = AT.Player():GetResources();
		local before = res:GetResourceAmount(AT.Iron());
		AT.UI("Upgrade", me, w:GetID(), -1);
		AT.Ticks(4);
		local sword = AT.UnitAt(me, "UNIT_SWORDSMAN", plot);
		AT.Check(where .. ": the Warrior became a Swordsman", sword ~= nil);
		if sword ~= nil then local sid = sword:GetID(); AT.Cleanup(function() local u = AT.UnitByID(me, sid); if u then UnitManager.Kill(u); end end); end
		local spent = before - res:GetResourceAmount(AT.Iron());
		AT.Check(where .. ": the upgrade cost Iron", spent > 0 and (cost == nil or spent == cost), "spent " .. spent .. ", upgrade cost " .. tostring(cost));
	end
	local plotIn = inside();
	if plotIn ~= nil then upgradeTakesIron(plotIn, "inside the territory"); end
	local plotOut = AT.FindPlot(capital:GetX(), capital:GetY(), 2, 15, function(p) return AT.IsFreeLand(p) and p:GetOwner() == -1; end);
	if plotOut == nil then AT.Skip("outside the territory", "no free unowned tile"); else upgradeTakesIron(plotOut, "outside the territory"); end
end);

-- Upgrade rules (CAPABILITY_DEVCE_UPGRADE_RULES): a minimum experience level per step, a building prerequisite of the
-- upgrade unit, and no upgrade into a unit the player has build-disabled. Data: Sql/DevCE_AutoTest.sql.
AT.Register("UpgradeRules", function()
	local me, capital, player = AT.Me(), AT.Capital(), AT.Player();
	if UnitUpgradeRules == nil or UnitUpgradeRules.SetMinLevel == nil then AT.Check("UnitUpgradeRules exists", false); return; end
	local oldIron = player:GetResources():GetResourceAmount(AT.Iron());
	AT.Cleanup(function() AT.SetResource(AT.Iron(), oldIron); end);
	AT.SetResource(AT.Iron(), 100);
	player:GetTreasury():ChangeGoldBalance(3000);
	-- (Pottery for the Granary: TechGates skips its Pottery check once the player knows it)
	for _, t in ipairs({ "TECH_POTTERY", "TECH_ARCHERY", "TECH_BRONZE_WORKING", "TECH_MACHINERY", "TECH_HORSEBACK_RIDING", "TECH_THE_WHEEL", "TECH_STIRRUPS" }) do AT.Tech(t); end
	-- a free tile next to the capital (its borders, so the capital's buildings count)
	local function nextToCapital()
		return AT.FindPlot(capital:GetX(), capital:GetY(), 1, 1, function(p) return AT.IsFreeLand(p) and p:GetOwner() == me; end);
	end
	local function info(unit) return AT.UI("UpgradeInfo", me, unit:GetID(), -1); end
	local function killLater(unit) local id = unit:GetID(); AT.Cleanup(function() local u = AT.UnitByID(me, id); if u then UnitManager.Kill(u); end end); end

	-- 1. minimum level: Slinger -> Archer needs level 2 (one promotion earned with experience)
	local slinger, archer = GameInfo.Units.UNIT_SLINGER.Index, GameInfo.Units.UNIT_ARCHER.Index;
	UnitUpgradeRules.SetMinLevel(slinger, archer, 2);
	AT.Cleanup(function() UnitUpgradeRules.SetMinLevel(slinger, archer, 1); end);
	local plot = nextToCapital();
	if plot == nil then AT.Skip("set-up", "no free tile next to the capital"); return; end
	local s = AT.Spawn(me, "UNIT_SLINGER", plot);
	local i1 = info(s);
	AT.Check("minimum level 2: a new Slinger cannot upgrade", string.find(i1, "^false") ~= nil, i1);
	s:GetExperience():ChangeExperience(s:GetExperience():GetExperienceForNextLevel());
	AT.Ticks(2);
	AT.Equal("the Slinger earns a promotion", AT.UI("Promote", me, s:GetID()), "requested");
	AT.Ticks(4);
	s = AT.UnitByID(me, s:GetID());
	if s ~= nil then UnitManager.RestoreMovement(s); AT.Ticks(2); end   -- a promotion uses up the unit's turn
	local i2 = s ~= nil and info(s) or "unit gone";
	-- (the target walks on along the chain while the next step is unlocked: with Machinery known it is the Crossbowman)
	AT.Check("promoted (level 2): the Slinger can upgrade (Archer or further along the chain)", string.find(i2, "^true|UNIT_") ~= nil, i2);
	if s ~= nil then UnitManager.Kill(s); AT.Ticks(1); end

	-- 2. building prerequisite: the Skirmisher needs a Granary in the city whose borders the Scout stands in
	local granary = GameInfo.Buildings.BUILDING_GRANARY.Index;
	local hadGranary = capital:GetBuildings():HasBuilding(granary);
	if hadGranary then AT.Skip("building prerequisite", "the capital already has a Granary");
	else
		plot = nextToCapital();
		local sc = AT.Spawn(me, "UNIT_SCOUT", plot);
		local j1 = info(sc);
		AT.Info("Scout upgrade without a Granary", j1);
		AT.Check("no Granary in the capital: the Scout cannot upgrade to the Skirmisher", string.find(j1, "^false") ~= nil, j1);
		WorldBuilder.CityManager():CreateBuilding(capital, "BUILDING_GRANARY", 100);
		AT.Ticks(2);
		AT.Check("the capital has a Granary", capital:GetBuildings():HasBuilding(granary));
		AT.Cleanup(function() WorldBuilder.CityManager():RemoveBuilding(capital, "BUILDING_GRANARY"); end);
		local j2 = info(sc);
		AT.Check("with the Granary: the Scout can upgrade to the Skirmisher", string.find(j2, "^true|UNIT_SKIRMISHER") ~= nil, j2);
		UnitManager.Kill(sc); AT.Ticks(1);
	end

	-- 3. build-disabled: a Heavy Chariot may not upgrade into a Knight the player cannot build
	plot = nextToCapital();
	local hc = AT.Spawn(me, "UNIT_HEAVY_CHARIOT", plot);
	killLater(hc);
	local k1 = info(hc);
	AT.Check("before: the Heavy Chariot can upgrade to the Knight", string.find(k1, "^true|UNIT_KNIGHT") ~= nil, k1);
	player:AttachModifierByID("DEVCE_AT_KNIGHT_BUILD_DISABLED");   -- stays for the rest of this game
	AT.Ticks(2);
	AT.Equal("the Knight is build-disabled: the capital cannot train it", AT.UI("CanBuild", me, capital:GetID(), "UNIT", "UNIT_KNIGHT"), "false");
	local k2 = info(hc);
	AT.Check("Knight build-disabled: the Heavy Chariot cannot upgrade", string.find(k2, "^false") ~= nil, k2);
end);

-- Movement rules (DevCE_MovementRulesTest): Scouts pay half in desert, Warriors half in woods.
AT.Register("MovementRules", function()
	local me = AT.Me();
	local capital = AT.Capital();
	local function flatClear(p) return AT.IsFreeLand(p) and p:IsFlatlands() and p:GetFeatureType() == -1 and not p:IsRiver(); end
	-- cost of one step from -> to for a fresh unit of the type (nil when the move did not happen)
	local function stepCost(unitType, from, to)
		local u = AT.Spawn(me, unitType, from);
		local id = u:GetID();
		local m0 = u:GetMovesRemaining();
		if AT.UI("MoveTo", me, id, to:GetX(), to:GetY()) ~= "requested" then return nil; end
		AT.Ticks(6);
		u = AT.UnitByID(me, id);
		if u == nil or u:GetX() ~= to:GetX() or u:GetY() ~= to:GetY() then return nil; end
		local cost = m0 - u:GetMovesRemaining();
		UnitManager.Kill(u);
		AT.Ticks(1);
		return cost;
	end
	-- a terrain / feature tile with a clear flat neighbour to step from
	local from, to;
	local function findStep(isTarget)
		local target = AT.FindPlot(capital:GetX(), capital:GetY(), 1, 30, function(p)
			if not (isTarget(p) and AT.IsFreeLand(p) and not p:IsRiver()) then return false; end
			for _, n in ipairs(AT.Neighbours(p)) do if flatClear(n) and not isTarget(n) then return true; end end
			return false;
		end);
		if target == nil then return nil, nil; end
		for _, n in ipairs(AT.Neighbours(target)) do if flatClear(n) and not isTarget(n) then return n, target; end end
	end
	-- desert: two steps (the Lua move counts are whole numbers, so one 0.5 step would read as 1)
	local desert = GameInfo.Terrains.TERRAIN_DESERT.Index;
	local function isDesert(p)   -- unowned or ours (closed borders stop the walk)
		return p:GetTerrainType() == desert and p:GetFeatureType() == -1 and AT.IsFreeLand(p) and not p:IsRiver() and (p:GetOwner() == -1 or p:GetOwner() == me);
	end
	-- the first desert tile must be outside every zone of control, or the unit may not leave it this turn
	-- (any unit or foreign-owned tile next to it counts, to be safe)
	local function noZoc(p)
		for _, n in ipairs(AT.Neighbours(p)) do
			if n:GetUnitCount() > 0 or (n:GetOwner() ~= -1 and n:GetOwner() ~= me) then return false; end
		end
		return true;
	end
	local d1, d2;
	from, d1 = findStep(function(p)
		if not (isDesert(p) and noZoc(p)) then return false; end
		for _, n in ipairs(AT.Neighbours(p)) do if isDesert(n) then return true; end end
		return false;
	end);
	if from ~= nil then
		for _, n in ipairs(AT.Neighbours(d1)) do
			if isDesert(n) and Map.GetPlotDistance(n:GetX(), n:GetY(), from:GetX(), from:GetY()) == 2 then d2 = n; break; end
		end
	end
	local function twoSteps(unitType)
		local u = AT.Spawn(me, unitType, from);
		local id = u:GetID();
		local m0 = u:GetMovesRemaining();
		for i, t in ipairs({ d1, d2 }) do
			local r = AT.UI("MoveTo", me, id, t:GetX(), t:GetY());
			if r == "requested" then AT.Ticks(6); end
			u = AT.UnitByID(me, id);
			if u == nil or u:GetX() ~= t:GetX() or u:GetY() ~= t:GetY() then
				AT.Info(unitType .. " step " .. i, "did not happen (" .. r .. ")");
				if u ~= nil then UnitManager.Kill(u); AT.Ticks(1); end
				return nil;
			end
		end
		local cost = m0 - u:GetMovesRemaining();
		UnitManager.Kill(u);
		AT.Ticks(1);
		return cost;
	end
	if from == nil or d2 == nil then AT.Skip("desert", "no two flat desert tiles in a row on this map");
	else
		local scout, warrior = twoSteps("UNIT_SCOUT"), twoSteps("UNIT_WARRIOR");
		AT.Info("two desert steps", "Scout " .. tostring(scout) .. ", Warrior " .. tostring(warrior));
		if scout == nil or warrior == nil then AT.Skip("desert", "a test move did not happen");
		else AT.Near("desert: a Scout pays half of a Warrior", scout, warrior / 2); end
	end
	local forest = GameInfo.Features.FEATURE_FOREST.Index;
	from, to = findStep(function(p) return p:GetFeatureType() == forest and p:IsFlatlands(); end);
	if from == nil then AT.Skip("woods", "no flat woods tile on this map");
	else
		local scout, warrior = stepCost("UNIT_SCOUT", from, to), stepCost("UNIT_WARRIOR", from, to);
		AT.Info("woods step", "Scout " .. tostring(scout) .. ", Warrior " .. tostring(warrior));
		if scout == nil or warrior == nil then AT.Skip("woods", "a test move did not happen");
		else AT.Near("woods: a Warrior pays half of a Scout", warrior, scout / 2); end
	end
end);

-- Roads in enemy territory (CAPABILITY_DEVCE_NO_ENEMY_ROADS) and roads with a terrain reduction. Measured by counting steps:
-- a unit gets a whole number of moves and walks back and forth between two road tiles until it stops (Lua reads moves as
-- whole numbers, so the cost shows as how many steps fit). Test data (DevCE_MovementRulesTest): ancient roads cost 0.5;
-- Scouts have desert -50% and DEVCE_USE_ENEMY_ROADS = 1; Spearmen have no test property (Warriors carry hidden nationality).
-- The two tiles are shaped with WorldBuilder (terrain, no feature, a road) and given to another civilization's capital,
-- away from anything that exerts a zone of control. Declares war on that civilization; peace again at the end.
AT.Register("EnemyRoads", function()
	local me, player = AT.Me(), AT.Player();
	local other, otherPlayer = AT.LastOtherMajor();
	if other == nil then AT.Skip("set-up", "no other major civilization"); return; end
	local theirCity = otherPlayer:GetCities():GetCapitalCity();
	local function clear(p)
		return AT.IsFreeLand(p) and not p:IsRiver() and p:GetOwner() ~= me and p:GetResourceType() == -1 and p:GetImprovementType() == -1;
	end
	local function quiet(p)
		for _, n in ipairs(AT.Neighbours(p)) do if n:GetUnitCount() > 0 or n:IsCity() or n:GetDistrictType() ~= -1 then return false; end end
		return true;
	end
	local A, B;
	A = AT.FindPlot(theirCity:GetX(), theirCity:GetY(), 3, 6, function(p)
		if not (clear(p) and quiet(p)) then return false; end
		for _, n in ipairs(AT.Neighbours(p)) do if clear(n) and quiet(n) then B = n; return true; end end
		return false;
	end);
	if A == nil then AT.Skip("set-up", "no two quiet free tiles 3-6 from " .. Locale.Lookup(theirCity:GetName())); return; end
	local map = WorldBuilder.MapManager();
	local road = GameInfo.Routes.ROUTE_ANCIENT_ROAD.Index;
	local function shape(terrainType)
		for _, p in ipairs({ A, B }) do
			map:SetFeatureType(p, -1);
			map:SetTerrainType(p, GameInfo.Terrains[terrainType].Index);
			map:SetRouteType(p, road, false);
			WorldBuilder.CityManager():SetPlotOwner(p, theirCity);
		end
		AT.Ticks(2);
	end
	shape("TERRAIN_GRASS");
	AT.Check("the tiles have a road and belong to " .. Locale.Lookup(theirCity:GetName()),
		A:GetRouteType() == road and B:GetRouteType() == road and A:GetOwner() == other and B:GetOwner() == other,
		A:GetX() .. "," .. A:GetY() .. " and " .. B:GetX() .. "," .. B:GetY());
	-- steps a fresh unit makes with `moves` moves (useEnemyRoads: set its DEVCE_USE_ENEMY_ROADS, nil = keep)
	local function steps(unitType, moves, useEnemyRoads)
		local u = AT.Spawn(me, unitType, A);
		local id = u:GetID();
		if useEnemyRoads ~= nil then u:SetProperty("DEVCE_USE_ENEMY_ROADS", useEnemyRoads); end
		UnitManager.ChangeMovesRemaining(u, moves - u:GetMovesRemaining());
		AT.Ticks(1);
		local n = 0;
		for i = 1, 10 do
			local t = (i % 2 == 1) and B or A;
			if AT.UI("MoveTo", me, id, t:GetX(), t:GetY()) ~= "requested" then break; end
			AT.Ticks(4);
			u = AT.UnitByID(me, id);
			if u == nil or u:GetX() ~= t:GetX() or u:GetY() ~= t:GetY() then break; end
			n = n + 1;
		end
		u = AT.UnitByID(me, id);
		if u ~= nil then UnitManager.Kill(u); AT.Ticks(1); end
		return n;
	end
	local dip = player:GetDiplomacy();
	if dip:IsAtWarWith(other) then dip:MakePeaceWith(other, true); AT.Ticks(2); end
	AT.Equal("at peace: a Spearman (2 moves) uses their road (0.5 a step)", steps("UNIT_SPEARMAN", 2), 4);
	-- at war
	AT.Meet(other);
	dip:DeclareWarOn(other, WarTypes.FORMAL_WAR, true);   -- as the base game's scripts declare war
	AT.Cleanup(function() local d = player:GetDiplomacy(); if d:IsAtWarWith(other) then d:MakePeaceWith(other, true); end end);
	AT.Ticks(4);
	if not AT.Check("at war with player " .. other, dip:IsAtWarWith(other)) then return; end
	AT.Equal("at war: a Spearman gets no road in their territory (grass, 1 a step)", steps("UNIT_SPEARMAN", 2), 2);
	AT.Equal("at war: a Spearman with DEVCE_USE_ENEMY_ROADS keeps the road", steps("UNIT_SPEARMAN", 2, 1), 4);
	AT.Equal("at war: a Scout (DEVCE_USE_ENEMY_ROADS from its ability) keeps the road", steps("UNIT_SCOUT", 2), 4);
	-- road x terrain reduction: desert road for a Scout = 0.5 x 50% = 0.25
	shape("TERRAIN_DESERT");
	AT.Equal("desert road: a Scout (1 move) pays 0.25 a step", steps("UNIT_SCOUT", 1), 4);
	AT.Equal("desert, no road (at war, property 0): a Scout pays 0.5 a step", steps("UNIT_SCOUT", 1, 0), 2);
	dip:MakePeaceWith(other, true);
	AT.Ticks(4);
	AT.Equal("desert road at peace: a Spearman (no reduction, 1 move) pays 0.5 a step", steps("UNIT_SPEARMAN", 1), 2);
end);

-- True stealth (DevCE_StealthTest): Scouts are truly stealthed, Warriors detect within 1 tile (as the game's stealth does for
-- every unit). The detector walks up as a player would; walking onto an undetected stealthed unit pushes it away.
-- "Shown" is what the map draws: the UI script tracks Events.UnitVisibilityChanged (the event behind the unit flags), because
-- PlayersVisibility:IsUnitVisible does not follow true stealth.
AT.Register("UnitStealth", function()
	local me, capital = AT.Me(), AT.Capital();
	local barb = AT.Barbarian();
	if barb == nil then AT.Skip("set-up", "no barbarian player"); return; end
	local vis = PlayersVisibility[me];
	-- a visible tile for the Scout, nothing around it, and a tile 2 away to walk the detector in from
	local plot, start, nextTo;
	plot = AT.FindPlot(capital:GetX(), capital:GetY(), 2, 4, function(p)
		if not (AT.IsFreeLand(p) and vis:IsVisible(p:GetX(), p:GetY())) then return false; end
		for _, n in ipairs(AT.Neighbours(p)) do if n:GetUnitCount() > 0 then return false; end end
		for _, n in ipairs(AT.Neighbours(p)) do
			if AT.IsFreeLand(n) and n:IsFlatlands() then
				for _, s in ipairs(AT.Neighbours(n)) do
					if AT.IsFreeLand(s) and s:IsFlatlands() and Map.GetPlotDistance(s:GetX(), s:GetY(), p:GetX(), p:GetY()) == 2 then start, nextTo = s, n; return true; end
				end
			end
		end
		return false;
	end);
	if plot == nil then AT.Skip("set-up", "no suitable visible tile 2-4 from the capital"); return; end
	local sid = AT.Spawn(barb, "UNIT_SCOUT", plot):GetID();
	AT.Info("barbarian Scout", plot:GetX() .. "," .. plot:GetY() .. ", true stealth " .. AT.Prop(AT.UnitByID(barb, sid), "DEVCE_TRUE_STEALTH"));
	AT.Ticks(4);
	local function shown() return AT.UI("MapVisibility", barb, sid) ~= "0"; end
	AT.Equal("a truly stealthed barbarian Scout is not shown", shown(), false);
	local wid = AT.Spawn(me, "UNIT_WARRIOR", start):GetID();
	AT.Equal("detector walks next to the Scout", AT.UI("MoveTo", me, wid, nextTo:GetX(), nextTo:GetY()), "requested");
	AT.Ticks(10);
	local w = AT.UnitByID(me, wid);
	AT.Info("detector position", w ~= nil and (w:GetX() .. "," .. w:GetY()) or "gone");
	AT.Equal("a Warrior next to it detects it", shown(), true);
	if AT.ByEye then AT.Ask("the barbarian Scout at " .. plot:GetX() .. "," .. plot:GetY() .. " is shown on the map"); end
	-- the detector leaves (walking; teleported when the walk is refused: it entered the revealed Scout's zone of control this turn)
	UnitManager.RestoreMovement(AT.UnitByID(me, wid));
	AT.UI("MoveTo", me, wid, start:GetX(), start:GetY());
	AT.Ticks(10);
	w = AT.UnitByID(me, wid);
	if w:GetX() ~= start:GetX() or w:GetY() ~= start:GetY() then
		AT.Info("detector walk away", "refused, teleported instead");
		UnitManager.MoveUnit(w, start:GetX(), start:GetY());
		AT.Ticks(6);
	end
	AT.Equal("the Warrior left: the Scout is hidden again", shown(), false);
	-- the detector walks back (a teleport is no move for the redraw) and is removed
	UnitManager.RestoreMovement(AT.UnitByID(me, wid));
	AT.UI("MoveTo", me, wid, nextTo:GetX(), nextTo:GetY());
	AT.Ticks(10);
	w = AT.UnitByID(me, wid);
	AT.Info("detector back at", w:GetX() .. "," .. w:GetY());
	AT.Equal("the Warrior is back: shown again", shown(), true);
	UnitManager.Kill(AT.UnitByID(me, wid));
	AT.Ticks(6);
	AT.Equal("the Warrior was removed: the Scout is hidden again (DestroyUnit redraw)", shown(), false);
	-- walking onto it with a unit that does not detect
	local spear = AT.Spawn(me, "UNIT_SPEARMAN", nextTo);
	local r = AT.UI("MoveTo", me, spear:GetID(), plot:GetX(), plot:GetY());
	if r ~= "requested" then AT.Skip("displacement", "the move onto the Scout's tile was " .. r); return; end
	AT.Ticks(10);
	local sp = AT.UnitByID(me, spear:GetID());
	AT.Info("Spearman position", sp ~= nil and (sp:GetX() .. "," .. sp:GetY()) or "gone");
	local s = AT.UnitByID(barb, sid);
	AT.Check("the Scout is still alive", s ~= nil);
	if s ~= nil then AT.Check("the Scout was pushed off its tile", s:GetX() ~= plot:GetX() or s:GetY() ~= plot:GetY(), s:GetX() .. "," .. s:GetY()); end
end);

-- Zone of control and true stealth (DevCE_StealthTest: Scouts truly stealthed, Warriors detect on adjacent tiles).
-- Layout: an enemy on E; the mover starts on S, steps onto A (next to E) and then tries to step on to B. A unit that
-- entered an enemy's zone of control this turn may not leave it, so it stays on A ("stuck"); otherwise it reaches B ("left").
-- Wanted: a hidden stealthed unit ignores zones of control, a revealed one does not; an undetected one exerts none.
AT.Register("StealthZoc", function()
	local me, capital = AT.Me(), AT.Capital();
	local barb = AT.Barbarian();
	if barb == nil then AT.Skip("set-up", "no barbarian player"); return; end
	local function clear(p)
		return AT.IsFreeLand(p) and p:IsFlatlands() and p:GetFeatureType() == -1 and not p:IsRiver() and (p:GetOwner() == -1 or p:GetOwner() == me);
	end
	local function quiet(p)   -- no units on or next to it
		if p:GetUnitCount() > 0 then return false; end
		for _, n in ipairs(AT.Neighbours(p)) do if n:GetUnitCount() > 0 then return false; end end
		return true;
	end
	local function dist(p, q) return Map.GetPlotDistance(p:GetX(), p:GetY(), q:GetX(), q:GetY()); end
	local S, A, B;
	local E = AT.FindPlot(capital:GetX(), capital:GetY(), 3, 12, function(e)
		if not (clear(e) and quiet(e)) then return false; end
		for _, a in ipairs(AT.Neighbours(e)) do
			if clear(a) and quiet(a) then
				local outer = {};
				for _, n in ipairs(AT.Neighbours(a)) do
					if clear(n) and quiet(n) and dist(n, e) == 2 then outer[#outer + 1] = n; end
				end
				if #outer >= 2 then S, A, B = outer[1], a, outer[2]; return true; end
			end
		end
		return false;
	end);
	if E == nil then AT.Skip("set-up", "no quiet flat layout 3-12 from the capital"); return; end
	local function xy(p) return p:GetX() .. "," .. p:GetY(); end
	AT.Info("layout", "enemy " .. xy(E) .. ", mover " .. xy(S) .. " > " .. xy(A) .. " > " .. xy(B));
	-- one case: enemy unit on E, mover walks S > A > B; returns "left", "stuck" or why it could not run
	local function case(enemyType, moverOwner, moverType)
		local enemyOwner = moverOwner == me and barb or me;
		local enemy = AT.Spawn(enemyOwner, enemyType, E);
		local eid = enemy:GetID();
		local mover = AT.Spawn(moverOwner, moverType, S);
		local mid = mover:GetID();
		AT.Info(moverType .. " vs " .. enemyType, "mover stealth " .. AT.Prop(mover, "DEVCE_TRUE_STEALTH") .. " detect " .. AT.Prop(mover, "DEVCE_STEALTH_DETECT")
			.. "; enemy stealth " .. AT.Prop(enemy, "DEVCE_TRUE_STEALTH") .. " detect " .. AT.Prop(enemy, "DEVCE_STEALTH_DETECT"));
		local result;
		for i, t in ipairs({ A, B }) do
			local r = AT.UI("MoveTo", moverOwner, mid, t:GetX(), t:GetY());
			if r == "requested" then AT.Ticks(6); end
			local u = AT.UnitByID(moverOwner, mid);
			if u == nil then result = "mover gone"; break; end
			if u:GetX() ~= t:GetX() or u:GetY() ~= t:GetY() then
				result = i == 1 and ("did not reach A (" .. r .. ", at " .. u:GetX() .. "," .. u:GetY() .. ")") or "stuck";
				break;
			end
			if i == 2 then result = "left"; end
		end
		local u = AT.UnitByID(moverOwner, mid); if u ~= nil then UnitManager.Kill(u); end
		local e = AT.UnitByID(enemyOwner, eid); if e ~= nil then UnitManager.Kill(e); end
		AT.Ticks(2);
		return result;
	end
	-- 1. our mover, barbarian enemy
	AT.Equal("control: our Spearman next to a barbarian Spearman is held by its zone of control", case("UNIT_SPEARMAN", me, "UNIT_SPEARMAN"), "stuck");
	AT.Equal("our hidden Scout (the barbarian Spearman does not detect) ignores its zone of control", case("UNIT_SPEARMAN", me, "UNIT_SCOUT"), "left");
	AT.Equal("our Scout revealed by a barbarian Warrior is held by its zone of control", case("UNIT_WARRIOR", me, "UNIT_SCOUT"), "stuck");
	-- 2. barbarian stealthed Scout as the enemy, our mover
	AT.Equal("an undetected barbarian Scout exerts no zone of control on our Spearman", case("UNIT_SCOUT", me, "UNIT_SPEARMAN"), "left");
	AT.Equal("a barbarian Scout detected by our Warrior holds it with its zone of control", case("UNIT_SCOUT", me, "UNIT_WARRIOR"), "stuck");
end);

-- Hidden nationality (DevCE_HiddenNationalityTest gives Warriors the property): attacking another civ's unit needs no war;
-- a hidden-nationality unit is no garrison.
AT.Register("HiddenNationality", function()
	local me, capital = AT.Me(), AT.Capital();
	local other = AT.OtherMajor();
	if other == nil then AT.Skip("set-up", "no other major civilization"); return; end
	local plot = AT.FindPlot(capital:GetX(), capital:GetY(), 1, 3, function(p)
		if not (AT.IsFreeLand(p) and p:GetOwner() == me) then return false; end
		local free = 0;
		for _, n in ipairs(AT.Neighbours(p)) do if AT.IsFreeLand(n) then free = free + 1; end end
		return free >= 2;
	end);
	if plot == nil then AT.Skip("set-up", "no free tile with free neighbours"); return; end
	AT.Spawn(other, "UNIT_SPEARMAN", plot);
	local spots = {};
	for _, n in ipairs(AT.Neighbours(plot)) do if AT.IsFreeLand(n) then spots[#spots + 1] = n; end end
	local warrior = AT.Spawn(me, "UNIT_WARRIOR", spots[1]);
	local spear = AT.Spawn(me, "UNIT_SPEARMAN", spots[2]);
	AT.Ticks(3);
	local diplomacy = AT.Player():GetDiplomacy();
	if not AT.Meet(other) then AT.Skip("checks", "the two civilizations have not met"); return; end
	if diplomacy:IsAtWarWith(other) then AT.Skip("checks", "already at war"); return; end
	if not diplomacy:CanDeclareWarOn(other, WarTypes.FORMAL_WAR, true) then AT.Skip("checks", "war with player " .. other .. " is not possible now (a recent peace?)"); return; end
	local wid = warrior:GetID();
	AT.Equal("normal unit: attacking starts a war", AT.UI("AttackStartsWar", me, spear:GetID(), plot:GetX(), plot:GetY()) ~= "", true);
	AT.UnitByID(me, wid):SetProperty("DEVCE_HIDDEN_NATIONALITY", 1);
	AT.Equal("hidden nationality: attacking starts no war (unit object)", AT.UI("AttackStartsWarObject", me, wid, plot:GetX(), plot:GetY()), "");
	AT.Equal("hidden nationality: attacking starts no war (component id, as the base UI asks)", AT.UI("AttackStartsWar", me, wid, plot:GetX(), plot:GetY()), "");
	AT.UnitByID(me, wid):SetProperty("DEVCE_HIDDEN_NATIONALITY", 0);
	AT.Equal("property 0: attacking starts a war again", AT.UI("AttackStartsWar", me, wid, plot:GetX(), plot:GetY()) ~= "", true);
	-- garrison: the city's defence with the Warrior inside, hidden or not
	local cityPlot = Map.GetPlot(capital:GetX(), capital:GetY());
	local g = AT.Spawn(me, "UNIT_WARRIOR", cityPlot);
	local gid = g:GetID();
	local center = capital:GetDistricts():GetDistrictAtLocation(capital:GetX(), capital:GetY());
	AT.UnitByID(me, gid):SetProperty("DEVCE_HIDDEN_NATIONALITY", 0);
	AT.Ticks(2);
	local normal = center:GetDefenseStrength();
	AT.UnitByID(me, gid):SetProperty("DEVCE_HIDDEN_NATIONALITY", 1);
	AT.Ticks(2);
	local hidden = center:GetDefenseStrength();
	AT.Info("garrison (low priority, not checked): city defence with the Warrior normal / hidden", normal .. " / " .. hidden);
end);

-- ===========================================================================
--	City tests
-- ===========================================================================

-- Local great people: points per city (city property DEVCE_LGP_POINTS_<class>), the player's total stays 0, a city reaching the
-- threshold spawns the great person, great people can be bought.
AT.Register("LocalGreatPeople", function()
	local me, city = AT.Me(), AT.Capital();
	-- earning: the Palace gives the capital Great Merchant points (DevCE_LocalGreatPeopleTest)
	local merchant = GameInfo.GreatPersonClasses.GREAT_PERSON_CLASS_MERCHANT;
	local mkey = "DEVCE_LGP_POINTS_" .. merchant.GreatPersonClassType;
	local p0 = AT.Prop(city, mkey);
	AT.EndTurns(2);   -- the turn's points land after the new turn starts: two turns always include one payout
	local p1 = AT.Prop(city, mkey);
	AT.Check("the city earned Great Merchant points (Palace)", p1 > p0, string.format("%.1f -> %.1f points", p0 / 256, p1 / 256));
	AT.Equal("the player's total stays 0", AT.Player():GetGreatPeoplePoints():GetPointsTotal(merchant.Index), 0);
	-- spawning: a Great Scientist when the city's points pass the threshold
	local class = GameInfo.GreatPersonClasses.GREAT_PERSON_CLASS_SCIENTIST;
	local key = "DEVCE_LGP_POINTS_" .. class.GreatPersonClassType;
	local function scientists()
		local n = 0;
		for _, u in AT.Player():GetUnits():Members() do if GameInfo.Units[u:GetType()].UnitType == class.UnitType then n = n + 1; end end
		return n;
	end
	local n0 = scientists();
	city:SetProperty(key, 100000 * 256);
	AT.EndTurns(1);
	AT.Equal("past the threshold: a Great Scientist appears", scientists(), n0 + 1);
	AT.Check("the city's points were used up", AT.Prop(city, key) < 100000 * 256, string.format("%.1f points left", AT.Prop(city, key) / 256));
	AT.Equal("a Great Scientist can be bought with gold", AT.UI("CanPurchase", me, city:GetID(), "UNIT", class.UnitType, "YIELD_GOLD"), "true");
	-- faith, as the purchase list: a price is shown, it cannot be bought without the faith, buying spends exactly the price
	local religion = AT.Player():GetReligion();
	local faith0 = religion:GetFaithBalance();
	if faith0 > 0 then religion:ChangeFaithBalance(-faith0); end
	AT.Ticks(1);
	local function faithInfo() return AT.UI("PurchaseInfo", me, city:GetID(), "UNIT", class.UnitType, "YIELD_FAITH"); end
	local f0 = faithInfo();
	local cost = tonumber(string.match(f0, "|(%-?[%d%.]+)$")) or 0;
	AT.Info("Great Scientist for faith (canBuy|cost)", f0);
	AT.Check("a faith price is shown", cost > 0, f0);
	AT.Check("no faith: a Great Scientist cannot be bought with faith", string.find(f0, "^false") ~= nil, f0);
	if cost > 0 then
		religion:ChangeFaithBalance(cost + 10);
		AT.Ticks(1);
		local f1 = faithInfo();
		AT.Check("enough faith: it can be bought", string.find(f1, "^true") ~= nil, f1);
		local n1 = scientists();
		local before = religion:GetFaithBalance();
		AT.Equal("bought with faith", AT.UI("Purchase", me, city:GetID(), "UNIT", class.UnitType, "YIELD_FAITH"), "requested");
		AT.Ticks(4);
		AT.Equal("a Great Scientist appeared", scientists(), n1 + 1);
		-- the price steps are 10 faith per point (or the discount %); a little other faith income in the same batches is allowed
		AT.Near("the shown price was spent", before - religion:GetFaithBalance(), cost, 3);
	end
end);

-- Barbarian peace in play: our Archer next to a real barbarian (a camp's unit, not one spawned here: those stay idle) is
-- (an Archer: DevCE_StealthTest makes every Scout, Slinger and Builder truly stealthed, which the barbarians cannot see)
-- left alone while we have DEVCE_BARBARIAN_PEACE and attacked once we are at war again.
AT.Register("BarbarianPeaceInPlay", function()
	local me, player = AT.Me(), AT.Player();
	local barb = AT.Barbarian();
	if barb == nil then AT.Skip("set-up", "no barbarian player"); return; end
	AT.Cleanup(function() player:SetProperty("DEVCE_BARBARIAN_PEACE", 0); end);
	local function free(p) return AT.IsFreeLand(p) and p:IsFlatlands() and p:GetFeatureType() == -1 and (p:GetOwner() == -1 or p:GetOwner() == me); end
	local spot, enemy;
	for _, u in Players[barb]:GetUnits():Members() do
		local def = GameInfo.Units[u:GetType()];
		if def.Domain == "DOMAIN_LAND" and def.Combat > 0 and def.PromotionClass ~= "PROMOTION_CLASS_RECON" then
			for _, n in ipairs(AT.Neighbours(Map.GetPlot(u:GetX(), u:GetY()))) do
				if free(n) then spot, enemy = n, u; break; end
			end
		end
		if spot ~= nil then break; end
	end
	if spot == nil then AT.Skip("set-up", "no barbarian land combat unit with a free flat tile next to it"); return; end
	local sid = AT.Spawn(me, "UNIT_ARCHER", spot):GetID();
	AT.Info("in play", "our Archer at " .. spot:GetX() .. "," .. spot:GetY() .. ", barbarian " .. GameInfo.Units[enemy:GetType()].UnitType .. " at " .. enemy:GetX() .. "," .. enemy:GetY());
	player:SetProperty("DEVCE_BARBARIAN_PEACE", 1);
	AT.EndTurns(1);
	local s = AT.UnitByID(me, sid);
	AT.Check("at peace: the Archer was not attacked", s ~= nil and s:GetDamage() == 0, s ~= nil and ("damage " .. s:GetDamage()) or "killed");
	player:SetProperty("DEVCE_BARBARIAN_PEACE", 0);
	local attacked = false;
	for _ = 1, 2 do
		AT.EndTurns(1);
		s = AT.UnitByID(me, sid);
		if s == nil or s:GetDamage() > 0 then attacked = true; break; end
	end
	AT.Check("at war again: the barbarians attacked the Archer", attacked, s ~= nil and ("damage " .. s:GetDamage()) or "killed");
end);

-- A second city of the local player (founded by the test when there is none yet).
function AT.SecondCity()
	local capital = AT.Capital();
	for _, c in AT.Player():GetCities():Members() do if c:GetID() ~= capital:GetID() then return c; end end
	local plot = AT.FindPlot(capital:GetX(), capital:GetY(), 4, 20, function(p)
		if not AT.IsFreeLand(p) or (p:GetOwner() ~= -1 and p:GetOwner() ~= AT.Me()) then return false; end
		for i = 0, 63 do
			local pl = Players[i];
			if pl ~= nil and pl:IsAlive() then
				for _, c in pl:GetCities():Members() do
					if Map.GetPlotDistance(p:GetX(), p:GetY(), c:GetX(), c:GetY()) < 4 then return false; end
				end
			end
		end
		return true;
	end);
	if plot == nil then return nil; end
	local settler = UnitManager.InitUnit(AT.Me(), "UNIT_SETTLER", plot:GetX(), plot:GetY());
	AT.Ticks(2);
	local r = AT.UI("FoundCityWith", AT.Me(), settler:GetID());
	AT.Ticks(4);
	local city = Cities.GetCityInPlot(plot:GetX(), plot:GetY());
	AT.Info("second city", city ~= nil and ("founded at " .. plot:GetX() .. "," .. plot:GetY()) or ("not founded: " .. tostring(r)));
	return city;
end

-- Trade route yields (DevCE_TradeRouteYields; rates and wonder counts are city properties): the engine's route yield
-- calculation for a domestic route A -> B.
AT.Register("TradeRouteYields", function()
	local me, a = AT.Me(), AT.Capital();
	local b = AT.SecondCity();
	if b == nil then AT.Skip("set-up", "no place for a second city"); return; end
	local tm = Game.GetTradeManager();
	local keys = { "DEVCE_TRT_WONDERS", "DEVCE_TRT_GOLD_PER_DEST_WONDER", "DEVCE_TRT_DEST_FAITH_PER_ORIGIN_WONDER", "DEVCE_TRT_FOOD_PER_ORIGIN_WONDER" };
	for _, c in ipairs({ a, b }) do
		for _, k in ipairs(keys) do local old = AT.Prop(c, k); AT.Cleanup(function() c:SetProperty(k, old); end); end
	end
	local function origin(y) return tm:CalculateOriginYieldFromModifiers(me, a:GetID(), me, b:GetID(), GameInfo.Yields[y].Index); end
	local function dest(y) return tm:CalculateDestinationYieldFromModifiers(me, a:GetID(), me, b:GetID(), GameInfo.Yields[y].Index); end
	for _, c in ipairs({ a, b }) do
		c:SetProperty("DEVCE_TRT_GOLD_PER_DEST_WONDER", 2); c:SetProperty("DEVCE_TRT_DEST_FAITH_PER_ORIGIN_WONDER", 1);
		c:SetProperty("DEVCE_TRT_FOOD_PER_ORIGIN_WONDER", 0); c:SetProperty("DEVCE_TRT_WONDERS", 0);
	end
	local gold0, faith0, food0 = origin("YIELD_GOLD"), dest("YIELD_FAITH"), origin("YIELD_FOOD");
	b:SetProperty("DEVCE_TRT_WONDERS", 1);
	AT.Near("+2 gold to the origin per wonder in the destination", origin("YIELD_GOLD") - gold0, 2);
	a:SetProperty("DEVCE_TRT_WONDERS", 1);
	AT.Near("+1 faith to the destination per wonder in the origin (domestic)", dest("YIELD_FAITH") - faith0, 1);
	AT.Near("no food without the food rate", origin("YIELD_FOOD") - food0, 0);
	a:SetProperty("DEVCE_TRT_FOOD_PER_ORIGIN_WONDER", 1); b:SetProperty("DEVCE_TRT_FOOD_PER_ORIGIN_WONDER", 1);
	AT.Near("food rate 1: +1 food to the origin per wonder in the origin", origin("YIELD_FOOD") - food0, 1);
	a:SetProperty("DEVCE_TRT_FOOD_PER_ORIGIN_WONDER", 0); b:SetProperty("DEVCE_TRT_FOOD_PER_ORIGIN_WONDER", 0);
	AT.Near("food rate 0 again: no food", origin("YIELD_FOOD") - food0, 0);
end);

-- Trade route collections (DevCE_TradeRouteCollectionsTest): a route gives the destination +2 culture (and +3 gold when the
-- origin has a Monument) and the origin +1 science. City yield modifiers (amenities, loyalty) scale those: 25% tolerance.
AT.Register("TradeRouteCollections", function()
	local me, a = AT.Me(), AT.Capital();
	local b = AT.SecondCity();
	if b == nil then AT.Skip("set-up", "no place for a second city"); return; end
	AT.Civic("CIVIC_FOREIGN_TRADE");
	local monument = GameInfo.Buildings.BUILDING_MONUMENT.Index;
	if not a:GetBuildings():HasBuilding(monument) then
		for row in GameInfo.DevCE_BuildingGates() do   -- the Monument is gated (AutoTest, BuildingGatesTest): open its gates to build it
			if row.BuildingType == "BUILDING_MONUMENT" then local k, old = row.Property, AT.Prop(a, row.Property); a:SetProperty(k, 1); AT.Cleanup(function() a:SetProperty(k, old); end); end
		end
		WorldBuilder.CityManager():CreateBuilding(a, "BUILDING_MONUMENT", 100);
		AT.Ticks(2);
	end
	local hasMonument = a:GetBuildings():HasBuilding(monument);
	AT.Info("origin has a Monument", tostring(hasMonument));
	local trader = AT.Spawn(me, "UNIT_TRADER", Map.GetPlot(a:GetX(), a:GetY()));
	AT.Ticks(2);
	local cultureB, goldB, scienceA = b:GetYield(YieldTypes.CULTURE), b:GetYield(YieldTypes.GOLD), a:GetYield(YieldTypes.SCIENCE);
	local r = AT.UI("MakeTradeRoute", me, trader:GetID(), b:GetX(), b:GetY());
	if r ~= "requested" then AT.Skip("route", "the trade route was " .. r); return; end
	AT.Ticks(6);
	AT.Near("destination: +2 culture", b:GetYield(YieldTypes.CULTURE) - cultureB, 2, 0.5);
	if hasMonument then AT.Near("destination: +3 gold (the origin has a Monument)", b:GetYield(YieldTypes.GOLD) - goldB, 3, 0.75);
	else AT.Skip("destination: +3 gold", "the Monument could not be built in the origin"); end
	AT.Near("origin: +1 science", a:GetYield(YieldTypes.SCIENCE) - scienceA, 1, 0.25);
	-- the route ends (its trader is removed, as when it is killed): the yields go away
	local t = AT.UnitByID(me, trader:GetID());
	if t ~= nil then UnitManager.Kill(t); end
	AT.Ticks(6);
	AT.Near("route ended: the destination's culture is back", b:GetYield(YieldTypes.CULTURE) - cultureB, 0, 0.5);
	if hasMonument then AT.Near("route ended: the destination's gold is back", b:GetYield(YieldTypes.GOLD) - goldB, 0, 0.75); end
	AT.Near("route ended: the origin's science is back", a:GetYield(YieldTypes.SCIENCE) - scienceA, 0, 0.25);
end);

-- City-centre specialists (DevCE_CitySpecialistsTest: 5 types, slots by trait): lock a Scientist, its yield and the per-type
-- yield property.
AT.Register("CitySpecialists", function()
	local me, city = AT.Me(), AT.Capital();
	if CitySpecialists == nil or not CitySpecialists.IsEnabled() then AT.Check("city-centre specialists are on", false); return; end
	AT.Cleanup(function() CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_SCIENTIST", 0); city:SetProperty("DEVCE_SPECIALIST_YIELD_SPECIALIST_SCIENTIST_YIELD_SCIENCE", 0); end);
	AT.Check("the city has Scientist slots", AT.Prop(city, "DEVCE_SPECIALIST_SLOTS_SPECIALIST_SCIENTIST") >= 1, AT.Prop(city, "DEVCE_SPECIALIST_SLOTS_SPECIALIST_SCIENTIST"));
	local science0 = city:GetYield(YieldTypes.SCIENCE);
	AT.Equal("one Scientist locked", CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_SCIENTIST", 1), 1);
	AT.Ticks(2);
	local science1 = city:GetYield(YieldTypes.SCIENCE);
	-- +2 from the Scientist, minus whatever science the tile the citizen left gave (a reef or mountain-adjacent tile: up to 1)
	AT.Near("a Scientist adds about 2 Science (the citizen left a tile)", science1 - science0, 2, 1);
	city:SetProperty("DEVCE_SPECIALIST_YIELD_SPECIALIST_SCIENTIST_YIELD_SCIENCE", 3);
	AT.Ticks(2);
	AT.Near("yield property +3: 3 more Science per Scientist", city:GetYield(YieldTypes.SCIENCE) - science1, 3);
	city:SetProperty("DEVCE_SPECIALIST_YIELD_SPECIALIST_SCIENTIST_YIELD_SCIENCE", 0);
	AT.Equal("Scientist unlocked", CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_SCIENTIST", 0), 0);
	AT.Ticks(2);
	AT.Near("Science back", city:GetYield(YieldTypes.SCIENCE), science0);
	-- slots limit the locks; more slots (as a policy's modifier gives) allow more
	city:ChangePopulation(4);
	AT.Cleanup(function() city:ChangePopulation(-4); end);
	AT.Ticks(2);
	local skey = "DEVCE_SPECIALIST_SLOTS_SPECIALIST_SCIENTIST";
	local slots = AT.Prop(city, skey);
	AT.Equal("locking more Scientists than slots gives the slots", CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_SCIENTIST", slots + 1), slots);
	city:SetProperty(skey, slots + 2);
	AT.Cleanup(function() city:SetProperty(skey, slots); end);
	AT.Ticks(1);
	AT.Equal("2 more slots: " .. (slots + 2) .. " Scientists can be locked", CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_SCIENTIST", slots + 2), slots + 2);
	CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_SCIENTIST", 0);
	city:SetProperty(skey, slots);
	AT.Ticks(2);
	-- the game's auto-assign uses the slots: a faith focus puts a citizen in the Priest slot
	AT.UI("SetFocus", me, city:GetID(), "YIELD_FAITH", 1);
	AT.Cleanup(function() AT.UI("SetFocus", me, city:GetID(), "YIELD_FAITH", 0); end);
	AT.Ticks(4);
	AT.Check("faith focus: a Priest is working", AT.Prop(city, "DEVCE_SPECIALISTS_SPECIALIST_PRIEST") >= 1, "priests " .. AT.Prop(city, "DEVCE_SPECIALISTS_SPECIALIST_PRIEST"));
	AT.UI("SetFocus", me, city:GetID(), "YIELD_FAITH", 0);
	AT.Ticks(2);
	-- great person points: a locked Artist gives 2 Great Artist points per turn (to the city, with local great people)
	local akey = "DEVCE_LGP_POINTS_GREAT_PERSON_CLASS_ARTIST";
	AT.Equal("one Artist locked", CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_ARTIST", 1), 1);
	AT.Cleanup(function() CitySpecialists.SetLocked(me, city:GetID(), "SPECIALIST_ARTIST", 0); end);
	local a0 = AT.Prop(city, akey);
	AT.EndTurns(2);   -- two turns always include one payout
	local gained = (AT.Prop(city, akey) - a0) / 256;
	AT.Check("the Artist earned Great Artist points", gained >= 2 - 0.01, string.format("+%.1f points", gained));
end);

-- District citizens: the district properties DEVCE_CITIZEN_SLOTS and DEVCE_CITIZEN_<YieldType> on a Campus (no Library).
AT.Register("DistrictCitizens", function()
	local me, city = AT.Me(), AT.Capital();
	local campus = GameInfo.Districts.DISTRICT_CAMPUS;
	local district = city:GetDistricts():GetDistrictByType(campus.Index);
	if district == nil then
		local plot = AT.FindPlot(city:GetX(), city:GetY(), 1, 3, function(p)   -- a tile the Campus may go on (WorldBuilder silently refuses others)
			return AT.IsFreeLand(p) and p:GetOwner() == me and p:GetResourceType() == -1 and p:CanHaveDistrict(campus.Index, me, city:GetID());
		end);
		if plot == nil then AT.Skip("set-up", "no tile for a Campus"); return; end
		WorldBuilder.CityManager():CreateDistrict(city, "DISTRICT_CAMPUS", 100, plot);
		AT.Ticks(2);
		district = city:GetDistricts():GetDistrictByType(campus.Index);
	end
	if district == nil then AT.Check("a Campus was placed", false); return; end
	local x, y = district:GetX(), district:GetY();
	local index = Map.GetPlot(x, y):GetIndex();
	local keys = { "DEVCE_CITIZEN_SLOTS", "DEVCE_CITIZEN_YIELD_SCIENCE", "DEVCE_CITIZEN_YIELD_GOLD" };
	for _, k in ipairs(keys) do local old = AT.Prop(district, k); AT.Cleanup(function() district:SetProperty(k, old); end); end
	for _, k in ipairs(keys) do district:SetProperty(k, 0); end
	AT.Ticks(2);
	local none = AT.UI("CitizenSlots", me, city:GetID(), index);
	AT.Check("slots property 0: the Campus takes no citizen", none == "-|-" or none == "0|0", none .. "  (-|- = not listed)");
	district:SetProperty("DEVCE_CITIZEN_SLOTS", 1);
	AT.Ticks(2);
	local slots = AT.UI("CitizenSlots", me, city:GetID(), index);
	AT.Check("slots property 1: the Campus takes one citizen", string.find(slots, "|1$") ~= nil, slots);
	AT.UI("AssignCitizen", me, city:GetID(), x, y);
	AT.Ticks(3);
	AT.Check("a citizen works the Campus", string.find(AT.UI("CitizenSlots", me, city:GetID(), index), "^1|") ~= nil, AT.UI("CitizenSlots", me, city:GetID(), index));
	local science0, gold0 = city:GetYield(YieldTypes.SCIENCE), city:GetYield(YieldTypes.GOLD);
	district:SetProperty("DEVCE_CITIZEN_YIELD_SCIENCE", 1); district:SetProperty("DEVCE_CITIZEN_YIELD_GOLD", 1);
	AT.Ticks(2);
	AT.Near("yield properties: +1 Science per citizen", city:GetYield(YieldTypes.SCIENCE) - science0, 1);
	AT.Near("yield properties: +1 Gold per citizen", city:GetYield(YieldTypes.GOLD) - gold0, 1);
end);

-- Gold purchase unlocks: city property DEVCE_GOLD_PURCHASE_DISTRICT_CITY_CENTER lets the city buy Walls (build-only) with gold.
AT.Register("GoldPurchase", function()
	local me, city = AT.Me(), AT.Capital();
	AT.Tech("TECH_MASONRY");
	local keys = { "DEVCE_GOLD_PURCHASE_DISTRICT_CITY_CENTER", "DEVCE_GOLD_PURCHASE_ALL_BUILDINGS", "DEVCE_GOLD_PURCHASE_BUILDING_WALLS" };
	for _, k in ipairs(keys) do local old = AT.Prop(city, k); AT.Cleanup(function() city:SetProperty(k, old); end); city:SetProperty(k, 0); end
	AT.Ticks(1);
	local function can() return AT.UI("CanPurchase", me, city:GetID(), "BUILDING", "BUILDING_WALLS", "YIELD_GOLD"); end
	AT.Equal("no unlock: Walls cannot be bought", can(), "false");
	city:SetProperty("DEVCE_GOLD_PURCHASE_DISTRICT_CITY_CENTER", 1);
	AT.Equal("DISTRICT_CITY_CENTER = 1: Walls can be bought", can(), "true");
	city:SetProperty("DEVCE_GOLD_PURCHASE_DISTRICT_CITY_CENTER", 0);
	AT.Equal("DISTRICT_CITY_CENTER = 0: Walls cannot be bought again", can(), "false");
end);

-- A plain building of a district type (no building prerequisite, not unique, not a wonder), with its tech / civic given to
-- us: what a unique district that replaces that district must also be able to hold.
function AT.DistrictBuilding(districtType)
	for b in GameInfo.Buildings() do
		if b.PrereqDistrict == districtType and b.TraitType == nil and not b.IsWonder then
			local needsBuilding = false;
			for r in GameInfo.BuildingPrereqs() do if r.Building == b.BuildingType then needsBuilding = true; break; end end
			if not needsBuilding then
				if b.PrereqTech ~= nil then AT.Tech(b.PrereqTech); end
				if b.PrereqCivic ~= nil then AT.Civic(b.PrereqCivic); end
				return b;
			end
		end
	end
	return nil;
end

-- Keeping captured uniques: with the player property DEVCE_KEEP_CAPTURED_UNIQUES, a city we take keeps its unique district and
-- unique building (City::Manager::Transfer would turn them into our versions: a Hansa into an Industrial Zone, a Stave Church into
-- a Temple), and a kept district holds the generic district's buildings. The items are placed with WorldBuilder in AI capitals
-- (a unique building with its district and prerequisite buildings). Control: the same without the property reverts them.
-- Needs AI civilizations with a unique land district (Brazil, Germany, Greece, Kongo, Korea, Mali, Russia, Zulu) or a unique
-- building (America, Arabia, Georgia, Hungary, Japan, Maori, Mongolia, Norway, Ottoman): two for control + keep, one for keep only.
AT.Register("KeepCapturedUniques", function()
	local me, player = AT.Me(), AT.Player();
	AT.Cleanup(function() player:SetProperty("DEVCE_KEEP_CAPTURED_UNIQUES", 0); end);
	local candidates = {};
	for i = 0, 63 do
		local p = Players[i];
		if i ~= me and p ~= nil and p:IsMajor() and p:IsAlive() and p:GetCities():GetCapitalCity() ~= nil then
			local civ = PlayerConfigurations[i]:GetCivilizationTypeName();
			local traits = {};
			for t in GameInfo.CivilizationTraits() do if t.CivilizationType == civ then traits[t.TraitType] = true; end end
			local c = { player = p };
			for d in GameInfo.Districts() do
				if c.district == nil and d.TraitType ~= nil and traits[d.TraitType] then
					for r in GameInfo.DistrictReplaces() do
						if r.CivUniqueDistrictType == d.DistrictType and r.ReplacesDistrictType ~= "DISTRICT_HARBOR"
							and r.ReplacesDistrictType ~= "DISTRICT_AQUEDUCT" and r.ReplacesDistrictType ~= "DISTRICT_DAM" then
							c.district, c.generic = d, GameInfo.Districts[r.ReplacesDistrictType];
						end
					end
				end
			end
			for bld in GameInfo.Buildings() do
				if c.building == nil and bld.TraitType ~= nil and traits[bld.TraitType] and not bld.IsWonder then
					for r in GameInfo.BuildingReplaces() do
						if r.CivUniqueBuildingType == bld.BuildingType then c.building, c.genericBuilding = bld, GameInfo.Buildings[r.ReplacesBuildingType]; end
					end
				end
			end
			if c.district ~= nil or c.building ~= nil then
				c.both = c.district ~= nil and c.building ~= nil;
				candidates[#candidates + 1] = c;
			end
		end
	end
	if #candidates == 0 then AT.Skip("set-up", "no AI civilization with a unique land district or a unique building"); return; end
	-- the keep case (last) gets the easiest to set up: a unique district first, then the fewest prerequisite buildings
	-- (America's Film Studio needs a Theater Square and two museums, which WorldBuilder may not manage)
	local function score(c)
		local n = 0;
		if c.building ~= nil then for r in GameInfo.BuildingPrereqs() do if r.Building == c.building.BuildingType then n = n + 1; end end end
		return (c.district ~= nil and 100 or 0) + (c.building ~= nil and 10 or 0) - n;
	end
	for _, c in ipairs(candidates) do c.score = score(c); end
	table.sort(candidates, function(x, y) return x.score < y.score; end);
	local function grant(p, item)
		if item == nil then return; end
		if item.PrereqTech ~= nil then p:GetTechs():SetTech(GameInfo.Technologies[item.PrereqTech].Index, true); end
		if item.PrereqCivic ~= nil then p:GetCulture():SetCivic(GameInfo.Civics[item.PrereqCivic].Index, true); end
	end
	local function placeDistrict(c, city, district)
		local owner = c.player:GetID();
		if city:GetDistricts():GetDistrictByType(district.Index) ~= nil then return true; end
		grant(c.player, district);
		local plot = AT.FindPlot(city:GetX(), city:GetY(), 1, 3, function(p)
			return AT.IsFreeLand(p) and p:GetOwner() == owner and p:GetResourceType() == -1 and p:CanHaveDistrict(district.Index, owner, city:GetID());
		end);
		if plot == nil then return false; end
		WorldBuilder.CityManager():CreateDistrict(city, district.DistrictType, 100, plot);
		AT.Ticks(2);
		return city:GetDistricts():GetDistrictByType(district.Index) ~= nil;
	end
	-- place the items in the civilization's capital, take the city, report what it has afterwards
	local function takeWithUniques(c)
		local city = c.player:GetCities():GetCapitalCity();
		local x, y = city:GetX(), city:GetY();
		city:ChangePopulation(9);
		local placed = {};
		if c.district ~= nil then placed.district = placeDistrict(c, city, c.district); end
		if c.building ~= nil then
			local d = c.building.PrereqDistrict ~= nil and GameInfo.Districts[c.building.PrereqDistrict] or nil;
			if d == nil or d.DistrictType == "DISTRICT_CITY_CENTER" or placeDistrict(c, city, d) then
				for r in GameInfo.BuildingPrereqs() do
					if r.Building == c.building.BuildingType then
						local pre = GameInfo.Buildings[r.PrereqBuilding];
						grant(c.player, pre);
						WorldBuilder.CityManager():CreateBuilding(city, pre.BuildingType, 100);
					end
				end
				grant(c.player, c.building);
				WorldBuilder.CityManager():CreateBuilding(city, c.building.BuildingType, 100);
				AT.Ticks(2);
				placed.building = city:GetBuildings():HasBuilding(c.building.Index);
			else placed.building = false; end
		end
		CityManager.TransferCity(city, me, CityTransferTypes.BY_GIFT);
		AT.Ticks(4);
		local taken = Cities.GetCityInPlot(x, y);
		if taken == nil or taken:GetOwner() ~= me then return nil, "the city did not change hands"; end
		local r = { name = Locale.Lookup(taken:GetName()), id = taken:GetID(), placed = placed };
		if placed.district then
			r.unique = taken:GetDistricts():GetDistrictByType(c.district.Index) ~= nil;
			r.generic = taken:GetDistricts():GetDistrictByType(c.generic.Index) ~= nil;
		end
		if placed.building then
			r.uniqueBuilding = taken:GetBuildings():HasBuilding(c.building.Index);
			r.genericBuilding = taken:GetBuildings():HasBuilding(c.genericBuilding.Index);
		end
		return r;
	end
	local function describe(c, r)
		local items = {};
		if c.district ~= nil then items[#items + 1] = c.district.DistrictType .. (r.placed.district and "" or " (not placed)"); end
		if c.building ~= nil then items[#items + 1] = c.building.BuildingType .. (r.placed.building and "" or " (not placed)"); end
		return r.name .. ": " .. table.concat(items, ", ");
	end
	-- control (with two or more candidates): without the property the items become ours
	if #candidates >= 2 then
		player:SetProperty("DEVCE_KEEP_CAPTURED_UNIQUES", 0);
		local c = candidates[1];
		local r, why = takeWithUniques(c);
		if r == nil then AT.Skip("control", why); else
			AT.Info("control", describe(c, r));
			if r.placed.district then AT.Check("property 0: the unique district became the generic one", (not r.unique) and r.generic, "unique " .. tostring(r.unique) .. ", generic " .. tostring(r.generic)); end
			if r.placed.building then AT.Check("property 0: the unique building became the generic one", (not r.uniqueBuilding) and r.genericBuilding, "unique " .. tostring(r.uniqueBuilding) .. ", generic " .. tostring(r.genericBuilding)); end
		end
	else AT.Skip("control", "only one AI civilization with unique items"); end
	-- keep: with the property they stay, and the kept district holds the generic district's buildings
	player:SetProperty("DEVCE_KEEP_CAPTURED_UNIQUES", 1);
	local c = candidates[#candidates];
	local r, why = takeWithUniques(c);
	if r == nil then AT.Skip("keep", why); return; end
	AT.Info("keep", describe(c, r));
	if r.placed.district then
		AT.Check("property 1: the unique district stays", r.unique and not r.generic, "unique " .. tostring(r.unique) .. ", generic " .. tostring(r.generic));
		local building = AT.DistrictBuilding(c.generic.DistrictType);
		if r.unique and building ~= nil then
			AT.Ticks(2);
			AT.Equal("the kept " .. c.district.DistrictType .. " can hold a " .. building.BuildingType, AT.UI("CanBuild", me, r.id, "BUILDING", building.BuildingType), "true");
		end
	end
	if r.placed.building then AT.Check("property 1: the unique building stays", r.uniqueBuilding and not r.genericBuilding, "unique " .. tostring(r.uniqueBuilding) .. ", generic " .. tostring(r.genericBuilding)); end
	if not r.placed.district and not r.placed.building then AT.Skip("keep", "nothing could be placed in " .. r.name); end
end);

-- Founder uniques: a city founded by another civilization can build that civilization's unique unit while its property
-- DEVCE_BUILD_FOUNDER_UNIQUES is 1. The test takes a city from another major civilization (CityManager.TransferCity).
AT.Register("FounderUniques", function()
	local me, capital = AT.Me(), AT.Capital();
	-- another major civilization with a unique land unit (else a unique building) that it can build inland
	-- a unit is obsolete for its owner once the owner can build what it upgrades into (City::BuildQueue::CanTrain ->
	-- Rules::Units::IsUnitObsolete): the earlier tests grant many techs, so skip uniques that are obsolete for us
	local function obsoleteForMe(u)
		local up = GameInfo.UnitUpgrades[u.UnitType];
		local t = up ~= nil and GameInfo.Units[up.UpgradeUnit] or nil;
		if t == nil then return false; end
		local techs, culture = AT.Player():GetTechs(), AT.Player():GetCulture();
		return (t.PrereqTech == nil or techs:HasTech(GameInfo.Technologies[t.PrereqTech].Index))
			and (t.PrereqCivic == nil or culture:HasCivic(GameInfo.Civics[t.PrereqCivic].Index));
	end
	local otherPlayer, kind, unique;
	for i = 0, 63 do
		local p = Players[i];
		if i ~= me and p ~= nil and p:IsMajor() and p:IsAlive() and p:GetCities():GetCapitalCity() ~= nil then
			local civ = PlayerConfigurations[i]:GetCivilizationTypeName();
			-- a land unit from any of its traits first; else a city-centre building with no building prerequisite (one that
			-- replaces e.g. the Temple needs a Holy Site and a Shrine the taken city does not have). Districts: not in the feature yet.
			local traits = {};
			for t in GameInfo.CivilizationTraits() do if t.CivilizationType == civ then traits[t.TraitType] = true; end end
			for u in GameInfo.Units() do
				if u.TraitType ~= nil and traits[u.TraitType] and u.Domain == "DOMAIN_LAND" and not obsoleteForMe(u) then kind, unique = "UNIT", u; break; end
			end
			if unique == nil then
				for b in GameInfo.Buildings() do
					if b.TraitType ~= nil and traits[b.TraitType] and not b.IsWonder
						and (b.PrereqDistrict == nil or b.PrereqDistrict == "DISTRICT_CITY_CENTER") then
						local needsBuilding = false;
						for r in GameInfo.BuildingPrereqs() do if r.Building == b.BuildingType then needsBuilding = true; break; end end
						if not needsBuilding then kind, unique = "BUILDING", b; break; end
					end
				end
			end
			if unique ~= nil then otherPlayer = p; break; end
		end
	end
	if unique == nil then AT.Skip("set-up", "no other major civilization with a unique land unit or building"); return; end
	local typeName = unique.UnitType or unique.BuildingType;
	if unique.PrereqTech ~= nil then AT.Tech(unique.PrereqTech); end
	if unique.PrereqCivic ~= nil then AT.Civic(unique.PrereqCivic); end
	if unique.StrategicResource ~= nil then   -- e.g. Horses for a Cavalry replacement: the owner's resources count as usual
		local r = GameInfo.Resources[unique.StrategicResource].Index;
		local old = AT.Player():GetResources():GetResourceAmount(r);
		AT.SetResource(r, 100);
		AT.Cleanup(function() AT.SetResource(r, old); end);
	end
	local source = otherPlayer:GetCities():GetCapitalCity();
	local x, y = source:GetX(), source:GetY();
	CityManager.TransferCity(source, me, CityTransferTypes.BY_GIFT);
	AT.Ticks(4);
	local city = Cities.GetCityInPlot(x, y);
	if city == nil or city:GetOwner() ~= me then AT.Check("the city changed hands", false); return; end
	AT.Info("taken city", Locale.Lookup(city:GetName()) .. ", unique " .. kind .. " " .. typeName);
	city:SetProperty("DEVCE_BUILD_FOUNDER_UNIQUES", 1);
	AT.Ticks(1);
	AT.Equal("property 1: the taken city can build " .. typeName, AT.UI("CanBuild", me, city:GetID(), kind, typeName), "true");
	city:SetProperty("DEVCE_BUILD_FOUNDER_UNIQUES", 0);
	AT.Ticks(1);
	AT.Equal("property 0: it cannot", AT.UI("CanBuild", me, city:GetID(), kind, typeName), "false");
	AT.Equal("the capital cannot build it", AT.UI("CanBuild", me, capital:GetID(), kind, typeName), "false");
	city:SetProperty("DEVCE_BUILD_FOUNDER_UNIQUES", 1);
end);

-- Founder uniques for districts: a taken city with DEVCE_BUILD_FOUNDER_UNIQUES can also zone its founder's unique district.
-- Control: the generic district it replaces must be buildable there (population, placement); else the check is skipped.
AT.Register("FounderUniqueDistricts", function()
	local me, capital = AT.Me(), AT.Capital();
	local otherPlayer, unique, generic;
	for i = 0, 63 do
		local p = Players[i];
		if i ~= me and p ~= nil and p:IsMajor() and p:IsAlive() and p:GetCities():GetCapitalCity() ~= nil then
			local civ = PlayerConfigurations[i]:GetCivilizationTypeName();
			local traits = {};
			for t in GameInfo.CivilizationTraits() do if t.CivilizationType == civ then traits[t.TraitType] = true; end end
			for d in GameInfo.Districts() do
				if d.TraitType ~= nil and traits[d.TraitType] then
					for r in GameInfo.DistrictReplaces() do
						-- not the water / river ones (Harbor, Aqueduct, Dam): their placement depends on the map
						if r.CivUniqueDistrictType == d.DistrictType and r.ReplacesDistrictType ~= "DISTRICT_HARBOR"
							and r.ReplacesDistrictType ~= "DISTRICT_AQUEDUCT" and r.ReplacesDistrictType ~= "DISTRICT_DAM" then
							unique, generic = d, GameInfo.Districts[r.ReplacesDistrictType];
						end
					end
				end
				if unique ~= nil then break; end
			end
			if unique ~= nil then otherPlayer = p; break; end
		end
	end
	if unique == nil then AT.Skip("set-up", "no other major civilization with a unique land district"); return; end
	for _, d in ipairs({ unique, generic }) do
		if d.PrereqTech ~= nil then AT.Tech(d.PrereqTech); end
		if d.PrereqCivic ~= nil then AT.Civic(d.PrereqCivic); end
	end
	local source = otherPlayer:GetCities():GetCapitalCity();
	local x, y = source:GetX(), source:GetY();
	CityManager.TransferCity(source, me, CityTransferTypes.BY_GIFT);
	AT.Ticks(4);
	local city = Cities.GetCityInPlot(x, y);
	if city == nil or city:GetOwner() ~= me then AT.Check("the city changed hands", false); return; end
	AT.Info("taken city", Locale.Lookup(city:GetName()) .. ": " .. unique.DistrictType .. " (replaces " .. generic.DistrictType .. ")");
	city:ChangePopulation(6);   -- a new district needs population (one per 3 citizens): a captured capital is often too small
	AT.Ticks(2);
	city:SetProperty("DEVCE_BUILD_FOUNDER_UNIQUES", 1);
	if AT.UI("CanBuild", me, city:GetID(), "DISTRICT", generic.DistrictType) ~= "true" then
		AT.Skip("districts", "the taken city cannot build the generic " .. generic.DistrictType .. " either (placement?)");
		return;
	end
	AT.Equal("property 1: the taken city can build " .. unique.DistrictType, AT.UI("CanBuild", me, city:GetID(), "DISTRICT", unique.DistrictType), "true");
	city:SetProperty("DEVCE_BUILD_FOUNDER_UNIQUES", 0);
	AT.Ticks(1);
	AT.Equal("property 0: it cannot", AT.UI("CanBuild", me, city:GetID(), "DISTRICT", unique.DistrictType), "false");
	AT.Equal("the capital cannot build it", AT.UI("CanBuild", me, capital:GetID(), "DISTRICT", unique.DistrictType), "false");
	city:SetProperty("DEVCE_BUILD_FOUNDER_UNIQUES", 1);
	-- the district once built can hold the generic district's buildings
	local building = AT.DistrictBuilding(generic.DistrictType);
	local plot = AT.FindPlot(city:GetX(), city:GetY(), 1, 3, function(p)
		return AT.IsFreeLand(p) and p:GetOwner() == me and p:GetResourceType() == -1 and p:CanHaveDistrict(unique.Index, me, city:GetID());
	end);
	if building == nil or plot == nil then AT.Skip("a building in it", building == nil and "no plain building for " .. generic.DistrictType or "no tile for the district"); return; end
	WorldBuilder.CityManager():CreateDistrict(city, unique.DistrictType, 100, plot);
	AT.Ticks(2);
	if not AT.Check(unique.DistrictType .. " was built in the taken city", city:GetDistricts():GetDistrictByType(unique.Index) ~= nil) then return; end
	AT.Equal("the " .. unique.DistrictType .. " can hold a " .. building.BuildingType, AT.UI("CanBuild", me, city:GetID(), "BUILDING", building.BuildingType), "true");
	AT.Ticks(1);
end);

-- Tech / civic gates and the AI. The AI players never get DEVCE_AT_TECH_GATE / DEVCE_AT_CIVIC_GATE, so Pottery and
-- Craftsmanship are shut for them all game (Sql/DevCE_AutoTest.sql). They must not get them, and must not stall on them
-- (always researching a tech and progressing a civic). Runs last: by then the AI has had the most turns.
AT.Register("AIGates", function()
	local pottery, craft = GameInfo.Technologies.TECH_POTTERY.Index, GameInfo.Civics.CIVIC_CRAFTSMANSHIP.Index;
	local n = 0;
	for i = 0, 63 do
		local p = Players[i];
		if i ~= AT.Me() and p ~= nil and p:IsMajor() and p:IsAlive() and not p:IsHuman() then
			n = n + 1;
			local techs, culture = p:GetTechs(), p:GetCulture();
			local name = "AI player " .. i;
			if AT.Prop(p, "DEVCE_AT_TECH_GATE") >= 1 then AT.Skip(name .. ": Pottery gate", "the gate is open for it");
			else
				AT.Equal(name .. ": does not know Pottery (gated)", techs:HasTech(pottery), false);
				AT.Check(name .. ": is not researching Pottery", techs:GetResearchingTech() ~= pottery);
			end
			local r = techs:GetResearchingTech();
			AT.Check(name .. ": is researching a tech", r ~= -1, r ~= -1 and GameInfo.Technologies[r].TechnologyType or "none");
			if AT.Prop(p, "DEVCE_AT_CIVIC_GATE") >= 1 then AT.Skip(name .. ": Craftsmanship gate", "the gate is open for it");
			else
				AT.Equal(name .. ": does not know Craftsmanship (gated)", culture:HasCivic(craft), false);
				AT.Check(name .. ": is not progressing Craftsmanship", culture:GetProgressingCivic() ~= craft);
			end
			local c = culture:GetProgressingCivic();
			AT.Check(name .. ": is progressing a civic", c ~= -1, c ~= -1 and GameInfo.Civics[c].CivicType or "none");
		end
	end
	if n == 0 then AT.Skip("AI players", "no AI major civilization alive"); end
	AT.Info("game turn", Game.GetCurrentGameTurn());
end);

-- ---- set-ups for checks by a human (not part of AT.Run) --------------------------------------------------------------------
-- AT.SetupStealth() / AT.SetupHiddenNationality() place units near the capital and print what to try. Throwaway games only.
local function SetupSpot(minD, maxD, need)
	local capital = AT.Capital();
	local function free(p) return AT.IsFreeLand(p) and p:IsFlatlands() and p:GetFeatureType() == -1 and (p:GetOwner() == -1 or p:GetOwner() == AT.Me()); end
	return AT.FindPlot(capital:GetX(), capital:GetY(), minD, maxD, function(p)
		if not free(p) then return false; end
		local n = 0;
		for _, q in ipairs(AT.Neighbours(p)) do if free(q) then n = n + 1; end end
		return n >= need;
	end), free;
end
local function XY(p) return p:GetX() .. "," .. p:GetY(); end
local function Place(owner, unitType, plot)
	local u = UnitManager.InitUnit(owner, unitType, plot:GetX(), plot:GetY());
	return u ~= nil and (unitType .. " at " .. XY(plot)) or ("FAILED to place " .. unitType .. " at " .. XY(plot));
end

-- True stealth (DevCE_StealthTest: Scouts truly stealthed, Warriors detect on adjacent tiles; zone of control ignored while hidden).
function AT.SetupStealth()
	local me, barb = AT.Me(), AT.Barbarian();
	if barb == nil then print("no barbarian player"); return; end
	local center, free = SetupSpot(4, 8, 6);
	if center == nil then print("no open flat area 4-8 tiles from the capital"); return; end
	local ring = AT.Neighbours(center);
	local far = {};   -- free tiles 2 away from the centre
	for _, n in ipairs(ring) do for _, m in ipairs(AT.Neighbours(n)) do
		if free(m) and Map.GetPlotDistance(m:GetX(), m:GetY(), center:GetX(), center:GetY()) == 2 then far[#far + 1] = m; end
	end end
	if #far < 3 then print("not enough room around " .. XY(center)); return; end
	print("[AutoTest] stealth set-up (barbarian Scout = truly stealthed enemy):");
	print("  " .. Place(barb, "UNIT_SCOUT", center) .. "   <- should NOT be shown");
	print("  ours: " .. Place(me, "UNIT_WARRIOR", far[1]) .. " (detector), " .. Place(me, "UNIT_SPEARMAN", far[2]) .. ", " .. Place(me, "UNIT_SLINGER", far[3]));
	print("  1. The tile " .. XY(center) .. " looks empty, even with our units 2 tiles away.");
	print("  2. Walk the Warrior next to it: the Scout appears. Walk it away again: the Scout disappears.");
	print("  3. With the Warrior next to it, shoot the Scout with the Slinger: it is seen for the fight; after the Warrior leaves it hides again.");
	print("  4. With the Warrior away, walk the Spearman onto " .. XY(center) .. ": it moves in and the Scout is pushed to a free tile nearby.");
	print("  5. Zone of control: our own Scout is truly stealthed for the barbarians. Place one with AT.SetupStealthZoc().");
end

-- Our hidden Scout walks past a barbarian Spearman (no detector): not held. A barbarian Warrior (detector) holds it.
function AT.SetupStealthZoc()
	local me, barb = AT.Me(), AT.Barbarian();
	local center, free = SetupSpot(4, 8, 6);
	if center == nil or barb == nil then print("no open flat area 4-8 tiles from the capital, or no barbarians"); return; end
	local path = {};   -- a straight line through the centre: start (2 away) -> next to the centre -> past it
	for dir = 0, 5 do
		local a = Map.GetAdjacentPlot(center:GetX(), center:GetY(), dir);
		local s = a and Map.GetAdjacentPlot(a:GetX(), a:GetY(), dir);
		local b = Map.GetAdjacentPlot(center:GetX(), center:GetY(), (dir + 1) % 6);
		if a and s and b and free(a) and free(s) and free(b) then path = { s, a, b }; break; end
	end
	if #path == 0 then print("no room around " .. XY(center)); return; end
	print("[AutoTest] zone of control set-up:");
	print("  barbarian " .. Place(barb, "UNIT_SPEARMAN", center) .. " (cannot see our stealthed Scout)");
	print("  ours: " .. Place(me, "UNIT_SCOUT", path[1]));
	print("  1. Move the Scout to " .. XY(path[2]) .. " (next to the Spearman), then on to " .. XY(path[3]) .. " in the same turn: it is not stopped.");
	print("  2. Revealed case: next turn place a barbarian Warrior (a detector) next to the Scout from the console with");
	print("     UnitManager.InitUnit(" .. barb .. ", \"UNIT_WARRIOR\", x, y): the Scout is shown, and stepping away from it ends its move.");
	print("  3. A walled enemy city or encampment that has not detected the Scout does not hold it either (needs a war).");
end

-- Hidden nationality (DevCE_HiddenNationalityTest: our Warriors fight everyone like barbarians).
function AT.SetupHiddenNationality()
	local me, player = AT.Me(), AT.Player();
	local other, otherPlayer = AT.OtherMajor();
	if other == nil then print("no other major civilization"); return; end
	local dip = player:GetDiplomacy();
	if not dip:HasMet(other) then dip:SetHasMet(other); print("  (a first-meeting screen may open: close it)"); end
	if dip:IsAtWarWith(other) then dip:MakePeaceWith(other, true); end
	local center, free = SetupSpot(4, 8, 4);
	if center == nil then print("no open flat area 4-8 tiles from the capital"); return; end
	local spots = {};
	for _, n in ipairs(AT.Neighbours(center)) do if free(n) then spots[#spots + 1] = n; end end
	print("[AutoTest] hidden nationality set-up (at peace with player " .. other .. "):");
	print("  theirs: " .. Place(other, "UNIT_SPEARMAN", center));
	print("  ours: " .. Place(me, "UNIT_WARRIOR", spots[1]) .. " (hidden nationality), " .. Place(me, "UNIT_SPEARMAN", spots[2]) .. " (normal)");
	print("  1. Attack their Spearman with our Warrior: no declare-war prompt, the fight happens, and we are still at peace afterwards.");
	print("  2. Try the same with our Spearman: the declare-war prompt appears (cancel it).");
	print("  3. End the turn: their units may attack our Warrior like a barbarian, without a war.");
	print("  4. Garrison: move a Warrior into a city; the city's defence (tooltip) should not count it.");
end

Print("loaded: " .. #ORDER .. " tests (" .. AT.List() .. "). Run from FireTuner in this state: AT.Run()");
