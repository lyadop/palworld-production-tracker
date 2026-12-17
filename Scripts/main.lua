-- LoggingTracker/Scripts/main.lua
-- Palworld / UE4SS Lua Mod
-- Tracks production rates for Logging Sites and Mining Sites per base camp.

local function ResolveModDir()
    local info = debug.getinfo(1, "S")
    local src = (info and info.source or ""):gsub("^@", ""):gsub("\\", "/")
    local scriptsDir = src:gsub("[^/]+$", "")
    local modDir = scriptsDir:gsub("[Ss]cripts/$", "")
    if modDir == "" then
        return "Mods/LoggingTracker/"
    end
    return modDir
end

local MOD_DIR = ResolveModDir()
local SCRIPTS_DIR = MOD_DIR .. "Scripts/"

local Config = dofile(SCRIPTS_DIR .. "config.lua")
local PalApi = dofile(SCRIPTS_DIR .. "pal_api.lua")
local TrackerMod = dofile(SCRIPTS_DIR .. "tracker.lua")
local OutputMod = dofile(SCRIPTS_DIR .. "output.lua")
local SyncCodec = dofile(SCRIPTS_DIR .. "sync_codec.lua")

local tracker = TrackerMod.New(Config)
local output = OutputMod.New(Config, PalApi)

local contentHookRegistered = false
local restartHookRegistered = false
local initialScanDone = false
local initialScanReadySec = 0
local tickInFlight = false
local lastRescanSec = 0
local activeWorldKey = nil
local worldGeneration = 0
local pendingExports = {}

local networkRole = "unknown"
local syncSeq = 0
local lastAppliedSyncSeq = 0
local lastBroadcastHadRows = false
local authorityHadRows = false
local authorityHadContainers = false
local guestHadRows = false
local guestHadContainers = false
local guestPrevTotals = {}
local baseGroupMap = {}
local lastBaseGroupRefreshSec = -100
local cachedLocalGroupId = ""
local lastGroupRefreshSec = -100
local syncActorWarned = false
local nextSyncRetrySec = 0
local syncActorLogged = false
local syncPacketLogged = false
local lastSourceLabel = nil

local GROUP_REFRESH_INTERVAL_SEC = 5.0

-- Wall-clock guarded monotonic timer: preserves sub-second precision from os.clock() on Windows
-- while falling back to os.time() if os.clock() wraps (24.8-day 32-bit overflow) or runs as CPU time (Linux/Wine).
local clockInitWall = os.time()
local clockInitRaw = os.clock()
local clockAccumSec = 0.0

local function GetMonotonicSec()
    local nowWall = os.time()
    local nowRaw = os.clock()
    local dWall = nowWall - clockInitWall
    local dRaw = nowRaw - clockInitRaw
    local rawTrusted = false
    if dWall >= 1 then
        rawTrusted = (dRaw >= math.max(0, dWall - 1.05) and dRaw <= (dWall + 1.05))
    elseif dWall == 0 then
        rawTrusted = (dRaw >= 0 and dRaw <= 1.5)
    end
    if rawTrusted then
        clockAccumSec = clockAccumSec + dRaw
        clockInitWall = nowWall
        clockInitRaw = nowRaw
    elseif dWall > 0 then
        clockAccumSec = clockAccumSec + dWall
        clockInitWall = nowWall
        clockInitRaw = nowRaw
    elseif dWall < 0 then
        clockInitWall = nowWall
        clockInitRaw = nowRaw
    else
        clockInitRaw = nowRaw
    end
    return clockAccumSec
end

local function ResetNativeBridge()
    if type(LoggingTracker_Reset) ~= "function" then
        return false
    end
    pcall(LoggingTracker_Reset)
    return true
end

local function SetNativeSourceLabel(label)
    if label == lastSourceLabel then
        return
    end
    lastSourceLabel = label
    if type(LoggingTracker_SetSourceLabel) == "function" then
        pcall(LoggingTracker_SetSourceLabel, label)
    end
end

local function ShouldBroadcastSync()
    if Config.ENABLE_MULTIPLAYER_SYNC == false then
        return false
    end
    if networkRole == "listen_server" or networkRole == "dedicated_server" then
        return true
    end
    return networkRole == "standalone" and Config.SYNC_TEST_IN_STANDALONE == true
end

local function RefreshNetworkRole(controller)
    local detected = PalApi.GetNetworkRole(controller)
    if detected and detected ~= "unknown" and detected ~= networkRole then
        networkRole = detected
        output:Log("Network role detected: " .. networkRole)
    end
    return networkRole
end

local function RefreshLocalGroupId(force)
    local nowSec = GetMonotonicSec()
    if not force and cachedLocalGroupId ~= "" and (nowSec - lastGroupRefreshSec) < GROUP_REFRESH_INTERVAL_SEC then
        return cachedLocalGroupId, false
    end
    lastGroupRefreshSec = nowSec
    local prev = cachedLocalGroupId
    local fresh = PalApi.GetLocalPlayerGroupId()
    if fresh ~= "" then
        cachedLocalGroupId = fresh
    end
    local changed = (prev ~= "" and cachedLocalGroupId ~= "" and prev ~= cachedLocalGroupId)
    if changed then
        output:Log("Local guild changed: " .. tostring(prev) .. " -> " .. tostring(cachedLocalGroupId))
    end
    return cachedLocalGroupId, changed
end

local function RefreshGuildInfo()
    baseGroupMap = PalApi.BuildBaseCampGroupMap()
    lastBaseGroupRefreshSec = GetMonotonicSec()
    RefreshLocalGroupId(true)
end

local function RefreshBaseGroupMapIfMissing(rows)
    if not rows or #rows == 0 then
        return
    end
    local nowSec = GetMonotonicSec()
    if (nowSec - lastBaseGroupRefreshSec) < GROUP_REFRESH_INTERVAL_SEC then
        return
    end
    for _, r in ipairs(rows) do
        local baseId = r.base_camp_id
        if baseId and baseId ~= "" and baseId ~= "world" and baseGroupMap[baseId] == nil then
            baseGroupMap = PalApi.BuildBaseCampGroupMap()
            lastBaseGroupRefreshSec = nowSec
            return
        end
    end
end

local function ConsumeSyncActor(actor)
    if not actor then
        return false
    end
    local _, payload, readErr = PalApi.ReadSyncActorState(actor)
    if readErr or not payload or payload == "" then
        return false
    end

    local decodedSeq, rows = SyncCodec.Decode(payload)
    if not decodedSeq or not rows then
        return false
    end

    local prevSeq = lastAppliedSyncSeq
    local _, groupChanged = RefreshLocalGroupId(false)
    if groupChanged then
        guestPrevTotals = {}
        guestHadRows = false
        guestHadContainers = false
        ResetNativeBridge()
    elseif decodedSeq == lastAppliedSyncSeq then
        return false
    elseif decodedSeq < lastAppliedSyncSeq then
        guestPrevTotals = {}
        guestHadRows = false
        guestHadContainers = false
        prevSeq = 0
        ResetNativeBridge()
    end

    lastAppliedSyncSeq = decodedSeq
    local seqDiff = (prevSeq > 0 and decodedSeq > prevSeq) and (decodedSeq - prevSeq) or 1
    local elapsedSec = seqDiff * ((Config.POLL_INTERVAL_MS or 1000) / 1000.0)
    local filteredRows = SyncCodec.FilterRowsByGroup(rows, cachedLocalGroupId)
    SyncCodec.ReconcileRows(filteredRows, guestPrevTotals, elapsedSec)
    if not syncPacketLogged then
        syncPacketLogged = true
        output:Log(string.format(
            "Client remote sync active: seq=%d rows=%d filtered=%d localGroup=%s",
            decodedSeq,
            #rows,
            #filteredRows,
            tostring(cachedLocalGroupId)
        ))
    end
    SetNativeSourceLabel("Remote Sync (Host)")

    local guestHasContainers = false
    for _, r in ipairs(filteredRows) do
        if r.facility_category ~= "power" then
            guestHasContainers = true
            break
        end
    end
    if guestHadContainers and not guestHasContainers and #filteredRows > 0 then
        ResetNativeBridge()
        output:ResetHud()
    end
    guestHadContainers = guestHasContainers

    if #filteredRows > 0 then
        guestHadRows = true
        local ts = os.date("%Y-%m-%d %H:%M:%S")
        pendingExports[#pendingExports + 1] = { gen = worldGeneration, ts = ts, rows = filteredRows }
        if Config.ENABLE_HUD_OVERLAY then
            local summary = output:FormatSummaryLine(ts, filteredRows)
            output:UpdateHudOnGameThread(summary)
        end
    elseif guestHadRows then
        guestHadRows = false
        guestHadContainers = false
        guestPrevTotals = {}
        ResetNativeBridge()
        output:ResetHud()
    end
    return true
end

local function FormatItemsSummary(items)
    if not items then return "{}" end
    local parts = {}
    for k, v in pairs(items) do
        parts[#parts + 1] = tostring(k) .. "=" .. tostring(v)
    end
    table.sort(parts)
    return "{" .. table.concat(parts, ",") .. "}"
end

local function LogDiscovery(entry, snapshot, sourceTag)
    if not Config.DEBUG_DISCOVERY or not entry then return end
    if Config.DEBUG_DISCOVERY_BASE_ONLY and entry.baseCampId == "world" and entry.category == "ignored" then
        return
    end
    local extra = ""
    if snapshot and snapshot.outerFullName and snapshot.outerFullName ~= "" then
        extra = " outerFull=" .. tostring(snapshot.outerFullName)
    end
    output:Log(string.format(
        "Discovered (%s): key=%s category=%s mapObjectId=%s productItemId=%s recipeId=%s baseCampId=%s outer=%s items=%s%s",
        sourceTag,
        tostring(entry.key),
        tostring(entry.category),
        tostring(entry.mapObjectId),
        tostring(snapshot and snapshot.productItemId or ""),
        tostring(snapshot and snapshot.recipeId or ""),
        tostring(entry.baseCampId),
        tostring(snapshot and snapshot.outerClass or ""),
        FormatItemsSummary(snapshot and snapshot.items),
        extra
    ))
end

local function ScanExistingFacilities(isRescan)
    local modules = PalApi.ScanExistingContainerModules()

    local activeKeys = {}
    local trackedFound = 0
    local newTracked = 0
    for _, module in ipairs(modules) do
        local key = PalApi.GetContainerKey(module)
        if key then
            activeKeys[key] = true
        end

        local shouldInspect = true
        if isRescan and key then
            local state = tracker:GetContainerState(key)
            if state == "ignored" or (state == "tracked" and not tracker:NeedsBaseCampResolution(key)) then
                shouldInspect = false
            end
        end

        if shouldInspect then
            local snapshot = PalApi.InspectModule(module)
            if snapshot then
                local isNew, entry = tracker:Observe(snapshot, true)
                if isNew then
                    LogDiscovery(entry, snapshot, isRescan and "rescan" or "scan")
                end
                if entry and entry.category ~= "ignored" then
                    trackedFound = trackedFound + 1
                    if isNew then
                        newTracked = newTracked + 1
                    end
                end
            end
        end
    end

    lastRescanSec = GetMonotonicSec()
    RefreshGuildInfo()

    if isRescan then
        local removed = tracker:PruneMissing(activeKeys)
        if newTracked > 0 or removed > 0 then
            output:Log(string.format(
                "Periodic rescan complete: scanned=%d new_tracked=%d removed=%d",
                #modules,
                newTracked,
                removed
            ))
        end
    else
        initialScanDone = true
        if activeWorldKey == nil then
            activeWorldKey = PalApi.GetWorldSessionKey(nil)
        end
        output:Log(string.format(
            "Initial scan complete: scanned=%d tracked_facilities=%d",
            #modules,
            trackedFound
        ))
    end
end

local function OnContainerUpdated(Context)
    if networkRole == "client" and Config.ENABLE_MULTIPLAYER_SYNC ~= false then
        return
    end
    local ok, module = pcall(function() return Context:get() end)
    if not ok or not PalApi.IsSafe(module) then return end

    local key = PalApi.GetContainerKey(module)
    if not key then return end

    local state = tracker:GetContainerState(key)
    if state == "ignored" then
        return
    end

    if state == "tracked" then
        if tracker:NeedsRecipeCheck(key) then
            local items, recipeId = PalApi.ReadConvertModuleState(module)
            if items then
                tracker:ObserveItems(key, items, false, recipeId)
            end
        else
            local items = PalApi.ReadModuleItemsOnly(module)
            if items then
                tracker:ObserveItems(key, items, false)
            end
        end
        return
    end

    local snapshot = PalApi.InspectModule(module)
    if not snapshot then return end

    local wasPending = (state == "pending_classification")
    local isNew, entry = tracker:Observe(snapshot, false)
    if isNew or (wasPending and entry and entry.category ~= "ignored") then
        LogDiscovery(entry, snapshot, wasPending and "promoted" or "hook")
    end
end

local function OnClientRestart(Context)
    local ok, controller = pcall(function() return Context:get() end)
    if ok and controller and not PalApi.IsLocalPlayerController(controller) then
        return
    end

    local worldKey = PalApi.GetWorldSessionKey(ok and controller or nil)
    if worldKey and activeWorldKey and worldKey == activeWorldKey then
        return
    end
    activeWorldKey = worldKey

    PalApi.ResetCache()
    tracker:Reset()
    output:ResetHud()
    worldGeneration = worldGeneration + 1
    pendingExports = {}
    initialScanDone = false
    initialScanReadySec = GetMonotonicSec() + 2.0
    lastRescanSec = 0
    networkRole = "unknown"
    syncSeq = 0
    lastAppliedSyncSeq = 0
    lastBroadcastHadRows = false
    authorityHadRows = false
    authorityHadContainers = false
    guestHadRows = false
    guestHadContainers = false
    guestPrevTotals = {}
    baseGroupMap = {}
    lastBaseGroupRefreshSec = -100
    cachedLocalGroupId = ""
    lastGroupRefreshSec = -100
    syncActorWarned = false
    nextSyncRetrySec = 0
    syncActorLogged = false
    syncPacketLogged = false
    lastSourceLabel = nil
    ResetNativeBridge()
    SetNativeSourceLabel("Initializing...")
    RefreshNetworkRole(ok and controller or nil)
    output:Log("ClientRestart detected (world=" .. tostring(worldKey or "unknown") .. ", role=" .. networkRole .. ") - tracker and native store reset.")

    local expectedGen = worldGeneration
    ExecuteWithDelay(2000, function()
        ExecuteInGameThread(function()
            if expectedGen ~= worldGeneration then
                return
            end
            RefreshNetworkRole(nil)
            if networkRole ~= "client" and networkRole ~= "unknown" and not initialScanDone then
                ScanExistingFacilities(false)
            end
        end)
    end)
end

local function TryRegisterHooks()
    if not contentHookRegistered then
        local ok, err = pcall(function()
            RegisterHook("/Script/Pal.PalMapObjectItemContainerModule:OnUpdateContents", OnContainerUpdated)
        end)
        if ok then
            contentHookRegistered = true
            output:Log("Registered hook: PalMapObjectItemContainerModule:OnUpdateContents")
        elseif Config.DEBUG_DISCOVERY then
            output:Log("Waiting to register OnUpdateContents hook: " .. tostring(err))
        end
    end

    if not restartHookRegistered then
        local ok = pcall(function()
            RegisterHook("/Script/Engine.PlayerController:ClientRestart", OnClientRestart)
        end)
        if ok then
            restartHookRegistered = true
            output:Log("Registered hook: PlayerController:ClientRestart")
        end
    end
end

output:Log("Initialized. MOD_DIR=" .. MOD_DIR)
TryRegisterHooks()

local pollMs = Config.POLL_INTERVAL_MS or 1000
local rescanIntervalSec = (Config.RESCAN_INTERVAL_MS or 60000) / 1000.0

local function PushRowsToNativeBridge(rows)
    if type(LoggingTracker_PushMetric) ~= "function" then
        return false
    end
    for _, r in ipairs(rows) do
        pcall(
            LoggingTracker_PushMetric,
            r.base_camp_id,
            r.facility_category,
            r.map_object_id,
            r.item_id,
            r.current_stock,
            r.produced_delta,
            r.produced_total,
            r.rate_per_sec
        )
    end
    return true
end

LoopAsync(pollMs, function()
    -- Flush queued snapshots to native C++ bridge and optional console log off the game thread
    if #pendingExports > 0 then
        local batch = pendingExports
        pendingExports = {}
        for _, item in ipairs(batch) do
            if item.gen == worldGeneration then
                PushRowsToNativeBridge(item.rows)
                if Config.LOG_TICK_SUMMARY then
                    local summary = output:FormatSummaryLine(item.ts, item.rows)
                    if summary then
                        output:Log(summary)
                    end
                end
            end
        end
    end

    if tickInFlight then
        return false
    end
    tickInFlight = true

    -- Collect and aggregate metrics on the game thread
    ExecuteInGameThread(function()
        local ok, err = pcall(function()
            if not contentHookRegistered or not restartHookRegistered then
                TryRegisterHooks()
            end

            if networkRole == "unknown" then
                RefreshNetworkRole(nil)
                if networkRole == "unknown" then
                    return
                end
            end

            -- Remote Client path (Co-op guest or Dedicated Server client)
            if networkRole == "client" and Config.ENABLE_MULTIPLAYER_SYNC ~= false then
                local syncActor = PalApi.FindSyncActor()
                if syncActor then
                    if not syncActorLogged then
                        syncActorLogged = true
                        local fnOk, fullName = pcall(function() return syncActor:GetFullName() end)
                        output:Log("Found replicated sync component on client: " .. tostring(fnOk and fullName or "BP_LoggingTrackerSyncComp_C"))
                    end
                    if not ConsumeSyncActor(syncActor) and lastAppliedSyncSeq == 0 then
                        SetNativeSourceLabel("Remote Sync (Connected, Idle)")
                    end
                else
                    SetNativeSourceLabel("Client (Waiting for Host Sync)")
                end
                return
            end

            -- Authority path (Standalone, Co-op Listen Server, Dedicated Server)
            local nowSec = GetMonotonicSec()
            if not initialScanDone then
                if nowSec >= initialScanReadySec then
                    ScanExistingFacilities(false)
                end
            elseif rescanIntervalSec > 0 and (nowSec - lastRescanSec) >= rescanIntervalSec then
                ScanExistingFacilities(true)
            end

            if initialScanDone and Config.TRACK_POWER_GENERATION ~= false then
                tracker:ObserveGenerators(PalApi.ScanEnergyGenerators(), nowSec)
            end

            local rows = tracker:Flush(nowSec)
            local hasTracked = tracker:HasTrackedFacilities()
            local hasContainers = tracker:HasTrackedContainers()
            if authorityHadContainers and not hasContainers then
                -- Purge dismantled resource cards even when generators remain (critical when show_power is off)
                ResetNativeBridge()
                output:ResetHud()
            end
            authorityHadContainers = hasContainers

            if ShouldBroadcastSync() then
                RefreshBaseGroupMapIfMissing(rows)
                local syncActor, syncErr = nil, "sync_pak_missing"
                if nowSec >= nextSyncRetrySec then
                    syncActor, syncErr = PalApi.EnsureSyncActor()
                end
                if syncActor then
                    nextSyncRetrySec = 0
                    if not syncActorLogged then
                        syncActorLogged = true
                        local fnOk, fullName = pcall(function() return syncActor:GetFullName() end)
                        output:Log("Sync component active on authority: " .. tostring(fnOk and fullName or "BP_LoggingTrackerSyncComp_C"))
                    end
                    SetNativeSourceLabel(networkRole == "dedicated_server" and "Dedicated Server (Sync)" or "Host Sync (Broadcasting)")
                    if #rows > 0 or syncSeq == 0 or (lastBroadcastHadRows and not hasTracked) then
                        syncSeq = syncSeq + 1
                        local payload = SyncCodec.Encode(syncSeq, rows, baseGroupMap)
                        local wOk, wErr = PalApi.WriteSyncActorState(syncActor, syncSeq, payload)
                        if not wOk and not syncActorWarned then
                            syncActorWarned = true
                            output:Log("WriteSyncActorState failed: " .. tostring(wErr))
                        end
                        lastBroadcastHadRows = hasTracked
                    end
                else
                    if syncErr == "sync_pak_missing" and nowSec >= nextSyncRetrySec then
                        nextSyncRetrySec = nowSec + 30.0
                    end
                    SetNativeSourceLabel("Host (Sync Pak Missing)")
                    if not syncActorWarned then
                        syncActorWarned = true
                        output:Log("Multiplayer sync component unavailable (" .. tostring(syncErr) .. "). Ensure LoggingTrackerSync_P.pak is installed in ~mods.")
                    end
                end
            else
                SetNativeSourceLabel("In-Memory Bridge (Local)")
            end

            local localRows = rows
            if networkRole == "listen_server" then
                local _, groupChanged = RefreshLocalGroupId(false)
                if groupChanged then
                    authorityHadRows = false
                    ResetNativeBridge()
                    output:ResetHud()
                end
                if #rows > 0 and cachedLocalGroupId ~= "" then
                    RefreshBaseGroupMapIfMissing(rows)
                    for _, r in ipairs(rows) do
                        r.group_id = baseGroupMap[r.base_camp_id] or ""
                    end
                    localRows = SyncCodec.FilterRowsByGroup(rows, cachedLocalGroupId)
                end
            end

            if #localRows > 0 then
                authorityHadRows = true
                local ts = os.date("%Y-%m-%d %H:%M:%S")
                pendingExports[#pendingExports + 1] = { gen = worldGeneration, ts = ts, rows = localRows }
                if Config.ENABLE_HUD_OVERLAY then
                    local summary = output:FormatSummaryLine(ts, localRows)
                    output:UpdateHudOnGameThread(summary)
                end
            elseif authorityHadRows and (not hasTracked or (networkRole == "listen_server" and Config.LOG_IDLE_TICKS ~= false)) then
                authorityHadRows = false
                ResetNativeBridge()
                output:ResetHud()
            end
        end)
        tickInFlight = false
        if not ok then
            output:Log("Game thread tick error: " .. tostring(err))
        end
    end)

    return false
end)
