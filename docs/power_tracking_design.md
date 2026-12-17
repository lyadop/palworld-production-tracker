# Power Tracking Integration Design

Design notes and runtime findings for integrating **base-camp electricity generation tracking** into Production Tracker (`LoggingTracker`) seamlessly alongside existing resource categories (`logging_mining`, `smelting`, `milling_crushing`).

---

## 1. Goal & Integration Direction

- Integrate electricity as a first-class tracked resource so it appears naturally in the **Mini HUD**, **Full Dashboard** cards, **time-series graphs**, **per-base / total views**, and **multiplayer sync** without introducing a separate disconnected UI panel.
- Preserve the existing read-only UE4SS Lua -> C++ in-memory bridge (`LoggingTracker_PushMetric`) and `SyncCodec` (`v1`) wire pipeline so Co-op and Dedicated Server sync work out of the box.

---

## 2. Verified Palworld UE5 Runtime Findings

Captured via live UE4SS reflection and 2-second interval sampling on a base with active generators and consumers (2026-12-17).

### 2.1 `PalMapObjectGenerateEnergyModel` (Generators)

- **Key Properties**
  - `StoredEnergyAmount` (`FloatProperty`): Current stored energy in the generator.
  - `MaxEnergyStorage` (`FloatProperty`): Maximum capacity (observed `1,000,000.0`).
  - `ConsumeEnergySpeed` (`FloatProperty`): Active drain rate from this generator in **energy/sec** (observed `3,800.0/s`).
  - `GenerateEnergyRateByWorker` (`FloatProperty`): Worker generation multiplier (observed `3.0`).
  - `EnergyType` (`EnumProperty`): `1` = Electricity.
  - `bOverHeatCoolingInProgress` (`BoolProperty`): Cooling/overheat state (e.g., high-tier generators).
  - `bDisposed` (`BoolProperty`): Set `true` when dismantled/destroyed.
- **Key Methods (including `PalMapObjectConcreteModelBase`)**
  - `GetStoredEnergyAmount()`, `GetMaxEnergyStorage()`, `GetEnergyType()`
  - `TryGetMapObjectId()`, `GetBaseCampIdBelongTo()`
  - `OnRep_StoredEnergyAmount`, `OnUpdateStoredEnergyAmountDelegate`

### 2.2 `PalMapObjectEnergyModule` (Power-Consuming Structures)

- **Key Properties**
  - `EnergyType` (`EnumProperty`): `1` = Electricity, `0` = None.
  - `ConsumeEnergySpeed` (`FloatProperty`): Rated maximum consumption per second (observed `300`, `500`, `800`, `1500`, `2000`, `3000`).
  - `CurrentConsumeEnergySpeed` (`FloatProperty`): Current active draw per second (`0.0` when idle).
  - `CurrentState` (`EnumProperty`): `1` = Powered, `0` = Unpowered / Outage.
  - `bRequiredConsumeEnergy` (`BoolProperty`): Whether the structure currently demands power.

### 2.3 `PalBaseCampModuleEnergy` (Per-Base Energy Module)

- **Key Properties**
  - `OwnerBaseCampId` (`FGuid`): Owning base camp GUID.
  - `FunctionArray` (`ArrayProperty`)

### 2.4 Observed Charge / Discharge Behavior

- **Steady Discharge**: With `ConsumeEnergySpeed = 3,800.0/s`, `StoredEnergyAmount` dropped by `~7,419 - 7,880` every 2 seconds (matching `-ConsumeEnergySpeed * dt`).
- **Active Pal Charging**: Over 6 seconds, `StoredEnergyAmount` rose from `738,393` -> `786,922` -> `892,654` -> `993,323` (~`+50,000/s` net, or **`~54,000 - 56,700/s` gross generation** after accounting for `3,800/s` concurrent draw).
- **Full Cap**: Upon reaching `MaxEnergyStorage` (100%), the Electric Pal stopped charging and normal discharge resumed.

---

## 3. Production Calculation Formula

Because the engine directly exposes `ConsumeEnergySpeed` on `PalMapObjectGenerateEnergyModel`, gross generation can be separated accurately from concurrent consumption over tick interval `dt`:

```text
net_delta = curr_stored - prev_stored
consumed  = ConsumeEnergySpeed * dt
generated = max(0, net_delta + consumed)
```

- **Float Jitter Guard**: During pure discharge (`net_delta <= 0`), small `dt` vs engine-tick rounding can leave a tiny positive residual in `net_delta + consumed`. Apply a small epsilon (e.g., treat `generated = 0` when `net_delta <= 0` and `net_delta + consumed < epsilon`) to avoid false micro-generation noise.
- **Baseline Registration**: On first observation of a generator (world load or newly built), record `prev_stored` as baseline with `generated = 0` to prevent startup spikes.

---

## 4. Implemented Pipeline Integration (Option 1 + Option 4)

### 4.1 Row Schema Mapping (Compatible with Existing `SyncCodec` v1)

Reuses the exact metric row fields already sent to `LoggingTracker_PushMetric` and `SyncCodec.Encode` with two items under `facility_category = "power"` and `map_object_id = "PowerGrid"`:

| Existing Field | `PowerGen` (`전력 생산`) | `PowerUse` (`전력 소비`) |
| :--- | :--- | :--- |
| `base_camp_id` | `GetBaseCampIdBelongTo()` GUID | `GetBaseCampIdBelongTo()` GUID |
| `facility_category` | `"power"` | `"power"` |
| `map_object_id` | `"PowerGrid"` | `"PowerGrid"` |
| `item_id` | `"PowerGen"` | `"PowerUse"` |
| `current_stock` | Summed `StoredEnergyAmount` (storage) | Summed `ConsumeEnergySpeed` (active load/s) |
| `produced_delta` | Gross `generated` over tick `dt` | `consumed` over tick `dt` |
| `produced_total` | Cumulative generated energy | Cumulative consumed energy |
| `rate_per_sec` | `generated / dt` | `consumed / dt` |

### 4.2 Lua Collector (`Scripts/`)

- **`Scripts/pal_api.lua`**: `PalApi.ScanEnergyGenerators()` scans `PalMapObjectGenerateEnergyModel` (`EnergyType == 1`, `not bDisposed`) and extracts `baseCampId`, `mapObjectId`, `stored`, `maxStorage`, and `consumeSpeed`.
- **`Scripts/tracker.lua`**: `Tracker:ObserveGenerators(snapshots, nowSec)` tracks per-generator state, filters pure-discharge float jitter, archives totals on dismantle, and emits aggregated `PowerGen` and `PowerUse` rows in `Flush()`.
- **`Scripts/config.lua`**: `TRACK_POWER_GENERATION = true` controls Lua-side collection.

### 4.3 C++ Overlay, Opt-In Visibility, Ordering & Plot Behavior (`cpp/src/` & `assets/icons/`)

- **Opt-In Setting (Default Off)**: `DashboardSettings::show_power` (`show_power=0` in `logs/dashboard_settings.ini`) defaults to `false`. Enabling **Settings -> Power Tracking -> Show Power Metrics (Gen / Use)** exposes the `power` category in the Facility filter, KPI cards, Mini HUD, Summary Table, CSV export, and plot.
- **Dashboard & HUD Ordering**:
  - **Dashboard**: Power cards sort after active regular resources (and before idle resources when idle demotion is enabled), preventing large energy rates from displacing regular resource rankings.
  - **Mini HUD**: When capped by `hud_max_items` (e.g., 10 items), the trailing slots (slots 9 and 10) are reserved for `PowerGen` and `PowerUse` so power metrics stay visible alongside the top regular resources.
- **Plot Visibility**: Under `Facility = All`, power series are hidden from the plot by default so regular resource curves remain clean; selecting `Facility = power` or clicking the `PowerGen` / `PowerUse` card renders the dedicated power plot.
- **Compact Formatting & Icons**: Power cards, Mini HUD rows, and table cells use compact `K` / `M` suffixes (`assets/icons/PowerGen.png`, `assets/icons/PowerUse.png`).

---

## 5. Future Follow-Up Checks

1. **Accumulators (`PowerStorage`) Verification**: Verify in-game whether placed Accumulators also instantiate `PalMapObjectGenerateEnergyModel` or require a separate model class scan.
2. **Optional Outage / Storage % Context**: Consider surfacing `MaxEnergyStorage` percentage or `PalMapObjectEnergyModule.CurrentState == 0` outage counts if users request grid-health alerts beyond `PowerGen` / `PowerUse`.
