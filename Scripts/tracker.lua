-- LoggingTracker/Scripts/tracker.lua
-- Pure-Lua production state and aggregation logic (decoupled from UE4SS and I/O).

local Tracker = {}
Tracker.__index = Tracker

local function MatchesAnyPattern(strLower, patterns)
    if not patterns then return false end
    for _, kw in ipairs(patterns) do
        if strLower:find(kw:lower(), 1, true) then
            return true
        end
    end
    return false
end

local function MatchesExact(strLower, exactList)
    if not exactList or strLower == "" then return false end
    for _, name in ipairs(exactList) do
        if strLower == name:lower() then
            return true
        end
    end
    return false
end

local function MatchesOuterClass(outerClass, outerClasses)
    if not outerClasses or not outerClass or outerClass == "" then return false end
    for _, cls in ipairs(outerClasses) do
        if outerClass == cls then
            return true
        end
    end
    return false
end

local function IsItemAllowed(rule, itemId)
    if not rule or not itemId or itemId == "" then return false end
    local allowlist = rule.allowed_items
    if not allowlist or #allowlist == 0 then
        return true
    end
    for _, allowed in ipairs(allowlist) do
        if allowed == itemId then
            return true
        end
    end
    return false
end

local function ResolveRecipeOutputItem(rule, recipeId)
    if not rule or not recipeId or recipeId == "" then
        return nil
    end
    if IsItemAllowed(rule, recipeId) then
        return recipeId
    end
    local baseId = recipeId:gsub("_%d+$", "")
    if baseId ~= recipeId and IsItemAllowed(rule, baseId) then
        return baseId
    end
    return nil
end

local function HasAnyAllowedItem(rule, productItemId, items)
    if productItemId and productItemId ~= "" and IsItemAllowed(rule, productItemId) then
        return true
    end
    if items then
        for itemId in pairs(items) do
            if IsItemAllowed(rule, itemId) then
                return true
            end
        end
    end
    return false
end

local function ResolveDisplayMapObjectId(snapshot)
    if snapshot.mapObjectId and snapshot.mapObjectId ~= "" then
        return snapshot.mapObjectId
    end
    local outer = snapshot.outerClass or "UnknownFacility"
    if snapshot.productItemId and snapshot.productItemId ~= "" then
        return outer .. ":" .. snapshot.productItemId
    end
    return outer
end

function Tracker.New(config)
    local self = setmetatable({}, Tracker)
    self.config = config
    self.containers = {}
    self.archivedTotals = {}
    self.lastFlushSec = nil
    self.pendingOuterClasses = {}
    for _, rule in ipairs((config and config.FACILITY_RULES) or {}) do
        if rule.outer_classes then
            for _, cls in ipairs(rule.outer_classes) do
                self.pendingOuterClasses[cls] = true
            end
        end
    end
    return self
end

function Tracker:Reset()
    self.containers = {}
    self.archivedTotals = {}
    self.lastFlushSec = nil
end

function Tracker:HasTrackedFacilities()
    for _, entry in pairs(self.containers) do
        if entry.category ~= "ignored" then
            return true
        end
    end
    return false
end

-- Remove containers that no longer exist in the world (e.g. dismantled facilities).
-- Preserves cumulative totals in archivedTotals so remaining facilities in the same group do not drop.
-- Returns count of removed tracked facilities.
function Tracker:PruneMissing(activeKeys)
    if not activeKeys then
        return 0
    end
    local removedTracked = 0
    for key, entry in pairs(self.containers) do
        if not activeKeys[key] then
            if entry.category ~= "ignored" then
                removedTracked = removedTracked + 1
                for itemId, total in pairs(entry.totalProduced) do
                    if total and total > 0 then
                        local groupKey = table.concat({
                            entry.baseCampId,
                            entry.category,
                            entry.mapObjectId,
                            itemId,
                        }, "|")
                        self.archivedTotals[groupKey] = (self.archivedTotals[groupKey] or 0) + total
                    end
                end
            end
            self.containers[key] = nil
        end
    end
    return removedTracked
end

-- Returns: "unknown" | "ignored" | "pending_classification" | "tracked"
function Tracker:GetContainerState(key)
    local entry = self.containers[key]
    if not entry then
        return "unknown"
    end
    if entry.category ~= "ignored" then
        return "tracked"
    end
    if entry.outerClass and self.pendingOuterClasses[entry.outerClass] then
        return "pending_classification"
    end
    return "ignored"
end

function Tracker:NeedsRecipeCheck(key)
    local entry = self.containers[key]
    return entry ~= nil and entry.rule ~= nil and entry.rule.match_by_recipe == true
end

function Tracker:NeedsBaseCampResolution(key)
    local entry = self.containers[key]
    return entry ~= nil and entry.category ~= "ignored" and entry.baseCampId == "world"
end

local function SyncNonTargetCounts(entry, items, targetItemId)
    for itemId in pairs(entry.lastCounts) do
        if itemId ~= targetItemId and items[itemId] == nil then
            entry.lastCounts[itemId] = 0
        end
    end
    for itemId, count in pairs(items) do
        if itemId ~= targetItemId then
            entry.lastCounts[itemId] = count
        end
    end
end

local function UpdateEntryItems(entry, items, isBaseline, recipeId)
    items = items or {}
    if entry.rule.match_by_recipe then
        local targetItemId = ResolveRecipeOutputItem(entry.rule, recipeId)
        if not targetItemId and entry.lastTargetItemId then
            -- Capture the final crafted item if CurrentRecipeId cleared right before OnUpdateContents fired
            local lastId = entry.lastTargetItemId
            entry.lastTargetItemId = nil
            local prev = entry.lastCounts[lastId] or 0
            local curr = items[lastId] or 0
            local diff = curr - prev
            if not isBaseline and diff > 0 then
                entry.pendingProduced[lastId] = (entry.pendingProduced[lastId] or 0) + diff
                entry.totalProduced[lastId] = (entry.totalProduced[lastId] or 0) + diff
                entry.seenItems[lastId] = true
            end
        end
        -- Keep stock synced for all non-target items so switching recipes does not count pre-existing stock as production
        SyncNonTargetCounts(entry, items, targetItemId)
        if targetItemId then
            local prev = entry.lastCounts[targetItemId] or 0
            local curr = items[targetItemId] or 0
            local diff = curr - prev
            if not isBaseline and diff > 0 then
                entry.pendingProduced[targetItemId] = (entry.pendingProduced[targetItemId] or 0) + diff
                entry.totalProduced[targetItemId] = (entry.totalProduced[targetItemId] or 0) + diff
            end
            entry.lastCounts[targetItemId] = curr
            entry.seenItems[targetItemId] = true
            entry.lastTargetItemId = targetItemId
        end
        return
    end

    local unionKeys = {}
    for itemId in pairs(entry.lastCounts) do unionKeys[itemId] = true end
    for itemId in pairs(items) do unionKeys[itemId] = true end

    for itemId in pairs(unionKeys) do
        if IsItemAllowed(entry.rule, itemId) then
            local prev = entry.lastCounts[itemId] or 0
            local curr = items[itemId] or 0
            local diff = curr - prev
            if not isBaseline and diff > 0 then
                entry.pendingProduced[itemId] = (entry.pendingProduced[itemId] or 0) + diff
                entry.totalProduced[itemId] = (entry.totalProduced[itemId] or 0) + diff
            end
            entry.lastCounts[itemId] = curr
            entry.seenItems[itemId] = true
        end
    end
end

-- Fast-path item update for already-tracked containers (avoids GetOuter/model reflection for non-recipe facilities)
function Tracker:ObserveItems(key, items, isBaseline, recipeId)
    local entry = self.containers[key]
    if not entry or entry.category == "ignored" or not entry.rule then
        return
    end
    UpdateEntryItems(entry, items, isBaseline, recipeId)
end

function Tracker:Classify(snapshot)
    if not snapshot then return nil end
    local mapObjectId = snapshot.mapObjectId or ""
    local lower = mapObjectId:lower()
    local rules = self.config.FACILITY_RULES or {}

    for _, rule in ipairs(rules) do
        local excluded = (lower ~= "") and MatchesAnyPattern(lower, rule.exclude_patterns)
        if not excluded then
            if rule.match_by_recipe then
                if MatchesOuterClass(snapshot.outerClass, rule.outer_classes)
                    and ResolveRecipeOutputItem(rule, snapshot.recipeId) ~= nil then
                    return rule
                end
            else
                if lower ~= "" and (MatchesExact(lower, rule.exact) or MatchesAnyPattern(lower, rule.patterns)) then
                    return rule
                end
                if MatchesOuterClass(snapshot.outerClass, rule.outer_classes)
                    and HasAnyAllowedItem(rule, snapshot.productItemId, snapshot.items) then
                    return rule
                end
            end
        end
    end

    return nil
end

-- Observe a container snapshot: { key, mapObjectId, baseCampId, productItemId, outerClass, items }
-- When isBaseline is true (or on first sight), counts are recorded without adding produced_delta.
-- Returns: isNew (boolean), entry (table)
function Tracker:Observe(snapshot, isBaseline)
    if not snapshot or not snapshot.key then
        return false, nil
    end

    local key = snapshot.key
    local items = snapshot.items or {}
    local entry = self.containers[key]

    if not entry then
        local rule = self:Classify(snapshot)
        entry = {
            key = key,
            category = rule and rule.category or "ignored",
            rule = rule,
            mapObjectId = ResolveDisplayMapObjectId(snapshot),
            outerClass = snapshot.outerClass or "",
            baseCampId = snapshot.baseCampId or "world",
            lastCounts = {},
            pendingProduced = {},
            totalProduced = {},
            seenItems = {},
        }

        if rule then
            if rule.match_by_recipe then
                for itemId, count in pairs(items) do
                    entry.lastCounts[itemId] = count
                end
                local targetItemId = ResolveRecipeOutputItem(rule, snapshot.recipeId)
                if targetItemId then
                    entry.lastCounts[targetItemId] = items[targetItemId] or 0
                    entry.seenItems[targetItemId] = true
                    entry.lastTargetItemId = targetItemId
                end
            else
                if snapshot.productItemId and snapshot.productItemId ~= "" and IsItemAllowed(rule, snapshot.productItemId) then
                    entry.seenItems[snapshot.productItemId] = true
                    entry.lastCounts[snapshot.productItemId] = items[snapshot.productItemId] or 0
                end
                for itemId, count in pairs(items) do
                    if IsItemAllowed(rule, itemId) then
                        entry.lastCounts[itemId] = count
                        entry.seenItems[itemId] = true
                    end
                end
            end
        elseif entry.outerClass ~= "" and self.pendingOuterClasses[entry.outerClass] then
            -- Record pre-existing stock on pending facilities so later promotion does not spike produced_delta
            for itemId, count in pairs(items) do
                entry.lastCounts[itemId] = count
            end
        end

        self.containers[key] = entry
        return true, entry
    end

    if entry.baseCampId == "world" and snapshot.baseCampId and snapshot.baseCampId ~= "world" then
        entry.baseCampId = snapshot.baseCampId
    end

    -- Re-classify previously empty production facilities once an item or productItemId appears
    if entry.category == "ignored" then
        local rule = self:Classify(snapshot)
        if rule then
            entry.rule = rule
            entry.category = rule.category
            entry.mapObjectId = ResolveDisplayMapObjectId(snapshot)
        else
            if entry.outerClass ~= "" and self.pendingOuterClasses[entry.outerClass] then
                SyncNonTargetCounts(entry, items, nil)
            end
            return false, entry
        end
    end

    if not entry.rule then
        return false, entry
    end

    UpdateEntryItems(entry, items, isBaseline, snapshot.recipeId)

    return false, entry
end

-- Aggregate pending production per (base_camp_id, facility_category, map_object_id, item_id)
-- and reset pending counters.
function Tracker:Flush(nowSec)
    local defaultDt = (self.config.POLL_INTERVAL_MS or 1000) / 1000.0
    local dt = defaultDt
    if self.lastFlushSec and nowSec then
        local elapsed = nowSec - self.lastFlushSec
        if elapsed > 0.001 then
            dt = elapsed
        end
    end
    self.lastFlushSec = nowSec

    local grouped = {}

    for _, entry in pairs(self.containers) do
        if entry.category ~= "ignored" then
            for itemId in pairs(entry.seenItems) do
                local stock = entry.lastCounts[itemId] or 0
                local delta = entry.pendingProduced[itemId] or 0
                local total = entry.totalProduced[itemId] or 0
                entry.pendingProduced[itemId] = 0

                local groupKey = table.concat({
                    entry.baseCampId,
                    entry.category,
                    entry.mapObjectId,
                    itemId,
                }, "|")

                local row = grouped[groupKey]
                if not row then
                    row = {
                        base_camp_id = entry.baseCampId,
                        facility_category = entry.category,
                        map_object_id = entry.mapObjectId,
                        item_id = itemId,
                        current_stock = 0,
                        produced_delta = 0,
                        produced_total = 0,
                    }
                    grouped[groupKey] = row
                end

                row.current_stock = row.current_stock + stock
                row.produced_delta = row.produced_delta + delta
                row.produced_total = row.produced_total + total
            end
        end
    end

    local rows = {}
    local includeIdle = self.config.LOG_IDLE_TICKS ~= false
    for groupKey, row in pairs(grouped) do
        local archived = self.archivedTotals[groupKey]
        if archived and archived > 0 then
            row.produced_total = row.produced_total + archived
        end
        if includeIdle or row.produced_delta > 0 then
            row.rate_per_sec = row.produced_delta / dt
            row.dt = dt
            rows[#rows + 1] = row
        end
    end

    table.sort(rows, function(a, b)
        if a.base_camp_id ~= b.base_camp_id then return a.base_camp_id < b.base_camp_id end
        if a.facility_category ~= b.facility_category then return a.facility_category < b.facility_category end
        if a.map_object_id ~= b.map_object_id then return a.map_object_id < b.map_object_id end
        return a.item_id < b.item_id
    end)

    return rows
end

return Tracker
