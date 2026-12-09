-- Dev CE anarchy controls: prints player 0's anarchy state at the start of each of their turns.
-- From the console (gameplay context): Players[0]:GetCulture():SetInAnarchy(3)  /  :SetInAnarchy(0)  /  :IsInAnarchy()
local function Report(playerID)
	if playerID ~= 0 then return end
	local culture = Players[0]:GetCulture()
	if culture.IsInAnarchy == nil then print("[AnarchyTest] Dev CE anarchy methods are missing"); return end
	print(string.format("[AnarchyTest] turn %d: in anarchy %s, ends turn %d, government %d, no-anarchy property %s",
		Game.GetCurrentGameTurn(), tostring(culture:IsInAnarchy()), culture:GetAnarchyEndTurn(),
		culture.GetCurrentGovernment ~= nil and culture:GetCurrentGovernment() or -1,   -- UI-only method: -1 in gameplay scripts
		tostring(Players[0]:GetProperty("DEVCE_NO_ANARCHY"))))
end
GameEvents.PlayerTurnStarted.Add(Report)
