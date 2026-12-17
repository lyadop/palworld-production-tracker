-- LoggingTracker/Scripts/pal_api.lua
-- Defensive UE4SS / Palworld UObject adapter layer.

local PalApi = {}

local cachedContainerMgr = nil
local cachedKismetSysLib = nil
local cachedAssetRegistryHelpers = nil
local cachedSyncActor = nil
local cachedSyncPropPayload = nil
local cachedSyncPropSeq = nil

local SYNC_COMP_PACKAGE_PATH = "/Game/Mods/LoggingTracker/BP_LoggingTrackerSyncComp"
local SYNC_COMP_ASSET_NAME = "BP_LoggingTrackerSyncComp_C"
local SYNC_COMP_CLASS_PATH = SYNC_COMP_PACKAGE_PATH .. "." .. SYNC_COMP_ASSET_NAME

local function ResolveSyncPropertyNames(actor)
    if cachedSyncPropPayload and cachedSyncPropSeq then
        return cachedSyncPropPayload, cachedSyncPropSeq
    end
    local payloadName = "ReplicatedPayload"
    local seqName = "PayloadSeq"
    pcall(function()
        local cls = actor:GetClass()
        if PalApi.IsSafe(cls) then
            cls:ForEachProperty(function(prop)
                local raw = prop:GetFName():ToString()
                local trimmed = raw:gsub("^%s+", ""):gsub("%s+$", "")
                if trimmed == "ReplicatedPayload" then
                    payloadName = raw
                elseif trimmed == "PayloadSeq" then
                    seqName = raw
                end
            end)
        end
    end)
    cachedSyncPropPayload = payloadName
    cachedSyncPropSeq = seqName
    return payloadName, seqName
end

function PalApi.ResetCache()
    cachedContainerMgr = nil
    cachedSyncActor = nil
    cachedSyncPropPayload = nil
    cachedSyncPropSeq = nil
end

function PalApi.IsSafe(obj)
    if obj == nil then return false end
    local ok, res = pcall(function() return obj:IsValid() end)
    return ok and res == true
end

function PalApi.ToStr(val)
    if val == nil then return "" end
    if type(val) == "string" then return val end
    local ok, res = pcall(function() return val:ToString() end)
    if ok and type(res) == "string" then
        return res
    end
    return tostring(val)
end

local function FormatGuid(g)
    if g == nil then return nil end
    local ok, a, b, c, d = pcall(function()
        return g.A, g.B, g.C, g.D
    end)
    if not ok or type(a) ~= "number" or type(b) ~= "number" or type(c) ~= "number" or type(d) ~= "number" then
        return nil
    end
    if a == 0 and b == 0 and c == 0 and d == 0 then
        return "world"
    end
    return string.format("%d_%d_%d_%d", a, b, c, d)
end

function PalApi.GetContainerManager()
    if PalApi.IsSafe(cachedContainerMgr) then
        return cachedContainerMgr
    end
    local ok, mgr = pcall(function() return FindFirstOf("PalItemContainerManager") end)
    if ok and PalApi.IsSafe(mgr) then
        cachedContainerMgr = mgr
        return mgr
    end
    return nil
end

local function IsValidNameStr(s)
    if type(s) ~= "string" or s == "" or s == "None" or s == "nil" then
        return false
    end
    if s:find("TrivialObject", 1, true) or s:find("RemoteUnrealParam", 1, true) then
        return false
    end
    return true
end

function PalApi.ExtractMapObjectId(obj)
    if not PalApi.IsSafe(obj) then return "" end

    local function normalize(val)
        if val == nil then return "" end
        -- Direct string or FName:ToString() first
        if type(val) == "string" then
            return IsValidNameStr(val) and val or ""
        end
        local sOk, str = pcall(function() return val:ToString() end)
        if sOk and IsValidNameStr(str) then
            return str
        end
        -- Struct wrapper exposing .Id
        local idOk, innerId = pcall(function() return val.Id end)
        if idOk and innerId ~= nil then
            local innerStr = PalApi.ToStr(innerId)
            if IsValidNameStr(innerStr) then
                return innerStr
            end
        end
        return ""
    end

    local getters = {
        function() return obj:GetMapObjectMasterDataId() end,
        function() return obj:GetMasterDataId() end,
        function() return obj:GetMapObjectId() end,
        function() return obj.MapObjectMasterDataId end,
        function() return obj.MasterDataId end,
        function() return obj.MapObjectId end,
    }

    for _, fn in ipairs(getters) do
        local ok, val = pcall(fn)
        if ok and val ~= nil then
            local s = normalize(val)
            if s ~= "" then return s end
        end
    end

    return ""
end

function PalApi.ExtractProductItemId(obj)
    if not PalApi.IsSafe(obj) then return "" end

    local getters = {
        function() return obj:GetProductItemId() end,
        function() return obj.ProductItemId end,
    }

    for _, fn in ipairs(getters) do
        local ok, val = pcall(fn)
        if ok and val ~= nil then
            local str = PalApi.ToStr(val)
            if IsValidNameStr(str) then
                return str
            end
        end
    end

    return ""
end

function PalApi.ExtractRecipeId(obj)
    if not PalApi.IsSafe(obj) then return "" end

    local getters = {
        function() return obj:GetCurrentRecipeId() end,
        function() return obj.CurrentRecipeId end,
        function() return obj.RecipeId end,
    }

    for _, fn in ipairs(getters) do
        local ok, val = pcall(fn)
        if ok and val ~= nil then
            local str = PalApi.ToStr(val)
            if IsValidNameStr(str) then
                return str
            end
        end
    end

    return ""
end

function PalApi.ExtractBaseCampId(obj)
    if not PalApi.IsSafe(obj) then return "world" end

    local getters = {
        function() return obj:GetBaseCampId() end,
        function() return obj:GetBaseCampIdBelongTo() end,
        function() return obj.BaseCampId end,
    }

    for _, fn in ipairs(getters) do
        local ok, val = pcall(fn)
        if ok and val ~= nil then
            local formatted = FormatGuid(val)
            if not formatted then
                local idOk, inner = pcall(function() return val.ID end)
                if idOk and inner ~= nil then
                    formatted = FormatGuid(inner)
                end
            end
            if formatted and formatted ~= "world" then
                return formatted
            end
        end
    end

    return "world"
end

function PalApi.GetContainerFromModule(module)
    if not PalApi.IsSafe(module) then return nil end

    -- Prefer direct GetContainer() when available
    local dOk, direct = pcall(function() return module:GetContainer() end)
    if dOk and PalApi.IsSafe(direct) then
        return direct
    end

    -- Fallback: lookup through PalItemContainerManager
    local cm = PalApi.GetContainerManager()
    if not cm then return nil end

    local cOk, cid = pcall(function() return module:GetContainerId() end)
    if not cOk or cid == nil then return nil end

    local outTable = {}
    local tOk, success = pcall(function() return cm:TryGetContainer(cid, outTable) end)
    if tOk and success then
        local container = outTable.Container or outTable.OutContainer
        if PalApi.IsSafe(container) then
            return container
        end
    end

    return nil
end

local function ExtractSlotItemId(slot)
    -- Fast path 1: GetItemId().StaticId
    local ok1, itemId = pcall(function() return slot:GetItemId() end)
    if ok1 and itemId ~= nil then
        local sOk, staticId = pcall(function() return itemId.StaticId end)
        if sOk and staticId ~= nil then
            local str = PalApi.ToStr(staticId)
            if IsValidNameStr(str) then return str end
        end
    end

    -- Fast path 2: slot.ItemId.StaticId
    local ok2, propStatic = pcall(function() return slot.ItemId.StaticId end)
    if ok2 and propStatic ~= nil then
        local str = PalApi.ToStr(propStatic)
        if IsValidNameStr(str) then return str end
    end

    -- Fallback: TryGetStaticItemData out-parameter
    local outStatic = {}
    local ok3, okData = pcall(function() return slot:TryGetStaticItemData(outStatic) end)
    if ok3 and okData and PalApi.IsSafe(outStatic.OutStaticItemData) then
        local str = PalApi.ToStr(outStatic.OutStaticItemData.ID)
        if IsValidNameStr(str) then return str end
    end

    return ""
end

function PalApi.ReadContainerItems(container)
    local items = {}
    if not PalApi.IsSafe(container) then return items end

    local cOk, slotCount = pcall(function() return container:Num() end)
    local aOk, slotArray = pcall(function() return container.ItemSlotArray end)
    if not (cOk and aOk and slotArray and slotCount and slotCount > 0) then
        return items
    end

    local arrOk, arrNum = pcall(function() return slotArray:GetArrayNum() end)
    if arrOk and type(arrNum) == "number" and arrNum >= 0 and arrNum < slotCount then
        slotCount = arrNum
    end

    for i = 1, slotCount do
        local idxOk, slot = pcall(function() return slotArray[i] end)
        if idxOk and PalApi.IsSafe(slot) then
            local sOk, count = pcall(function() return slot:GetStackCount() end)
            if not sOk or count == nil then
                sOk, count = pcall(function() return slot.StackCount end)
            end
            if sOk and type(count) == "number" and count > 0 then
                local itemId = ExtractSlotItemId(slot)
                if itemId ~= "" then
                    items[itemId] = (items[itemId] or 0) + count
                end
            end
        end
    end

    return items
end

local function IsTransientOrWorldClass(cls)
    if not cls or cls == "" then return false end
    if cls == "PalMapObjectPickupItemOnLevelModel"
        or cls == "PalMapObjectDropItemModel"
        or cls == "PalMapObjectTreasureBoxModel"
        or cls:find("TreasureBox", 1, true)
        or cls:find("DropItem", 1, true)
        or cls:find("PickupItem", 1, true) then
        return true
    end
    return false
end

function PalApi.GetContainerKey(module)
    if not PalApi.IsSafe(module) then return nil end

    local cOk, cid = pcall(function() return module:GetContainerId() end)
    if not cOk or cid == nil then return nil end

    local gOk, g = pcall(function() return cid.ID end)
    if not gOk or g == nil then return nil end

    local key = FormatGuid(g)
    if not key or key == "world" then return nil end
    return key
end

function PalApi.ReadModuleItemsOnly(module)
    if not PalApi.IsSafe(module) then return nil end
    local container = PalApi.GetContainerFromModule(module)
    if not container then return nil end
    return PalApi.ReadContainerItems(container)
end

function PalApi.ReadConvertModuleState(module)
    if not PalApi.IsSafe(module) then return nil, "" end
    local recipeId = ""
    local oOk, outer = pcall(function() return module:GetOuter() end)
    if oOk and PalApi.IsSafe(outer) then
        recipeId = PalApi.ExtractRecipeId(outer)
    end
    local container = PalApi.GetContainerFromModule(module)
    if not container then return nil, recipeId end
    return PalApi.ReadContainerItems(container), recipeId
end

local function IsProductionFacilityClass(cls)
    return cls == "PalMapObjectProductItemModel"
        or cls == "PalMapObjectMultiProductModel"
        or (cls ~= nil and cls:find("Convert", 1, true) ~= nil)
end

local function IsNonProductionStorageId(mapObjectId)
    if not mapObjectId or mapObjectId == "" then
        return false
    end
    local low = mapObjectId:lower()
    return low:find("chest", 1, true) ~= nil
        or low:find("box", 1, true) ~= nil
        or low:find("storage", 1, true) ~= nil
        or low:find("container", 1, true) ~= nil
        or low:find("food", 1, true) ~= nil
        or low:find("fridge", 1, true) ~= nil
        or low:find("cooler", 1, true) ~= nil
end

function PalApi.InspectModule(module)
    local key = PalApi.GetContainerKey(module)
    if not key then return nil end

    local mapObjectId = ""
    local baseCampId = "world"
    local productItemId = ""
    local recipeId = ""
    local outerClass = ""
    local outerFullName = ""

    local oOk, outer = pcall(function() return module:GetOuter() end)
    if oOk and PalApi.IsSafe(outer) then
        local clsOk, cls = pcall(function() return outer:GetClass():GetFName():ToString() end)
        if clsOk and cls then
            outerClass = cls
        end

        -- Skip transient/world objects immediately to avoid unsafe reflection on dying UObjects
        if IsTransientOrWorldClass(outerClass) then
            return {
                key = key,
                mapObjectId = outerClass,
                baseCampId = "world",
                productItemId = "",
                recipeId = "",
                outerClass = outerClass,
                outerFullName = "",
                items = {},
            }
        end

        baseCampId = PalApi.ExtractBaseCampId(outer)
        mapObjectId = PalApi.ExtractMapObjectId(outer)
        if outerClass == "PalMapObjectProductItemModel" then
            productItemId = PalApi.ExtractProductItemId(outer)
        elseif outerClass:find("Convert", 1, true) then
            recipeId = PalApi.ExtractRecipeId(outer)
            if mapObjectId == "" then
                local fnOk, fullName = pcall(function() return outer:GetFullName() end)
                if fnOk and type(fullName) == "string" then
                    outerFullName = fullName
                end
            end
        end
    end

    local items = {}
    if IsProductionFacilityClass(outerClass) or (mapObjectId ~= "" and not IsNonProductionStorageId(mapObjectId)) then
        local container = PalApi.GetContainerFromModule(module)
        items = PalApi.ReadContainerItems(container)
    end

    return {
        key = key,
        mapObjectId = mapObjectId,
        baseCampId = baseCampId,
        productItemId = productItemId,
        recipeId = recipeId,
        outerClass = outerClass,
        outerFullName = outerFullName,
        items = items,
    }
end

function PalApi.ScanExistingContainerModules()
    local ok, list = pcall(function() return FindAllOf("PalMapObjectItemContainerModule") end)
    if ok and type(list) == "table" then
        return list
    end
    return {}
end

function PalApi.IsLocalPlayerController(controller)
    if not PalApi.IsSafe(controller) then return false end
    local ok, isLocal = pcall(function() return controller:IsLocalController() end)
    if ok and type(isLocal) == "boolean" then
        return isLocal
    end
    return false
end

function PalApi.GetWorldSessionKey(controller)
    local world = nil
    if PalApi.IsSafe(controller) then
        local ok, w = pcall(function() return controller:GetWorld() end)
        if ok and PalApi.IsSafe(w) then
            world = w
        end
    end
    if not world then
        local mgr = PalApi.GetContainerManager()
        if PalApi.IsSafe(mgr) then
            local ok, w = pcall(function() return mgr:GetWorld() end)
            if ok and PalApi.IsSafe(w) then
                world = w
            end
        end
    end
    if not world then
        return nil
    end

    local name = ""
    local nOk, fullName = pcall(function() return world:GetFullName() end)
    if nOk and type(fullName) == "string" then
        name = fullName
    end

    local addr = ""
    local aOk, rawAddr = pcall(function() return world:GetAddress() end)
    if aOk and rawAddr ~= nil then
        addr = tostring(rawAddr)
    end

    if name == "" and addr == "" then
        return nil
    end
    return name .. "@" .. addr
end

local function GetKismetSystemLibrary()
    if PalApi.IsSafe(cachedKismetSysLib) then
        return cachedKismetSysLib
    end
    local ok, lib = pcall(function() return StaticFindObject("/Script/Engine.Default__KismetSystemLibrary") end)
    if ok and PalApi.IsSafe(lib) then
        cachedKismetSysLib = lib
        return lib
    end
    return nil
end

function PalApi.GetWorld(controller)
    if PalApi.IsSafe(controller) then
        local ok, w = pcall(function() return controller:GetWorld() end)
        if ok and PalApi.IsSafe(w) then
            return w
        end
    end
    local mgr = PalApi.GetContainerManager()
    if PalApi.IsSafe(mgr) then
        local ok, w = pcall(function() return mgr:GetWorld() end)
        if ok and PalApi.IsSafe(w) then
            return w
        end
    end
    local pcOk, pcs = pcall(function() return FindAllOf("PlayerController") end)
    if pcOk and type(pcs) == "table" then
        for _, pc in ipairs(pcs) do
            if PalApi.IsSafe(pc) and PalApi.IsLocalPlayerController(pc) then
                local wOk, w = pcall(function() return pc:GetWorld() end)
                if wOk and PalApi.IsSafe(w) then
                    return w
                end
            end
        end
    end
    return nil
end

-- Returns: "standalone" | "listen_server" | "dedicated_server" | "client" | "unknown"
function PalApi.GetNetworkRole(controller)
    local world = PalApi.GetWorld(controller)
    if not world then
        return "unknown"
    end

    local ksl = GetKismetSystemLibrary()
    if ksl then
        local sOk, isServer = pcall(function() return ksl:IsServer(world) end)
        local dOk, isDed = pcall(function() return ksl:IsDedicatedServer(world) end)
        local stOk, isStandalone = pcall(function() return ksl:IsStandalone(world) end)
        if sOk and type(isServer) == "boolean" then
            if not isServer then
                return "client"
            end
            if dOk and isDed == true then
                return "dedicated_server"
            end
            if stOk and isStandalone == true then
                return "standalone"
            end
            return "listen_server"
        end
    end

    -- Fallback: check authority on local PlayerController (cannot distinguish standalone vs listen_server)
    if PalApi.IsSafe(controller) then
        local aOk, hasAuth = pcall(function() return controller:HasAuthority() end)
        if aOk and type(hasAuth) == "boolean" and not hasAuth then
            return "client"
        end
    end
    return "unknown"
end

local function IsObjectInWorld(obj, targetWorldAddr)
    if not PalApi.IsSafe(obj) then
        return false
    end
    if not targetWorldAddr then
        return true
    end
    local wOk, w = pcall(function() return obj:GetWorld() end)
    if not (wOk and PalApi.IsSafe(w)) then
        return false
    end
    local aOk, addr = pcall(function() return w:GetAddress() end)
    return aOk and addr == targetWorldAddr
end

function PalApi.ScanEnergyGenerators()
    local world = PalApi.GetWorld(nil)
    local targetWorldAddr = nil
    if world then
        local aOk, addr = pcall(function() return world:GetAddress() end)
        if aOk and addr ~= nil then
            targetWorldAddr = addr
        end
    end

    local ok, list = pcall(function() return FindAllOf("PalMapObjectGenerateEnergyModel") end)
    if not ok or type(list) ~= "table" then
        return {}
    end

    local results = {}
    for _, gen in ipairs(list) do
        if PalApi.IsSafe(gen) and IsObjectInWorld(gen, targetWorldAddr) then
            local disposedOk, disposed = pcall(function() return gen.bDisposed end)
            local typeOk, energyType = pcall(function() return gen.EnergyType end)
            if not (disposedOk and disposed == true) and typeOk and energyType == 1 then
                local baseCampId = PalApi.ExtractBaseCampId(gen)
                if baseCampId and baseCampId ~= "" and baseCampId ~= "world" then
                    local keyOk, key = pcall(function() return gen:GetFullName() end)
                    if keyOk and type(key) == "string" and key ~= "" then
                        local storedOk, stored = pcall(function() return gen.StoredEnergyAmount end)
                        local maxOk, maxStorage = pcall(function() return gen.MaxEnergyStorage end)
                        local consumeOk, consumeSpeed = pcall(function() return gen.ConsumeEnergySpeed end)

                        local mapObjectId = PalApi.ExtractMapObjectId(gen)
                        if mapObjectId == "" then
                            mapObjectId = "ElectricGenerator"
                        end

                        results[#results + 1] = {
                            key = key,
                            baseCampId = baseCampId,
                            mapObjectId = mapObjectId,
                            stored = (storedOk and type(stored) == "number") and stored or 0.0,
                            maxStorage = (maxOk and type(maxStorage) == "number") and maxStorage or 0.0,
                            consumeSpeed = (consumeOk and type(consumeSpeed) == "number") and consumeSpeed or 0.0,
                        }
                    end
                end
            end
        end
    end
    return results
end

function PalApi.FindSyncActor()
    local world = PalApi.GetWorld(nil)
    local targetWorldAddr = nil
    if world then
        local aOk, addr = pcall(function() return world:GetAddress() end)
        if aOk and addr ~= nil then
            targetWorldAddr = addr
        end
    end

    if PalApi.IsSafe(cachedSyncActor) and IsObjectInWorld(cachedSyncActor, targetWorldAddr) then
        return cachedSyncActor
    end
    cachedSyncActor = nil

    local listOk, comps = pcall(function() return FindAllOf(SYNC_COMP_ASSET_NAME) end)
    if listOk and type(comps) == "table" then
        for _, comp in ipairs(comps) do
            if IsObjectInWorld(comp, targetWorldAddr) then
                cachedSyncActor = comp
                return comp
            end
        end
    end
    return nil
end

local function LoadBlueprintClass(packagePath, assetName, fullClassPath)
    local fOk, found = pcall(function() return StaticFindObject(fullClassPath) end)
    if fOk and PalApi.IsSafe(found) then
        return found
    end

    -- UE 5.1 / UE4SS v4 proven path (same mechanism as BPModLoaderMod)
    if not PalApi.IsSafe(cachedAssetRegistryHelpers) then
        local arOk, helpers = pcall(function()
            return StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers")
        end)
        if arOk and PalApi.IsSafe(helpers) then
            cachedAssetRegistryHelpers = helpers
        end
    end

    if PalApi.IsSafe(cachedAssetRegistryHelpers) then
        local aOk, cls = pcall(function()
            local assetData = {
                PackageName = FName(packagePath),
                AssetName = FName(assetName),
            }
            return cachedAssetRegistryHelpers:GetAsset(assetData)
        end)
        if aOk and PalApi.IsSafe(cls) then
            return cls
        end
    end

    local lOk, loaded = pcall(function() return LoadAsset(fullClassPath) end)
    if lOk and PalApi.IsSafe(loaded) then
        return loaded
    end

    return nil
end

local function FindGameState()
    for _, clsName in ipairs({ "PalGameStateInGame", "PalGameState", "GameStateBase" }) do
        local ok, gs = pcall(function() return FindFirstOf(clsName) end)
        if ok and PalApi.IsSafe(gs) then
            return gs
        end
    end
    return nil
end

function PalApi.EnsureSyncActor()
    local existing = PalApi.FindSyncActor()
    if existing then
        return existing, nil
    end

    -- Attach replicated ActorComponent to PalGameStateInGame (AlwaysRelevant in PalReplicationGraph)
    local compClass = LoadBlueprintClass(SYNC_COMP_PACKAGE_PATH, SYNC_COMP_ASSET_NAME, SYNC_COMP_CLASS_PATH)
    if not compClass then
        return nil, "sync_pak_missing"
    end

    local gs = FindGameState()
    if not gs then
        return nil, "gamestate_unavailable"
    end

    local aOk, comp = pcall(function()
        return gs:AddComponentByClass(compClass, false, {}, false)
    end)
    if aOk and PalApi.IsSafe(comp) then
        pcall(function() comp:SetIsReplicated(true) end)
        cachedSyncActor = comp
        return comp, nil
    end

    return nil, "attach_component_failed"
end

function PalApi.WriteSyncActorState(actor, seq, payload)
    if not PalApi.IsSafe(actor) then
        return false, "invalid_actor"
    end
    local payloadProp, seqProp = ResolveSyncPropertyNames(actor)
    local ok, err = pcall(function()
        actor[seqProp] = seq
        actor[payloadProp] = payload
    end)
    if not ok then
        return false, tostring(err)
    end

    -- Wake owning GameState/Actor so UE replicates the updated component properties immediately
    pcall(function()
        local owner = nil
        local oOk, o = pcall(function() return actor:GetOwner() end)
        if oOk and PalApi.IsSafe(o) then
            owner = o
        else
            owner = actor
        end
        pcall(function() owner:FlushNetDormancy() end)
        pcall(function() owner:ForceNetUpdate() end)
    end)
    return true, nil
end

function PalApi.ReadSyncActorState(actor)
    if not PalApi.IsSafe(actor) then
        return nil, nil, "invalid_actor"
    end
    local payloadProp, seqProp = ResolveSyncPropertyNames(actor)
    local ok, seq, payload = pcall(function()
        return actor[seqProp], PalApi.ToStr(actor[payloadProp])
    end)
    if not ok then
        return nil, nil, tostring(seq)
    end
    return tonumber(seq), payload, nil
end

local function ExtractGuidFromGetters(obj, getters)
    if not PalApi.IsSafe(obj) then return "" end
    for _, fn in ipairs(getters) do
        local ok, val = pcall(fn)
        if ok and val ~= nil then
            local formatted = FormatGuid(val)
            if not formatted then
                local idOk, inner = pcall(function() return val.ID end)
                if idOk and inner ~= nil then
                    formatted = FormatGuid(inner)
                end
            end
            if formatted and formatted ~= "world" then
                return formatted
            end
        end
    end
    return ""
end

-- Build a map of baseCampId -> guildGroupId from active PalBaseCampModel instances.
function PalApi.BuildBaseCampGroupMap()
    local map = {}
    local ok, models = pcall(function() return FindAllOf("PalBaseCampModel") end)
    if not ok or type(models) ~= "table" then
        return map
    end
    for _, model in ipairs(models) do
        if PalApi.IsSafe(model) then
            local baseId = ExtractGuidFromGetters(model, {
                function() return model:GetId() end,
                function() return model.Id end,
                function() return model.BaseCampId end,
            })
            if baseId ~= "" then
                local groupId = ExtractGuidFromGetters(model, {
                    function() return model:GetGroupIdBelongTo() end,
                    function() return model.GroupIdBelongTo end,
                    function() return model.GroupId end,
                })
                if groupId ~= "" then
                    map[baseId] = groupId
                end
            end
        end
    end
    return map
end

-- Resolve the local player's guild GroupId (returns "" if unavailable).
function PalApi.GetLocalPlayerGroupId()
    local pcOk, pcs = pcall(function() return FindAllOf("PlayerController") end)
    if not pcOk or type(pcs) ~= "table" then
        return ""
    end

    local gmOk, groupMgr = pcall(function() return FindFirstOf("PalGroupManager") end)
    if not (gmOk and PalApi.IsSafe(groupMgr)) then
        groupMgr = nil
    end

    for _, pc in ipairs(pcs) do
        if PalApi.IsSafe(pc) and PalApi.IsLocalPlayerController(pc) then
            -- Path 1: PalPlayerState -> PlayerUId -> PalGroupManager:GetGroupByPlayerUId -> Id
            local psOk, ps = pcall(function() return pc.PlayerState end)
            if psOk and PalApi.IsSafe(ps) then
                if groupMgr then
                    local uidOk, playerUId = pcall(function() return ps:GetPlayerUId() end)
                    if not (uidOk and playerUId ~= nil) then
                        uidOk, playerUId = pcall(function() return ps.PlayerUId end)
                    end
                    if uidOk and playerUId ~= nil then
                        local gOk, guild = pcall(function() return groupMgr:GetGroupByPlayerUId(playerUId) end)
                        if gOk and PalApi.IsSafe(guild) then
                            local gid = ExtractGuidFromGetters(guild, {
                                function() return guild:GetId() end,
                                function() return guild.Id end,
                                function() return guild.GroupId end,
                            })
                            if gid ~= "" then
                                return gid
                            end
                        end
                    end
                end

                local gid = ExtractGuidFromGetters(ps, {
                    function() return ps:GetPlayerGroupId() end,
                    function() return ps:GetGroupId() end,
                    function() return ps.PlayerGroupId end,
                    function() return ps.GroupId end,
                })
                if gid ~= "" then
                    return gid
                end
            end

            -- Path 2: Local Pawn -> CharacterParameterComponent -> IndividualParameter -> GroupId
            local pawnOk, pawn = pcall(function() return pc:K2_GetPawn() end)
            if not (pawnOk and PalApi.IsSafe(pawn)) then
                pawnOk, pawn = pcall(function() return pc.Pawn end)
            end
            if pawnOk and PalApi.IsSafe(pawn) then
                local cpOk, cpc = pcall(function() return pawn.CharacterParameterComponent end)
                if cpOk and PalApi.IsSafe(cpc) then
                    local ipOk, ip = pcall(function() return cpc.IndividualParameter end)
                    if ipOk and PalApi.IsSafe(ip) then
                        local gid = ExtractGuidFromGetters(ip, {
                            function() return ip:GetGroupId() end,
                            function() return ip.SaveParameter.GroupId end,
                        })
                        if gid ~= "" then
                            return gid
                        end
                    end
                end
            end
        end
    end
    return ""
end

return PalApi
