-- LoggingTracker/Scripts/sync_codec.lua
-- Pure-Lua compact wire codec and guild filter for multiplayer replication.

local SyncCodec = {}

SyncCodec.VERSION = "v1"

local function SanitizeField(val)
    local s = tostring(val or "")
    s = s:gsub("[\r\n|]", "_")
    return s
end

-- Encode a 1-second snapshot of aggregated rows into a compact string for BP_LoggingTrackerSyncComp.
-- Format:
--   v1
--   <seq>
--   <base_camp_id>|<group_id>|<facility_category>|<map_object_id>|<item_id>|<stock>|<delta>|<total>|<rate_per_sec>
function SyncCodec.Encode(seq, rows, baseGroupMap)
    local lines = {
        SyncCodec.VERSION,
        tostring(math.floor(tonumber(seq) or 0)),
    }

    if type(rows) == "table" then
        for _, r in ipairs(rows) do
            local baseId = r.base_camp_id or "world"
            local groupId = r.group_id
            if (not groupId or groupId == "") and baseGroupMap then
                groupId = baseGroupMap[baseId] or ""
            end
            lines[#lines + 1] = table.concat({
                SanitizeField(baseId),
                SanitizeField(groupId or ""),
                SanitizeField(r.facility_category or ""),
                SanitizeField(r.map_object_id or ""),
                SanitizeField(r.item_id or ""),
                tostring(math.floor(tonumber(r.current_stock) or 0)),
                tostring(math.floor(tonumber(r.produced_delta) or 0)),
                tostring(math.floor(tonumber(r.produced_total) or 0)),
                string.format("%.4f", tonumber(r.rate_per_sec) or 0.0),
            }, "|")
        end
    end

    return table.concat(lines, "\n")
end

-- Decode a replicated payload string into (seq, rows).
-- Returns nil, nil on invalid or empty payload.
function SyncCodec.Decode(payload)
    if type(payload) ~= "string" or payload == "" then
        return nil, nil
    end

    local lines = {}
    for line in (payload .. "\n"):gmatch("(.-)\n") do
        lines[#lines + 1] = line
    end

    if #lines < 2 or lines[1] ~= SyncCodec.VERSION then
        return nil, nil
    end

    local seq = tonumber(lines[2])
    if not seq then
        return nil, nil
    end

    local rows = {}
    for i = 3, #lines do
        local line = lines[i]
        if line ~= "" then
            local fields = {}
            local idx = 1
            for field in (line .. "|"):gmatch("(.-)|") do
                fields[idx] = field
                idx = idx + 1
            end
            if #fields >= 9 then
                local stock = tonumber(fields[6])
                local delta = tonumber(fields[7])
                local total = tonumber(fields[8])
                local rate = tonumber(fields[9])
                if stock and delta and total and rate then
                    rows[#rows + 1] = {
                        base_camp_id = fields[1],
                        group_id = fields[2],
                        facility_category = fields[3],
                        map_object_id = fields[4],
                        item_id = fields[5],
                        current_stock = stock,
                        produced_delta = delta,
                        produced_total = total,
                        rate_per_sec = rate,
                    }
                end
            end
        end
    end

    return seq, rows
end

-- Filter rows to only those belonging to localGroupId when both sides have a valid group ID.
-- Fail-open: if localGroupId is nil/empty or a row has no group_id, the row is kept.
function SyncCodec.FilterRowsByGroup(rows, localGroupId)
    if type(rows) ~= "table" then
        return {}
    end
    if type(localGroupId) ~= "string" or localGroupId == "" or localGroupId == "world" then
        return rows
    end

    local filtered = {}
    for _, r in ipairs(rows) do
        local gid = r.group_id
        if not gid or gid == "" or gid == "world" or gid == localGroupId then
            filtered[#filtered + 1] = r
        end
    end
    return filtered
end

-- Reconcile guest-side produced_delta using monotonic produced_total so missed replication
-- snapshots do not permanently drop production from rolling averages.
-- prevTotals is a mutable table mapping rowKey -> last seen produced_total.
-- elapsedSec (optional) is the approximate elapsed seconds across missed snapshots for rate_per_sec scaling.
function SyncCodec.ReconcileRows(rows, prevTotals, elapsedSec)
    if type(rows) ~= "table" or type(prevTotals) ~= "table" then
        return rows
    end

    local dt = (type(elapsedSec) == "number" and elapsedSec > 0.001) and elapsedSec or 1.0
    local activeKeys = {}
    for _, r in ipairs(rows) do
        local key = table.concat({
            r.base_camp_id or "world",
            r.facility_category or "",
            r.map_object_id or "",
            r.item_id or "",
        }, "|")
        activeKeys[key] = true

        local currTotal = tonumber(r.produced_total) or 0
        local currDelta = tonumber(r.produced_delta) or 0
        local prevTotal = prevTotals[key]

        if prevTotal ~= nil and currTotal >= prevTotal then
            local inferredDelta = currTotal - prevTotal
            if inferredDelta > currDelta then
                r.rate_per_sec = inferredDelta / dt
                r.produced_delta = inferredDelta
            end
        end
        prevTotals[key] = currTotal
    end

    for key in pairs(prevTotals) do
        if not activeKeys[key] then
            prevTotals[key] = nil
        end
    end

    return rows
end

return SyncCodec
