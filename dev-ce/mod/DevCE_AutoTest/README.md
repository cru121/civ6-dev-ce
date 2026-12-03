# Dev CE AutoTest

Scripted in-game tests for the Dev CE features, run from FireTuner. **Throwaway games only**: the tests spawn units, found
cities, change properties, techs, diplomacy and city ownership.

## Setup

1. Build and install the Dev CE DLL as usual.
2. In Additional Content, enable **Dev CE AutoTest**. It depends on Dev CE, every feature mod and every feature test mod, so
   enabling it pulls in the whole mod list. Leave everything else off (the ChanceGreatPeople, Audio, Bank and DevCE_Test mods
   are not needed).
3. Start a new single-player game (any map, standard settings; the tests found the capital themselves). Close the start-up
   popups.
4. Start FireTuner, connect, and open the Lua console for the state **DevCE_AutoTest** (the gameplay script). The UI half,
   **DevCE_AutoTest_UI**, loads with the InGame context and only serves requests.

Do not attach FireTuner while the game is loading or in the main menu.

## Running

In the DevCE_AutoTest state:

| Command | Does |
|---|---|
| `AT.List()` | test names, in run order |
| `AT.Run()` | every test, in order |
| `AT.Run("CityRadius", "UnitStealth")` | some tests (a capital is founded first when there is none) |
| `AT.Status()` | what is running, and what it waits for |
| `AT.Report()` | summary of the last run (counts + every FAIL/SKIP) |
| `AT.Results("CityRadius")` | all lines of one test |
| `AT.ByEye = true` | also ask the checks that need a human (`AT.Ask`) |
| `AT.Ok()` / `AT.Fail("why")` | answer a by-eye check |
| `AT.Continue()` | resume a test stuck waiting for the game (should not be needed) |

Each check prints `[AutoTest] PASS|FAIL|SKIP|INFO <test>: <check>  (detail)` to the console and Lua.log.

Tests end turns themselves (as SHIFT+ENTER). A diplomacy screen or an AI proposal can swallow that: click it away and the
test carries on (the end turn is re-sent every few seconds).

## What it covers

Gates (buildings, techs, civics, and that the AI respects them), anarchy, barbarian peace (also in play: a barbarian next
to our unit attacks only at war), food to production, city radius, unit property requirements, great person assignment,
unit command actions, upgrade fallback, alternative upgrades and the upgrade rules (minimum level, building prerequisite,
build-disabled target), movement rules (terrain / feature reductions, no roads in enemy territory, road x reduction), true
stealth and zone of control, hidden nationality, local great people (gold and faith purchase), trade route yields and
collections (also removed when the route ends), city specialists (slots, focus, great person points), district citizens,
gold purchase, founder uniques (units, buildings and districts) and keeping captured uniques (see below).

Not automated: the city garrison under hidden nationality (INFO only), the local great people AI.

## Founder uniques and captured uniques

Three tests take AI capitals (`CityManager.TransferCity`), so they need suitable opponents and a few turns of play first:

| Test | Checks | Needs |
|---|---|---|
| `FounderUniques` | a taken city with `DEVCE_BUILD_FOUNDER_UNIQUES` can build its founder's unique unit or building; not at 0; not in our capital | an AI with a unique land unit or a simple unique building |
| `FounderUniqueDistricts` | the same for the founder's unique district; once built it holds the generic district's buildings | an AI with a unique land district |
| `KeepCapturedUniques` | with the player property `DEVCE_KEEP_CAPTURED_UNIQUES` a taken city keeps its unique district and unique building (they would become ours otherwise), and the kept district holds the generic district's buildings | two AIs with unique items (control + keep); one gives the keep case only |

Unique land districts: Brazil, Germany, Greece, Kongo, Korea, Mali, Russia, Zulu. Unique buildings: America, Arabia,
Georgia, Hungary, Japan, Maori, Mongolia, Norway, Ottoman. A good set-up: **play France** (`DevCE_FounderUniquesTest` gives
France's cities the founder property) against, for example, Germany, Korea, Norway and Japan.

The unique items are placed with WorldBuilder (the owner gets the techs, the city population), so the AIs only need a capital.
Every taken capital is gone for the later tests; `AT.Run()` orders them so the others run first.

## Set-ups for checks by hand

Some behaviour is easier to judge on screen. These place units near the capital and print what to try (not part of
`AT.Run()`):

| Command | Sets up |
|---|---|
| `AT.SetupStealth()` | a truly stealthed barbarian Scout with our detector Warrior, a Spearman and a Slinger: hide / detect / fight / push-off |
| `AT.SetupStealthZoc()` | our stealthed Scout next to a barbarian Spearman: walk past it without being held |
| `AT.SetupHiddenNationality()` | at peace with another civilization: their Spearman next to our hidden-nationality Warrior and a normal Spearman |

`Sql/DevCE_AutoTest.sql` turns on every `CAPABILITY_DEVCE_*` switch and adds test-only gates keyed on `DEVCE_AT_*`
properties, which the tests set from Lua, so reversibility is tested too. It also gives the Skirmisher a Granary
prerequisite and defines a Knight build-disable modifier (UpgradeRules attaches it to the player for the rest of the game).
Some tests change the game for good: EnemyRoads reshapes two tiles near another capital, FounderUniques takes a capital.

## Writing a test

```lua
AT.Register("MyFeature", function()
	local city = AT.Capital();
	local old = AT.Prop(city, "MY_PROPERTY");          -- 0 when unset
	AT.Cleanup(function() city:SetProperty("MY_PROPERTY", old); end)
	city:SetProperty("MY_PROPERTY", 1);
	AT.Ticks(2);                                        -- let the game core publish
	AT.Equal("the thing happened", city:GetYield(YieldTypes.FOOD), 5);
end);
```

- Waits: `AT.Ticks(n)` (game core event batches), `AT.EndTurns(n)`, `AT.Ask(text)`. Only inside a test.
- Checks: `AT.Check`, `AT.Equal`, `AT.Near(check, got, want, eps)`, `AT.Skip`, `AT.Info`.
- Helpers: `AT.Spawn`, `AT.FindPlot`, `AT.Neighbours`, `AT.ClaimPlots`, `AT.SecondCity`, `AT.Barbarian`, `AT.OtherMajor`,
  `AT.Tech`, `AT.Civic`, `AT.SetResource` and others in `Scripts/DevCE_AutoTest.lua`.
- UI-only calls (city/unit operations and commands, target lists, end turn, map visibility) go through `AT.UI("Name", ...)`
  to `UI/DevCE_AutoTest_UI.lua`. Only numbers and strings cross between the two states; lists come back as `"a,b,c"`.
- A test can be re-registered from the FireTuner console (paste the `AT.Register(...)` block) without reloading the game.

Things that bite:
- `GetProperty` returns no value for a missing key: use `AT.Prop`.
- New units reach the UI cache only after the events publish (`AT.Spawn` waits 2 ticks).
- `WorldBuilder.CityManager():CreateBuilding` silently does nothing for a gated building: open its gates first.
- `PlayersVisibility:IsUnitVisible` does not follow true stealth; `AT.UI("MapVisibility", owner, unitID)` reports what the
  map draws (`"0"` hidden, `"2"` visible).
