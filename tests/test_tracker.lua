-- LoggingTracker/tests/test_tracker.lua
-- Offline unit tests for Scripts/tracker.lua and Scripts/config.lua.
-- Run with: .\cpp\build\lua_cli.exe tests\test_tracker.lua

local Config = dofile("Scripts/config.lua")
local TrackerMod = dofile("Scripts/tracker.lua")
local SyncCodec = dofile("Scripts/sync_codec.lua")

local ConfigWithConverting = {
    LOG_IDLE_TICKS = Config.LOG_IDLE_TICKS,
    FACILITY_RULES = {
        Config.FACILITY_RULES[1],
        {
            category = "converting",
            exact = { "BlastFurnace", "BlastFurnace2", "Crusher", "FlourMill", "CookingPot" },
            patterns = { "furnace", "crusher", "mill", "cook" },
            outer_classes = { "PalMapObjectConvertItemModel" },
            exclude_patterns = { "chest", "box", "storage", "container" },
            allowed_items = {},
        },
    },
}

local passed = 0

local function AssertEq(actual, expected, msg)
    if actual ~= expected then
        error(string.format("FAIL [%s]: expected=%s, got=%s", msg, tostring(expected), tostring(actual)), 2)
    end
end

local function AssertNear(actual, expected, eps, msg)
    if math.abs(actual - expected) > eps then
        error(string.format("FAIL [%s]: expected~=%s, got=%s", msg, tostring(expected), tostring(actual)), 2)
    end
end

local function FindRow(rows, baseId, category, itemId)
    for _, r in ipairs(rows) do
        if r.base_camp_id == baseId and r.facility_category == category and r.item_id == itemId then
            return r
        end
    end
    return nil
end

local function RunTest(name, fn)
    fn()
    passed = passed + 1
    print("PASS: " .. name)
end

-- Test 1: Unified logging_mining category (positive delta only, transport withdrawal ignored)
RunTest("Logging & Mining positive delta with transport withdrawal", function()
    local t = TrackerMod.New(Config)
    local isNew, entry = t:Observe({
        key = "log_1",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "Wood",
        outerClass = "PalMapObjectProductItemModel",
        items = { Wood = 10 },
    }, true)
    AssertEq(isNew, true, "logging isNew")
    AssertEq(entry.category, "logging_mining", "logging_mining category")
    AssertEq(t:GetContainerState("log_1"), "tracked", "logging tracked")

    -- Produce +5, then transport Pal removes -8 (15 -> 7), then produce +3 (7 -> 10)
    t:ObserveItems("log_1", { Wood = 15 }, false)
    t:ObserveItems("log_1", { Wood = 7 }, false)
    t:ObserveItems("log_1", { Wood = 10 }, false)

    local rows = t:Flush(10.0)
    local row = FindRow(rows, "base_1", "logging_mining", "Wood")
    AssertEq(row ~= nil, true, "wood row exists")
    AssertEq(row.produced_delta, 8, "wood delta ignores negative withdrawal")
    AssertEq(row.produced_total, 8, "wood total")
    AssertEq(row.current_stock, 10, "wood current stock")
end)

-- Test 1b: Real UE4SS.log fixtures for all Palworld logging & mining facilities
RunTest("Real UE4SS.log fixtures for logging_mining (incl. Wood_Fine, RainbowCrystal, SkyIslandOre, CrudeOil, MultiProduct)", function()
    local t = TrackerMod.New(Config)
    local fixtures = {
        { key = "k_wood_fine", productItemId = "Wood_Fine", items = { Wood_Fine = 7 }, nextItems = { Wood_Fine = 9 } },
        { key = "k_rainbow", productItemId = "RainbowCrystal", items = { RainbowCrystal = 11 }, nextItems = { RainbowCrystal = 13 } },
        { key = "k_sky", productItemId = "SkyIslandOre", items = { SkyIslandOre = 6 }, nextItems = { SkyIslandOre = 8 } },
        { key = "k_oil", productItemId = "CrudeOil", items = { CrudeOil = 3 }, nextItems = { CrudeOil = 5 } },
    }

    for _, f in ipairs(fixtures) do
        local _, entry = t:Observe({
            key = f.key,
            mapObjectId = "",
            baseCampId = "base_real",
            productItemId = f.productItemId,
            outerClass = "PalMapObjectProductItemModel",
            items = f.items,
        }, true)
        AssertEq(entry.category, "logging_mining", f.productItemId .. " category")
        AssertEq(t:GetContainerState(f.key), "tracked", f.productItemId .. " tracked")
        t:ObserveItems(f.key, f.nextItems, false)
    end

    -- MultiProductModel starts empty -> pending_classification -> promotes on first outputs
    local _, mpEntry = t:Observe({
        key = "k_multi",
        mapObjectId = "",
        baseCampId = "base_real",
        productItemId = "",
        outerClass = "PalMapObjectMultiProductModel",
        items = {},
    }, true)
    AssertEq(mpEntry.category, "ignored", "empty MultiProductModel starts ignored")
    AssertEq(t:GetContainerState("k_multi"), "pending_classification", "MultiProductModel pending")

    local _, mpPromoted = t:Observe({
        key = "k_multi",
        mapObjectId = "",
        baseCampId = "base_real",
        productItemId = "",
        outerClass = "PalMapObjectMultiProductModel",
        items = { PaldiumFragment = 2, Stone = 4 },
    }, false)
    AssertEq(mpPromoted.category, "logging_mining", "MultiProductModel promoted to logging_mining")

    local rows = t:Flush(1.0)
    for _, f in ipairs(fixtures) do
        local row = FindRow(rows, "base_real", "logging_mining", f.productItemId)
        AssertEq(row ~= nil, true, f.productItemId .. " row exists")
        AssertEq(row.produced_delta, 2, f.productItemId .. " delta")
    end
    local mpRow1 = FindRow(rows, "base_real", "logging_mining", "PaldiumFragment")
    local mpRow2 = FindRow(rows, "base_real", "logging_mining", "Stone")
    AssertEq(mpRow1 ~= nil and mpRow1.produced_delta == 2, true, "MultiProduct PaldiumFragment delta")
    AssertEq(mpRow2 ~= nil and mpRow2.produced_delta == 4, true, "MultiProduct Stone delta")
end)

-- Test 2: Default config ignores untracked ConvertItemModel recipes (e.g. Bio_Coolant)
RunTest("Default config ignores untracked ConvertItemModel recipes", function()
    local t = TrackerMod.New(Config)
    local _, entry = t:Observe({
        key = "conv_default_ignored",
        mapObjectId = "PalMapObjectConvertItemModel",
        baseCampId = "base_1",
        productItemId = "",
        recipeId = "Bio_Coolant",
        outerClass = "PalMapObjectConvertItemModel",
        items = { Bio_Coolant = 21 },
    }, true)
    AssertEq(entry.category, "ignored", "untracked ConvertItemModel recipe stays ignored")
    AssertEq(t:GetContainerState("conv_default_ignored"), "pending_classification", "state is pending_classification")
    AssertEq(#t:Flush(1.0), 0, "no rows emitted for untracked ConvertItemModel recipe")
end)

-- Test 2a: Real UE4SS.log fixtures for smelting & milling_crushing (ignores input ingredients in same container)
RunTest("Smelting and Milling/Crushing track only active recipe output (ignoring inputs)", function()
    local t = TrackerMod.New(Config)

    -- 1) Empty furnace at initial scan -> StealIngot queued (deposits CopperOre, Quartz, Pal_crystal_S as INPUTS!)
    local _, fEntry = t:Observe({
        key = "furnace_steal",
        mapObjectId = "",
        baseCampId = "base_real",
        productItemId = "",
        recipeId = "",
        outerClass = "PalMapObjectConvertItemModel",
        items = {},
    }, true)
    AssertEq(fEntry.category, "ignored", "empty furnace starts ignored")
    AssertEq(t:GetContainerState("furnace_steal"), "pending_classification", "empty furnace pending")

    -- Queue StealIngot: inputs deposited (note Pal_crystal_S is an allowed milling_crushing output, MUST NOT be counted!)
    local _, fPromoted = t:Observe({
        key = "furnace_steal",
        mapObjectId = "",
        baseCampId = "base_real",
        productItemId = "",
        recipeId = "StealIngot",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperOre = 1684, Quartz = 421, Pal_crystal_S = 842 },
    }, false)
    AssertEq(fPromoted.category, "smelting", "promoted to smelting")
    AssertEq(t:NeedsRecipeCheck("furnace_steal"), true, "smelting needs recipe check")

    -- Craft 2 StealIngot while inputs decrease
    t:ObserveItems("furnace_steal", { CopperOre = 1680, Quartz = 420, Pal_crystal_S = 840, StealIngot = 1 }, false, "StealIngot")
    t:ObserveItems("furnace_steal", { CopperOre = 1676, Quartz = 419, Pal_crystal_S = 838, StealIngot = 2 }, false, "StealIngot")

    -- 2) Crusher making Fiber (+2 per craft) and then collected (recipeId="")
    t:Observe({
        key = "crusher_fiber",
        mapObjectId = "",
        baseCampId = "base_real",
        recipeId = "Fiber",
        outerClass = "PalMapObjectConvertItemModel",
        items = { Wood = 933 },
    }, false)
    t:ObserveItems("crusher_fiber", { Fiber = 2, Wood = 932 }, false, "Fiber")
    t:ObserveItems("crusher_fiber", { Fiber = 4, Wood = 931 }, false, "Fiber")
    t:ObserveItems("crusher_fiber", {}, false, "")

    -- 3) Alternate recipe suffix (Pal_crystal_S_2 -> Pal_crystal_S) in milling_crushing
    t:Observe({
        key = "crusher_pal",
        mapObjectId = "",
        baseCampId = "base_real",
        recipeId = "Pal_crystal_S_2",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperOre = 100 },
    }, false)
    t:ObserveItems("crusher_pal", { CopperOre = 95, Pal_crystal_S = 3 }, false, "Pal_crystal_S_2")

    local rows = t:Flush(1.0)
    local steal = FindRow(rows, "base_real", "smelting", "StealIngot")
    local falsePal = FindRow(rows, "base_real", "smelting", "Pal_crystal_S")
    local fiber = FindRow(rows, "base_real", "milling_crushing", "Fiber")
    local pal = FindRow(rows, "base_real", "milling_crushing", "Pal_crystal_S")

    AssertEq(steal ~= nil and steal.produced_delta == 2 and steal.current_stock == 2, true, "StealIngot delta=2 stock=2")
    AssertEq(falsePal == nil, true, "Pal_crystal_S input in furnace MUST NOT produce a smelting row")
    AssertEq(fiber ~= nil and fiber.produced_delta == 4 and fiber.current_stock == 0, true, "Fiber delta=4 stock=0 after pickup")
    AssertEq(pal ~= nil and pal.produced_delta == 3 and pal.current_stock == 3, true, "Pal_crystal_S_2 resolved to Pal_crystal_S delta=3")
end)

-- Test 2b: Empty ConvertItemModel without mapObjectId -> pending_classification -> promoted on first output
RunTest("Empty ConvertItemModel promotes on first output without losing first item", function()
    local t = TrackerMod.New(ConfigWithConverting)
    local isNew, entry = t:Observe({
        key = "conv_empty_1",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "",
        recipeId = "",
        outerClass = "PalMapObjectConvertItemModel",
        items = {},
    }, true)
    AssertEq(isNew, true, "empty convert isNew")
    AssertEq(entry.category, "ignored", "empty unnamed convert starts ignored")
    AssertEq(t:GetContainerState("conv_empty_1"), "pending_classification", "state is pending_classification")

    -- First crafted ingot appears in container
    local isNew2, entry2 = t:Observe({
        key = "conv_empty_1",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "",
        recipeId = "CopperIngot",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperIngot = 1 },
    }, false)
    AssertEq(isNew2, false, "promoted entry is not new")
    AssertEq(entry2.category, "converting", "promoted to converting")
    AssertEq(t:GetContainerState("conv_empty_1"), "tracked", "state is now tracked")

    local rows = t:Flush(1.0)
    local row = FindRow(rows, "base_1", "converting", "CopperIngot")
    AssertEq(row ~= nil, true, "ingot row exists")
    AssertEq(row.produced_delta, 1, "first produced ingot is counted")
    AssertEq(row.produced_total, 1, "first produced ingot total")
    AssertEq(row.current_stock, 1, "first produced ingot stock")
end)

-- Test 3: Named ConvertItemModel (e.g. BlastFurnace, Crusher, FlourMill, CookingPot) tracks immediately even when empty
RunTest("Named ConvertItemModel facilities track immediately when empty", function()
    local t = TrackerMod.New(ConfigWithConverting)
    local facilities = {
        { key = "f1", mapObjectId = "BlastFurnace", item = "CopperIngot" },
        { key = "f2", mapObjectId = "Crusher", item = "PalFluid" },
        { key = "f3", mapObjectId = "FlourMill", item = "Flour" },
        { key = "f4", mapObjectId = "CookingPot", item = "Baked_Berries" },
    }

    for _, f in ipairs(facilities) do
        local _, entry = t:Observe({
            key = f.key,
            mapObjectId = f.mapObjectId,
            baseCampId = "base_1",
            productItemId = "",
            recipeId = "",
            outerClass = "PalMapObjectConvertItemModel",
            items = {},
        }, true)
        AssertEq(entry.category, "converting", f.mapObjectId .. " category")
        AssertEq(t:GetContainerState(f.key), "tracked", f.mapObjectId .. " tracked immediately")

        -- Fast-path ObserveItems when output is produced
        t:ObserveItems(f.key, { [f.item] = 3 }, false)
    end

    local rows = t:Flush(1.0)
    for _, f in ipairs(facilities) do
        local row = FindRow(rows, "base_1", "converting", f.item)
        AssertEq(row ~= nil, true, f.item .. " row exists")
        AssertEq(row.produced_delta, 3, f.item .. " delta")
        AssertEq(row.current_stock, 3, f.item .. " stock")
    end
end)

-- Test 4: Recipe switch on the same ConvertItemModel container tracks multiple items independently
RunTest("Recipe switch on same ConvertItemModel tracks multiple items", function()
    local t = TrackerMod.New(ConfigWithConverting)
    t:Observe({
        key = "furnace_1",
        mapObjectId = "BlastFurnace2",
        baseCampId = "base_1",
        outerClass = "PalMapObjectConvertItemModel",
        items = {},
    }, true)

    -- Craft 4 CopperIngot, collect all 4, then switch recipe and craft 2 IronIngot
    t:ObserveItems("furnace_1", { CopperIngot = 2 }, false)
    t:ObserveItems("furnace_1", { CopperIngot = 4 }, false)
    t:ObserveItems("furnace_1", {}, false)
    t:ObserveItems("furnace_1", { IronIngot = 2 }, false)

    local rows = t:Flush(2.0)
    local copper = FindRow(rows, "base_1", "converting", "CopperIngot")
    local iron = FindRow(rows, "base_1", "converting", "IronIngot")
    AssertEq(copper ~= nil, true, "copper row exists")
    AssertEq(iron ~= nil, true, "iron row exists")
    AssertEq(copper.produced_delta, 4, "copper delta")
    AssertEq(copper.current_stock, 0, "copper stock after pickup")
    AssertEq(iron.produced_delta, 2, "iron delta")
    AssertEq(iron.current_stock, 2, "iron stock")
end)

-- Test 5: Chests, feed boxes, and world drops remain ignored
RunTest("Non-production containers stay ignored", function()
    local t = TrackerMod.New(Config)
    local nonProd = {
        { key = "c1", mapObjectId = "ItemChest", outerClass = "PalMapObjectItemChestModel", items = { Wood = 500, CopperIngot = 20 } },
        { key = "c2", mapObjectId = "PalFoodBox", outerClass = "PalMapObjectPalFoodBoxModel", items = { Baked_Berries = 100 } },
        { key = "c3", mapObjectId = "PalMapObjectDropItemModel", outerClass = "PalMapObjectDropItemModel", items = { Stone = 5 } },
    }

    for _, np in ipairs(nonProd) do
        local _, entry = t:Observe({
            key = np.key,
            mapObjectId = np.mapObjectId,
            baseCampId = "base_1",
            outerClass = np.outerClass,
            items = np.items,
        }, true)
        AssertEq(entry.category, "ignored", np.mapObjectId .. " ignored")
        AssertEq(t:GetContainerState(np.key), "ignored", np.mapObjectId .. " state ignored")
    end

    local rows = t:Flush(1.0)
    AssertEq(#rows, 0, "no rows emitted for ignored containers")
end)

-- Test 6: Multi-base aggregation and rate_per_sec calculation
RunTest("Multi-base aggregation and dt rate calculation", function()
    local t = TrackerMod.New(ConfigWithConverting)
    t:Observe({
        key = "b1_f1",
        mapObjectId = "BlastFurnace",
        baseCampId = "base_A",
        outerClass = "PalMapObjectConvertItemModel",
        items = {},
    }, true)
    t:Observe({
        key = "b1_f2",
        mapObjectId = "BlastFurnace",
        baseCampId = "base_A",
        outerClass = "PalMapObjectConvertItemModel",
        items = {},
    }, true)
    t:Observe({
        key = "b2_f1",
        mapObjectId = "BlastFurnace",
        baseCampId = "base_B",
        outerClass = "PalMapObjectConvertItemModel",
        items = {},
    }, true)

    -- First flush establishes lastFlushSec = 10.0
    t:Flush(10.0)

    t:ObserveItems("b1_f1", { CopperIngot = 3 }, false)
    t:ObserveItems("b1_f2", { CopperIngot = 2 }, false)
    t:ObserveItems("b2_f1", { CopperIngot = 10 }, false)

    -- Second flush at 12.0 => dt = 2.0s
    local rows = t:Flush(12.0)
    local rowA = FindRow(rows, "base_A", "converting", "CopperIngot")
    local rowB = FindRow(rows, "base_B", "converting", "CopperIngot")
    AssertEq(rowA.produced_delta, 5, "base_A aggregated delta from 2 furnaces")
    AssertNear(rowA.rate_per_sec, 2.5, 1e-6, "base_A rate_per_sec")
    AssertEq(rowB.produced_delta, 10, "base_B delta")
    AssertNear(rowB.rate_per_sec, 5.0, 1e-6, "base_B rate_per_sec")
end)

-- Test 7: PruneMissing removes dismantled facilities while preserving active ones
RunTest("PruneMissing removes dismantled facilities and preserves active state", function()
    local t = TrackerMod.New(Config)
    t:Observe({
        key = "oil_1",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "CrudeOil",
        outerClass = "PalMapObjectProductItemModel",
        items = { CrudeOil = 10 },
    }, true)
    t:Observe({
        key = "oil_2",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "CrudeOil",
        outerClass = "PalMapObjectProductItemModel",
        items = { CrudeOil = 5 },
    }, true)
    t:Observe({
        key = "chest_1",
        mapObjectId = "ItemChest",
        baseCampId = "base_1",
        outerClass = "PalMapObjectItemChestModel",
        items = { Wood = 100 },
    }, true)

    t:ObserveItems("oil_1", { CrudeOil = 12 }, false)

    -- Simulate periodic rescan where oil_2 and chest_1 were dismantled
    local removedTracked = t:PruneMissing({ oil_1 = true })
    AssertEq(removedTracked, 1, "only 1 tracked facility removed (ignored chest not counted)")
    AssertEq(t:GetContainerState("oil_1"), "tracked", "oil_1 remains tracked")
    AssertEq(t:GetContainerState("oil_2"), "unknown", "oil_2 pruned")
    AssertEq(t:GetContainerState("chest_1"), "unknown", "chest_1 pruned")

    local rows = t:Flush(1.0)
    local oil = FindRow(rows, "base_1", "logging_mining", "CrudeOil")
    AssertEq(oil ~= nil, true, "oil row exists")
    AssertEq(oil.current_stock, 12, "stock excludes dismantled oil_2")
    AssertEq(oil.produced_total, 2, "oil_1 produced_total preserved")
end)

-- Test 11: Reset clears tracked containers and metrics cleanly across save switches
RunTest("Reset clears previous save state cleanly", function()
    local t = TrackerMod.New(Config)
    t:Observe({
        key = "save_a_coal",
        mapObjectId = "",
        baseCampId = "save_a_base",
        productItemId = "Coal",
        outerClass = "PalMapObjectProductItemModel",
        items = { Coal = 50 },
    }, true)
    t:ObserveItems("save_a_coal", { Coal = 55 }, false)
    AssertEq(#t:Flush(1.0), 1, "save A row emitted")

    t:Reset()
    AssertEq(t:GetContainerState("save_a_coal"), "unknown", "save A container cleared")
    AssertEq(#t:Flush(2.0), 0, "no stale rows after reset")

    t:Observe({
        key = "save_b_wood",
        mapObjectId = "",
        baseCampId = "save_b_base",
        productItemId = "Wood",
        outerClass = "PalMapObjectProductItemModel",
        items = { Wood = 1 },
    }, true)
    t:ObserveItems("save_b_wood", { Wood = 3 }, false)
    local rows = t:Flush(3.0)
    AssertEq(#rows, 1, "only save B row emitted")
    AssertEq(rows[1].base_camp_id, "save_b_base", "save B base id")
    AssertEq(rows[1].item_id, "Wood", "save B item")
    AssertEq(rows[1].produced_total, 2, "save B total")
end)

-- Test 12: SyncCodec round-trip encode/decode with guild IDs
RunTest("SyncCodec encode and decode round-trip", function()
    local rows = {
        {
            base_camp_id = "100_200_300_400",
            facility_category = "logging_mining",
            map_object_id = "PalMapObjectProductItemModel:Wood",
            item_id = "Wood",
            current_stock = 123,
            produced_delta = 5,
            produced_total = 45,
            rate_per_sec = 2.5,
        },
        {
            base_camp_id = "500_600_700_800",
            facility_category = "smelting",
            map_object_id = "PalMapObjectConvertItemModel",
            item_id = "CopperIngot",
            current_stock = 88,
            produced_delta = 0,
            produced_total = 12,
            rate_per_sec = 0.0,
        },
    }
    local groupMap = {
        ["100_200_300_400"] = "guild_alpha",
        ["500_600_700_800"] = "guild_beta",
    }

    local payload = SyncCodec.Encode(42, rows, groupMap)
    local seq, decoded = SyncCodec.Decode(payload)
    AssertEq(seq, 42, "decoded seq")
    AssertEq(#decoded, 2, "decoded row count")
    AssertEq(decoded[1].base_camp_id, "100_200_300_400", "row1 base")
    AssertEq(decoded[1].group_id, "guild_alpha", "row1 guild")
    AssertEq(decoded[1].item_id, "Wood", "row1 item")
    AssertEq(decoded[1].current_stock, 123, "row1 stock")
    AssertEq(decoded[1].produced_delta, 5, "row1 delta")
    AssertEq(decoded[1].produced_total, 45, "row1 total")
    AssertNear(decoded[1].rate_per_sec, 2.5, 0.001, "row1 rate")
    AssertEq(decoded[2].group_id, "guild_beta", "row2 guild")
    AssertEq(decoded[2].facility_category, "smelting", "row2 category")
end)

-- Test 13: SyncCodec empty snapshot, sanitization, and invalid payload rejection
RunTest("SyncCodec empty snapshot and invalid payload handling", function()
    local emptyPayload = SyncCodec.Encode(7, {}, {})
    local seq, decoded = SyncCodec.Decode(emptyPayload)
    AssertEq(seq, 7, "empty snapshot seq")
    AssertEq(#decoded, 0, "empty snapshot rows")

    local badSeq, badRows = SyncCodec.Decode("v99\n1\n")
    AssertEq(badSeq, nil, "wrong version rejected")
    AssertEq(badRows, nil, "wrong version rows nil")

    local nilSeq = SyncCodec.Decode("")
    AssertEq(nilSeq, nil, "empty string rejected")

    local dirtyPayload = SyncCodec.Encode(8, {
        {
            base_camp_id = "b|1",
            group_id = "g\n1",
            facility_category = "logging_mining",
            map_object_id = "Obj",
            item_id = "Stone",
            current_stock = 10,
            produced_delta = 1,
            produced_total = 2,
            rate_per_sec = 1.0,
        },
    })
    local dSeq, dRows = SyncCodec.Decode(dirtyPayload)
    AssertEq(dSeq, 8, "sanitized seq")
    AssertEq(#dRows, 1, "sanitized row count")
    AssertEq(dRows[1].base_camp_id, "b_1", "pipe sanitized")
    AssertEq(dRows[1].group_id, "g_1", "newline sanitized")
end)

-- Test 14: SyncCodec guild filtering (strict match + fail-open when unknown)
RunTest("SyncCodec guild filtering and fail-open behavior", function()
    local rows = {
        { base_camp_id = "b1", group_id = "guild_alpha", item_id = "Wood" },
        { base_camp_id = "b2", group_id = "guild_beta", item_id = "Stone" },
        { base_camp_id = "b3", group_id = "", item_id = "Coal" },
    }

    local alphaRows = SyncCodec.FilterRowsByGroup(rows, "guild_alpha")
    AssertEq(#alphaRows, 2, "alpha keeps own guild + unknown guild row")
    AssertEq(alphaRows[1].item_id, "Wood", "alpha row1")
    AssertEq(alphaRows[2].item_id, "Coal", "alpha keeps empty-group row")

    local allRows = SyncCodec.FilterRowsByGroup(rows, "")
    AssertEq(#allRows, 3, "empty local group keeps all rows (fail-open)")
end)

-- Test 15: Promoting an idle facility with pre-existing stock does not spike produced_delta
RunTest("Idle facility promotion with pre-existing stock does not count stock as production", function()
    local t = TrackerMod.New(Config)
    local _, entry = t:Observe({
        key = "furnace_preexisting",
        mapObjectId = "",
        baseCampId = "base_1",
        recipeId = "",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperIngot = 50 },
    }, true)
    AssertEq(entry.category, "ignored", "idle furnace starts ignored")
    AssertEq(t:GetContainerState("furnace_preexisting"), "pending_classification", "idle furnace pending")

    -- Player assigns CopperIngot recipe while 50 ingots are already sitting in the furnace
    local _, promoted = t:Observe({
        key = "furnace_preexisting",
        mapObjectId = "",
        baseCampId = "base_1",
        recipeId = "CopperIngot",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperIngot = 50, CopperOre = 100 },
    }, false)
    AssertEq(promoted.category, "smelting", "promoted to smelting")

    local rows1 = t:Flush(1.0)
    local r1 = FindRow(rows1, "base_1", "smelting", "CopperIngot")
    AssertEq(r1 ~= nil, true, "row exists after promotion")
    AssertEq(r1.produced_delta, 0, "pre-existing 50 ingots MUST NOT count as production")
    AssertEq(r1.current_stock, 50, "stock recorded as 50")

    -- Now 2 new ingots are actually produced (50 -> 52)
    t:ObserveItems("furnace_preexisting", { CopperIngot = 52, CopperOre = 96 }, false, "CopperIngot")
    local rows2 = t:Flush(2.0)
    local r2 = FindRow(rows2, "base_1", "smelting", "CopperIngot")
    AssertEq(r2.produced_delta, 2, "only newly produced +2 counted")
    AssertEq(r2.produced_total, 2, "total is 2")
end)

-- Test 16: Switching recipes does not count pre-existing stock of the new recipe output
RunTest("Recipe switch does not count pre-existing output stock as production", function()
    local t = TrackerMod.New(Config)
    t:Observe({
        key = "furnace_switch",
        mapObjectId = "",
        baseCampId = "base_1",
        recipeId = "CopperIngot",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperIngot = 10, IronIngot = 40 },
    }, true)

    -- Produce 1 CopperIngot while 40 IronIngot sit untouched in the same container
    t:ObserveItems("furnace_switch", { CopperIngot = 11, IronIngot = 40 }, false, "CopperIngot")
    -- Switch recipe to IronIngot; the pre-existing 40 IronIngot must NOT be counted as produced
    t:ObserveItems("furnace_switch", { CopperIngot = 11, IronIngot = 40 }, false, "IronIngot")
    -- Produce 3 new IronIngot (40 -> 43)
    t:ObserveItems("furnace_switch", { CopperIngot = 11, IronIngot = 43 }, false, "IronIngot")

    local rows = t:Flush(1.0)
    local copper = FindRow(rows, "base_1", "smelting", "CopperIngot")
    local iron = FindRow(rows, "base_1", "smelting", "IronIngot")
    AssertEq(copper ~= nil and copper.produced_delta == 1, true, "CopperIngot delta=1")
    AssertEq(iron ~= nil and iron.produced_delta == 3, true, "IronIngot delta=3 (pre-existing 40 ignored)")
    AssertEq(iron.current_stock, 43, "IronIngot stock=43")
end)

-- Test 17: NeedsBaseCampResolution allows resolving "world" to real baseCampId on rescan
RunTest("NeedsBaseCampResolution resolves world baseCampId on rescan", function()
    local t = TrackerMod.New(Config)
    t:Observe({
        key = "wood_world",
        mapObjectId = "",
        baseCampId = "world",
        productItemId = "Wood",
        outerClass = "PalMapObjectProductItemModel",
        items = { Wood = 5 },
    }, true)
    AssertEq(t:NeedsBaseCampResolution("wood_world"), true, "needs resolution while world")

    t:Observe({
        key = "wood_world",
        mapObjectId = "",
        baseCampId = "base_resolved",
        productItemId = "Wood",
        outerClass = "PalMapObjectProductItemModel",
        items = { Wood = 5 },
    }, true)
    AssertEq(t:NeedsBaseCampResolution("wood_world"), false, "no longer needs resolution after baseCampId set")

    local rows = t:Flush(1.0)
    local row = FindRow(rows, "base_resolved", "logging_mining", "Wood")
    AssertEq(row ~= nil, true, "row emitted under resolved baseCampId")
end)

-- Test 18: SyncCodec.ReconcileRows recovers missed production deltas from produced_total
RunTest("SyncCodec.ReconcileRows recovers missed tick deltas and handles host reset", function()
    local prevTotals = {}
    local tick1 = {
        { base_camp_id = "b1", facility_category = "logging_mining", map_object_id = "Log", item_id = "Wood", produced_delta = 2, produced_total = 10, rate_per_sec = 2.0 },
    }
    SyncCodec.ReconcileRows(tick1, prevTotals)
    AssertEq(tick1[1].produced_delta, 2, "first tick keeps host delta")
    AssertNear(tick1[1].rate_per_sec, 2.0, 1e-6, "first tick keeps host rate")

    -- Simulate missed tick (+3) followed by tick (+2) over 2.0s: total jumped 10 -> 15 while packet delta is only 2
    local tick3 = {
        { base_camp_id = "b1", facility_category = "logging_mining", map_object_id = "Log", item_id = "Wood", produced_delta = 2, produced_total = 15, rate_per_sec = 2.0 },
    }
    SyncCodec.ReconcileRows(tick3, prevTotals, 2.0)
    AssertEq(tick3[1].produced_delta, 5, "missed +3 recovered via total diff (15 - 10 = 5)")
    AssertNear(tick3[1].rate_per_sec, 2.5, 1e-6, "rate_per_sec divided by elapsedSec (5 / 2.0 = 2.5)")

    -- Simulate host reset where total drops back to 1
    local afterReset = {
        { base_camp_id = "b1", facility_category = "logging_mining", map_object_id = "Log", item_id = "Wood", produced_delta = 1, produced_total = 1, rate_per_sec = 1.0 },
    }
    SyncCodec.ReconcileRows(afterReset, prevTotals, 1.0)
    AssertEq(afterReset[1].produced_delta, 1, "host reset keeps packet delta without negative diff")
end)

-- Test 19: PruneMissing archives cumulative totals so dismantling one duplicate facility does not drop produced_total
RunTest("PruneMissing preserves archived cumulative totals and HasTrackedFacilities", function()
    local t = TrackerMod.New(Config)
    AssertEq(t:HasTrackedFacilities(), false, "no tracked facilities initially")

    t:Observe({
        key = "log_a",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "Wood",
        outerClass = "PalMapObjectProductItemModel",
        items = { Wood = 0 },
    }, true)
    t:Observe({
        key = "log_b",
        mapObjectId = "",
        baseCampId = "base_1",
        productItemId = "Wood",
        outerClass = "PalMapObjectProductItemModel",
        items = { Wood = 0 },
    }, true)
    AssertEq(t:HasTrackedFacilities(), true, "has tracked facilities")

    t:ObserveItems("log_a", { Wood = 10 }, false)
    t:ObserveItems("log_b", { Wood = 20 }, false)
    local r1 = FindRow(t:Flush(1.0), "base_1", "logging_mining", "Wood")
    AssertEq(r1.produced_total, 30, "combined total before dismantle")

    -- Dismantle log_b; log_a stays active and produces +5 more
    t:PruneMissing({ log_a = true })
    t:ObserveItems("log_a", { Wood = 15 }, false)
    local r2 = FindRow(t:Flush(2.0), "base_1", "logging_mining", "Wood")
    AssertEq(r2.produced_total, 35, "total preserves archived 20 from dismantled log_b (15 + 20 = 35)")

    -- Dismantle remaining log_a
    t:PruneMissing({})
    AssertEq(t:HasTrackedFacilities(), false, "no tracked facilities after all dismantled")
    AssertEq(#t:Flush(3.0), 0, "no ghost rows emitted when all facilities dismantled")
end)

-- Test 20: Final crafted item is captured even if CurrentRecipeId clears right before OnUpdateContents
RunTest("ConvertItemModel captures final crafted item when recipeId clears first", function()
    local t = TrackerMod.New(Config)
    t:Observe({
        key = "furnace_last",
        mapObjectId = "",
        baseCampId = "base_1",
        recipeId = "CopperIngot",
        outerClass = "PalMapObjectConvertItemModel",
        items = { CopperOre = 4 },
    }, true)

    -- Craft 1st ingot while recipeId is active
    t:ObserveItems("furnace_last", { CopperOre = 2, CopperIngot = 1 }, false, "CopperIngot")
    -- Final 2nd ingot finishes, but CurrentRecipeId cleared to "" before OnUpdateContents
    t:ObserveItems("furnace_last", { CopperIngot = 2 }, false, "")
    -- Subsequent manual deposit while idle (recipeId still "") must NOT be counted
    t:ObserveItems("furnace_last", { CopperIngot = 10 }, false, "")

    local rows = t:Flush(1.0)
    local row = FindRow(rows, "base_1", "smelting", "CopperIngot")
    AssertEq(row ~= nil, true, "CopperIngot row exists")
    AssertEq(row.produced_delta, 2, "both 1st and final 2nd ingot counted, idle deposit ignored")
    AssertEq(row.produced_total, 2, "total is 2")
    AssertEq(row.current_stock, 10, "stock synced to 10")
end)

-- Test 21: Power generator tracking (discharge jitter filter, gross generation = net + consume, dismantle archive)
RunTest("Power generator ObserveGenerators computes PowerGen and PowerUse accurately", function()
    local t = TrackerMod.New(Config)

    -- Baseline at t=10.0: stored=800000, consumeSpeed=3800/s
    t:ObserveGenerators({
        { key = "gen_1", baseCampId = "base_1", mapObjectId = "ElectricGenerator2", stored = 800000.0, maxStorage = 1000000.0, consumeSpeed = 3800.0 },
    }, 10.0)
    AssertEq(t:HasTrackedContainers(), false, "generator does not count as tracked container")
    AssertEq(t:HasTrackedFacilities(), true, "generator counts as tracked facility")

    local rows0 = t:Flush(10.0)
    local g0 = FindRow(rows0, "base_1", "power", "PowerGen")
    local u0 = FindRow(rows0, "base_1", "power", "PowerUse")
    AssertEq(g0 ~= nil and u0 ~= nil, true, "PowerGen and PowerUse rows emitted")
    AssertEq(g0.produced_delta, 0, "baseline PowerGen delta=0")
    AssertEq(g0.current_stock, 800000, "baseline PowerGen stock=stored energy")
    AssertEq(u0.produced_delta, 0, "baseline PowerUse delta=0")
    AssertEq(u0.current_stock, 3800, "baseline PowerUse stock=consume speed")

    -- Pure discharge over 2s (t=12.0): stored drops 800000 -> 792405 (small +5 float jitter must be ignored)
    t:ObserveGenerators({
        { key = "gen_1", baseCampId = "base_1", mapObjectId = "ElectricGenerator2", stored = 792405.0, maxStorage = 1000000.0, consumeSpeed = 3800.0 },
    }, 12.0)
    local rows1 = t:Flush(12.0)
    local g1 = FindRow(rows1, "base_1", "power", "PowerGen")
    local u1 = FindRow(rows1, "base_1", "power", "PowerUse")
    AssertEq(g1.produced_delta, 0, "pure discharge jitter filtered to PowerGen delta=0")
    AssertEq(u1.produced_delta, 7600, "PowerUse delta = 3800 * 2 = 7600")
    AssertEq(u1.produced_total, 7600, "PowerUse total = 7600")

    -- Active Pal charging over 2s (t=14.0): stored rises 792405 -> 892405 (+100000 net + 7600 consumed = 107600 gross)
    t:ObserveGenerators({
        { key = "gen_1", baseCampId = "base_1", mapObjectId = "ElectricGenerator2", stored = 892405.0, maxStorage = 1000000.0, consumeSpeed = 3800.0 },
    }, 14.0)
    local rows2 = t:Flush(14.0)
    local g2 = FindRow(rows2, "base_1", "power", "PowerGen")
    local u2 = FindRow(rows2, "base_1", "power", "PowerUse")
    AssertEq(g2.produced_delta, 107600, "PowerGen gross = net(100000) + consumed(7600)")
    AssertEq(g2.produced_total, 107600, "PowerGen total = 107600")
    AssertEq(g2.current_stock, 892405, "PowerGen stock updated")
    AssertEq(u2.produced_delta, 7600, "PowerUse delta = 7600")
    AssertEq(u2.produced_total, 15200, "PowerUse total = 15200")

    -- Empty-floor discharge clamping: stored drops from 1000 -> 0 with consumeSpeed=3800 over 1s must NOT report fake generation
    t:ObserveGenerators({
        { key = "gen_empty", baseCampId = "base_2", mapObjectId = "ElectricGenerator2", stored = 1000.0, maxStorage = 1000000.0, consumeSpeed = 3800.0 },
    }, 14.0)
    t:ObserveGenerators({
        { key = "gen_empty", baseCampId = "base_2", mapObjectId = "ElectricGenerator2", stored = 0.0, maxStorage = 1000000.0, consumeSpeed = 3800.0 },
    }, 15.0)
    local rows3 = t:Flush(15.0)
    local g3 = FindRow(rows3, "base_2", "power", "PowerGen")
    local u3 = FindRow(rows3, "base_2", "power", "PowerUse")
    AssertEq(g3.produced_delta, 0, "empty-floor discharge emits 0 fake PowerGen")
    AssertEq(u3.produced_delta, 1000, "empty-floor PowerUse clamped to remaining 1000")

    -- Dismantle generator -> removed cleanly
    t:ObserveGenerators({}, 16.0)
    AssertEq(t:HasTrackedFacilities(), false, "no tracked facilities after generator dismantled")
    AssertEq(#t:Flush(16.0), 0, "no power rows after dismantle")
end)

-- Test 22: PowerGen/PowerUse rows survive SyncCodec round-trip and guild filtering
RunTest("SyncCodec encodes, decodes, and guild-filters power rows", function()
    local rows = {
        { base_camp_id = "base_1", facility_category = "power", map_object_id = "PowerGrid", item_id = "PowerGen", current_stock = 821985, produced_delta = 54000, produced_total = 108000, rate_per_sec = 54000.0 },
        { base_camp_id = "base_1", facility_category = "power", map_object_id = "PowerGrid", item_id = "PowerUse", current_stock = 3800, produced_delta = 3800, produced_total = 7600, rate_per_sec = 3800.0 },
        { base_camp_id = "base_other", facility_category = "power", map_object_id = "PowerGrid", item_id = "PowerGen", current_stock = 500000, produced_delta = 10000, produced_total = 10000, rate_per_sec = 10000.0 },
    }
    local payload = SyncCodec.Encode(42, rows, { base_1 = "guild_a", base_other = "guild_b" })
    local seq, decoded = SyncCodec.Decode(payload)
    AssertEq(seq, 42, "decoded seq=42")
    AssertEq(#decoded, 3, "3 power rows decoded")

    local filtered = SyncCodec.FilterRowsByGroup(decoded, "guild_a")
    AssertEq(#filtered, 2, "only guild_a power rows kept")
    AssertEq(filtered[1].item_id, "PowerGen", "PowerGen preserved")
    AssertEq(filtered[1].current_stock, 821985, "PowerGen storage preserved")
    AssertEq(filtered[2].item_id, "PowerUse", "PowerUse preserved")
    AssertEq(filtered[2].current_stock, 3800, "PowerUse load preserved")
end)

print(string.format("All %d Lua tracker tests passed!", passed))
