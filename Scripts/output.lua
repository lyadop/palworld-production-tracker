-- LoggingTracker/Scripts/output.lua
-- UE4SS logger and optional UMG HUD overlay.

local Output = {}
Output.__index = Output

function Output.New(config, palApi)
    local self = setmetatable({}, Output)
    self.config = config
    self.palApi = palApi
    self.hudHandle = nil
    return self
end

function Output:Log(msg)
    if self.config.ENABLE_UE4SS_LOG then
        print("[LoggingTracker] " .. tostring(msg) .. "\n")
    end
end

function Output:FormatSummaryLine(ts, rows)
    if not rows or #rows == 0 then return nil end

    -- Aggregate by item_id for compact console/HUD readability
    local byItem = {}
    local itemOrder = {}
    for _, r in ipairs(rows) do
        local agg = byItem[r.item_id]
        if not agg then
            agg = { delta = 0, total = 0, stock = 0, rate = 0 }
            byItem[r.item_id] = agg
            itemOrder[#itemOrder + 1] = r.item_id
        end
        agg.delta = agg.delta + r.produced_delta
        agg.total = agg.total + r.produced_total
        agg.stock = agg.stock + r.current_stock
        agg.rate = agg.rate + r.rate_per_sec
    end

    table.sort(itemOrder)
    local parts = {}
    for _, itemId in ipairs(itemOrder) do
        local agg = byItem[itemId]
        parts[#parts + 1] = string.format(
            "%s:+%d (%.2f/s, tot=%d, stk=%d)",
            itemId, agg.delta, agg.rate, agg.total, agg.stock
        )
    end

    return ts .. " | " .. table.concat(parts, " | ")
end

-- Must be called on the game thread
function Output:EnsureOverlayHUD()
    if not self.config.ENABLE_HUD_OVERLAY then return nil end
    local IsSafe = self.palApi.IsSafe
    if self.hudHandle and IsSafe(self.hudHandle.widget) and IsSafe(self.hudHandle.label) then
        return self.hudHandle
    end

    local ok, created = pcall(function()
        local pc = nil
        local pcsOk, pcs = pcall(function() return FindAllOf("PlayerController") end)
        if pcsOk and type(pcs) == "table" then
            for _, candidate in ipairs(pcs) do
                if IsSafe(candidate) and self.palApi.IsLocalPlayerController(candidate) then
                    pc = candidate
                    break
                end
            end
        end
        if not IsSafe(pc) then return nil end
        local world = pc:GetWorld()
        if not IsSafe(world) then return nil end

        local widgetLib = StaticFindObject("/Script/UMG.Default__WidgetBlueprintLibrary")
        local userWidgetCls = StaticFindObject("/Script/UMG.UserWidget")
        local treeCls = StaticFindObject("/Script/UMG.WidgetTree")
        local canvasCls = StaticFindObject("/Script/UMG.CanvasPanel")
        local textCls = StaticFindObject("/Script/UMG.TextBlock")
        if not (IsSafe(widgetLib) and IsSafe(userWidgetCls) and IsSafe(treeCls) and IsSafe(canvasCls) and IsSafe(textCls)) then
            return nil
        end

        local widget = widgetLib:Create(world, userWidgetCls, pc)
        if not IsSafe(widget) then return nil end

        local tree = widget.WidgetTree
        if not IsSafe(tree) then
            tree = StaticConstructObject(treeCls, widget, 0, 0, 0, nil, false, false, nil)
            widget.WidgetTree = tree
            tree.OwningUserWidget = widget
        end

        local canvas = StaticConstructObject(canvasCls, tree, 0, 0, 0, nil, false, false, nil)
        tree.RootWidget = canvas

        local label = StaticConstructObject(textCls, tree, 0, 0, 0, nil, false, false, nil)
        label:SetText(FText("[LoggingTracker] Waiting..."))
        canvas:AddChild(label)

        widget:AddToViewport(50)
        return { widget = widget, label = label }
    end)

    if ok and created then
        self.hudHandle = created
    end
    return self.hudHandle
end

-- Must be called on the game thread
function Output:UpdateHudOnGameThread(line)
    if not self.config.ENABLE_HUD_OVERLAY or not line then return end
    local hud = self:EnsureOverlayHUD()
    if hud and self.palApi.IsSafe(hud.label) then
        pcall(function() hud.label:SetText(FText("[LoggingTracker] " .. line)) end)
    end
end

-- Must be called on the game thread
function Output:ResetHud()
    if self.hudHandle and self.palApi.IsSafe(self.hudHandle.widget) then
        pcall(function() self.hudHandle.widget:RemoveFromParent() end)
    end
    self.hudHandle = nil
end

return Output
