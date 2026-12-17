-- LoggingTracker/Scripts/config.lua
-- Palworld UE4SS Lua Mod Configuration

return {
    -- Flush and aggregation interval in milliseconds (default: 1000ms)
    POLL_INTERVAL_MS = 1000,

    -- Periodic facility rescan interval in milliseconds (default: 60000ms; 0 disables)
    RESCAN_INTERVAL_MS = 60000,

    -- Output settings
    -- Metrics are pushed directly to the C++ dashboard DLL in memory (zero disk I/O).
    ENABLE_UE4SS_LOG = true,

    -- Log per-second production summary lines to UE4SS.log (false keeps disk I/O at zero during play)
    LOG_TICK_SUMMARY = false,

    -- Emit metric rows even when produced_delta is 0 (recommended for continuous time-series graphs)
    LOG_IDLE_TICKS = true,

    -- Optional pure-Lua UMG overlay HUD
    ENABLE_HUD_OVERLAY = false,

    -- Log newly discovered base-camp containers to UE4SS.log for SDK verification
    DEBUG_DISCOVERY = false,

    -- Skip logging non-base-camp world containers (ground pickups, treasure boxes) during discovery
    DEBUG_DISCOVERY_BASE_ONLY = true,

    -- Multiplayer replication sync via LoggingTrackerSync_P.pak (BP_LoggingTrackerSyncComp)
    ENABLE_MULTIPLAYER_SYNC = true,
    -- Set true only for single-player testing of BP_LoggingTrackerSyncComp attachment and serialization
    SYNC_TEST_IN_STANDALONE = false,

    -- Collect base-camp electricity generation and consumption from PalMapObjectGenerateEnergyModel
    -- (Visibility in HUD/Dashboard is controlled by Dashboard Settings -> Show Power Metrics, off by default)
    TRACK_POWER_GENERATION = true,

    -- Facility classification rules (evaluated in order)
    -- Tracks Palworld's "Logging & Mining", "Smelting", and "Milling & Crushing" categories.
    -- Note: PalMapObjectConvertItemModel stores both input ingredients and output products
    -- in the same PalMapObjectItemContainerModule, so match_by_recipe = true restricts
    -- tracking strictly to the active recipe's output item.
    FACILITY_RULES = {
        {
            category = "logging_mining",
            exact = {
                "LoggingSite",
                "LoggingSite2",
                "StonePit",
                "OreMiningSite",
                "OreMiningSite2",
                "CoalMiningSite",
                "SulfurMiningSite",
                "QuartzMiningSite",
                "HexoliteMiningSite",
                "OilExtractor",
            },
            patterns = {
                "logging",
                "lumber",
                "defore",
                "stonepit",
                "mining",
                "quarry",
                "extractor",
            },
            outer_classes = {
                "PalMapObjectProductItemModel",
                "PalMapObjectMultiProductModel",
            },
            exclude_patterns = {
                "chest",
                "box",
                "storage",
                "container",
            },
            -- Empty allowlist tracks all resources produced by logging/mining/extraction facilities
            allowed_items = {},
        },
        {
            category = "smelting",
            outer_classes = {
                "PalMapObjectConvertItemModel",
            },
            match_by_recipe = true,
            exclude_patterns = {
                "chest",
                "box",
                "storage",
                "container",
            },
            allowed_items = {
                "Charcoal",
                "CopperIngot",
                "IronIngot",
                "StealIngot",
                "Plastic",
                "SkyislandIngot",
                "StainlessSteel",
                "ManganeseIngot",
            },
        },
        {
            category = "milling_crushing",
            outer_classes = {
                "PalMapObjectConvertItemModel",
            },
            match_by_recipe = true,
            exclude_patterns = {
                "chest",
                "box",
                "storage",
                "container",
            },
            allowed_items = {
                "Flour",
                "Fiber",
                "Pal_crystal_S",
                "PalUpgradeStone",
                "PalUpgradeStone2",
                "PalUpgradeStone3",
                "PalUpgradeStone4",
            },
        },
    },
}
