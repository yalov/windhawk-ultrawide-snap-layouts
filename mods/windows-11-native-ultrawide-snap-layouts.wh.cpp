// ==WindhawkMod==
// @id           windows-11-native-ultrawide-snap-layouts
// @name         Windows 11 Native Ultrawide Snap Layouts
// @description  Adds 4x1, 2+1+2 and two-row Snap Layouts and lets you hide Windows 11 defaults
// @version      0.2.0
// @author       Lazar Krstic
// @github       https://github.com/krsticlazar
// @license      MIT
// @include      explorer.exe
// @architecture x86-64
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Windows 11 Native Ultrawide Snap Layouts

Adds extra grid layouts to the **native** Windows 11 Snap Layouts, aimed at
ultrawide monitors (for example 3440 x 1440):

| Layout    | Zones |
|-----------|-------|
| 1 x 2     | two equal, full-width rows |
| 4 x 1     | four equal columns |
| 2 + 1 + 2 | left and right columns split into top/bottom halves, full-height middle column (five zones) |

These are real Windows Snap Layouts, not an overlay. They appear in the
**Snap Bar** (drag a window to the top of the screen), the **maximize button
flyout** and **Win+Z**. When enabled, **1 x 2** is the first layout.
Windows may show suggested groups of apps ahead of the layouts. Turn on
**Hide Windows app suggestions** to put **1 x 2** in the top-left corner.
All built-in layouts and suggestions stay visible by default.

Under **Settings → Default Windows 11 layouts**, choose which of the six
built-in layouts to hide. On displays where Windows already offers two
rows, the mod reuses that layout. To hide it there, turn off **1 x 2**
and select **Hide two equal columns (50/50)**.

Windows only snaps to zones that touch at least two edges of the screen. A
3 x 2 grid can't work natively because its middle cells touch only one edge;
2 + 1 + 2 keeps the split side columns and uses a full-height middle column.

Disable the original *Windows 11 Native Four Column Snap Layout* mod before
enabling this one; both hook the same functions.

## Compatibility

Relies on private `SnapLayout.dll` symbols. If a Windows update changes them,
the mod leaves the native layouts untouched (or Windhawk refuses to load it).

Version 0.1.0 was tested in Explorer on Windows 11 build 26300.10248 (x86-64).
Version 0.2.0 was checked against native layouts from SnapLayout.dll 2610.28001.0.0.
ARM64 is not supported.

## Credits

Based on *Windows 11 Native Four Column Snap Layout* by
[Hoffelhas](https://github.com/Hoffelhas) (MIT).
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- enable1x2: true
  $name: Enable 1 x 2 layout
  $description: Show equal top and bottom halves first, even when defaults are hidden
- enable4x1: true
  $name: Enable 4 x 1 layout
  $description: Four equal vertical columns
- enable212: true
  $name: Enable 2 + 1 + 2 layout
  $description: >-
    Left and right columns split into top and bottom halves, with a
    full-height middle column (five zones)
- hideAppSuggestions: false
  $name: Hide Windows app suggestions
  $description: Hide the cards with app icons before the layouts in the flyout and Snap Bar.
- defaultLayouts:
  - hideEqualSplit: false
    $name: Hide two equal columns (50/50)
    $description: In portrait, this hides two equal rows unless 1 x 2 is enabled.
  - hideUnequalSplit: false
    $name: Hide two columns with a wider left side
    $description: The split varies by screen size. In portrait, the top row is taller.
  - hideThirds: false
    $name: Hide three equal columns
    $description: In portrait, this hides three equal rows.
  - hideSideStack: false
    $name: Hide one pane on the left and two stacked on the right
    $description: In portrait, one pane spans the top and two sit side by side below.
  - hideQuad: false
    $name: Hide four equal panes (2 x 2 grid)
  - hideWideCenter: false
    $name: Hide three columns with a wider center
    $description: In portrait, the middle row is taller than the top and bottom rows.
  $name: Default Windows 11 layouts
*/
// ==/WindhawkModSettings==

#include <windhawk_utils.h>

#include <algorithm>
#include <atomic>

namespace {
constexpr SIZE_T kSnapLayoutSize = 0x50, kSnapZoneSize = 0x38;
enum : SIZE_T {
    kLayoutColumns = 0x20, kLayoutRows = 0x24, kLayoutZones = 0x28,
    kLayoutColumnGaps = 0x40, kLayoutRowGaps = 0x44,
};
enum : SIZE_T {
    kZoneOriginColumn = 0x20, kZoneOriginRow = 0x24, kZoneColumnSpan = 0x28,
    kZoneRowSpan = 0x2C, kZoneGridUnitType = 0x30,
};

constexpr SIZE_T kMaxReasonableLayoutCount = 32;
constexpr SIZE_T kMaxReasonableZoneCount = 16;

constexpr int kAdditionalLayoutRowHeight = 78;

struct RawVector {
    void* first;
    void* last;
    void* end;
};

struct ZoneSpec {
    unsigned int column, row, columnSpan, rowSpan;
    const wchar_t* name;
};

struct LayoutSpec {
    unsigned int columns, rows;
    const wchar_t* setting;
    const ZoneSpec* zones;
    unsigned int zoneCount;
    bool showFirst = false;
};

constexpr ZoneSpec kQuadZones[] = {
    {0, 0, 1, 1}, {1, 0, 1, 1}, {0, 1, 1, 1}, {1, 1, 1, 1}};
constexpr LayoutSpec kQuad = {2, 2, nullptr, kQuadZones, 4};

constexpr ZoneSpec kHalvesZones[] = {{0, 0, 1, 1}, {1, 0, 1, 1}};
constexpr LayoutSpec kHalves = {2, 1, nullptr, kHalvesZones, 2};

constexpr ZoneSpec k1x2Zones[] = {
    {0, 0, 1, 1, L"TopHalfZone"}, {0, 1, 1, 1, L"BottomHalfZone"}};

constexpr ZoneSpec k4x1Zones[] = {
    {0, 0, 1, 1}, {1, 0, 1, 1}, {2, 0, 1, 1}, {3, 0, 1, 1}};

constexpr ZoneSpec k212Zones[] = {
    {0, 0, 1, 1, L"TopLeftQuarterZone"},
    {1, 0, 1, 2, L"CenterThirdZone"},
    {2, 0, 1, 1, L"TopRightQuarterZone"},
    {0, 1, 1, 1, L"BottomLeftQuarterZone"},
    {2, 1, 1, 1, L"BottomRightQuarterZone"}};

constexpr LayoutSpec kGrids[] = {
    {1, 2, L"enable1x2", k1x2Zones, ARRAYSIZE(k1x2Zones), true},
    {4, 1, L"enable4x1", k4x1Zones, ARRAYSIZE(k4x1Zones)},
    {3, 2, L"enable212", k212Zones, ARRAYSIZE(k212Zones)}};
constexpr bool LayoutsFit() {
    for (const LayoutSpec& spec : kGrids) {
        if (spec.zoneCount > kMaxReasonableZoneCount) {
            return false;
        }
        for (unsigned int i = 0; i < spec.zoneCount; i++) {
            if (spec.zoneCount != 4 && !spec.zones[i].name) {
                return false;
            }
        }
    }
    return true;
}
static_assert(LayoutsFit());

struct Settings {
    bool enabled[ARRAYSIZE(kGrids)];
    bool hideEqualSplit : 1;
    bool hideUnequalSplit : 1;
    bool hideThirds : 1;
    bool hideSideStack : 1;
    bool hideQuad : 1;
    bool hideWideCenter : 1;
    bool hideAppSuggestions : 1;
};
std::atomic<Settings> g_settings;

thread_local bool g_inSnapBarLoad = false;
thread_local bool g_snapBarCustomAdded = false;

thread_local SIZE_T g_flyoutLayoutsBefore = 0;
thread_local SIZE_T g_flyoutLayoutsAfter = 0;

thread_local void* g_layoutsAndSuggestionsVector = nullptr;
thread_local int g_layoutsAndSuggestionsCount = -1;

std::atomic<bool> g_snapLayoutHookClaimed{false};

RawVector* (*Layouts_Original)(void* thisPtr, RawVector* returnBuffer);
RawVector* (*SuggestedLayouts_Original)(void* thisPtr, RawVector* returnBuffer);
void* (*EmplaceLayout_Original)(void* vectorThis, const void* sourceLayout);
void (*LayoutAssign_Original)(RawVector* vectorThis, void* first, SIZE_T count);
void (*LayoutVectorDtor_Original)(RawVector* vectorThis);
void* (*SnapZoneCtor_Original)(void* thisPtr, const void* name,
                               const unsigned int* origin,
                               const unsigned int* span, int gridUnitType);
void (*SnapZoneDtor_Original)(void* thisPtr);
void (*ZoneAssign_Original)(void* vectorThis, void* first,
                            unsigned long long count);
HRESULT (*PickerHeight_Original)(void* thisPtr, int* value);
HRESULT (*LayoutsAndSuggestions_Original)(void* thisPtr, void** value);
HRESULT (*InspectableVectorSize_Original)(void* thisPtr, unsigned int* value);
void (*SnapBarLoadLayouts_Original)(void* thisPtr, double scale, int options,
                                    bool flag);
decltype(&LoadLibraryExW) LoadLibraryExW_Original;

SIZE_T GetVectorCount(const RawVector* vec, SIZE_T elementSize) {
    const auto first = reinterpret_cast<UINT_PTR>(vec->first);
    const auto last = reinterpret_cast<UINT_PTR>(vec->last);
    const auto end = reinterpret_cast<UINT_PTR>(vec->end);
    if (!first || last < first || end < last || (last - first) % elementSize ||
        (end - first) % elementSize) {
        return 0;
    }
    return (last - first) / elementSize;
}

unsigned int& U32(const void* base, SIZE_T offset) {
    return *(unsigned int*)((const BYTE*)base + offset);
}

RawVector* Zones(const void* layout) {
    return (RawVector*)((const BYTE*)layout + kLayoutZones);
}

bool MatchesSpec(const void* layout, const LayoutSpec& spec) {
    const SIZE_T zoneCount = GetVectorCount(Zones(layout), kSnapZoneSize);
    if (U32(layout, kLayoutColumns) != spec.columns ||
        U32(layout, kLayoutRows) != spec.rows || zoneCount != spec.zoneCount) {
        return false;
    }

    const BYTE* zoneFirst = (const BYTE*)Zones(layout)->first;
    bool used[kMaxReasonableZoneCount] = {};
    for (SIZE_T i = 0; i < zoneCount; i++) {
        const BYTE* zone = zoneFirst + i * kSnapZoneSize;
        bool found = false;
        for (unsigned int j = 0; j < spec.zoneCount && !found; j++) {
            const ZoneSpec& z = spec.zones[j];
            found = !used[j] && U32(zone, kZoneOriginColumn) == z.column &&
                    U32(zone, kZoneOriginRow) == z.row &&
                    U32(zone, kZoneColumnSpan) == z.columnSpan &&
                    U32(zone, kZoneRowSpan) == z.rowSpan;
            if (found) {
                used[j] = true;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

bool CanRebuildZones() {
    return SnapZoneCtor_Original && SnapZoneDtor_Original &&
           ZoneAssign_Original;
}

struct MsvcWString {
    union {
        wchar_t buffer[8];
        const wchar_t* pointer;
    };
    SIZE_T size, capacity;

    explicit MsvcWString(const wchar_t* s) : size(lstrlenW(s)) {
        if (size < 8) {
            for (SIZE_T i = 0; i <= size; i++) {
                buffer[i] = s[i];
            }
            capacity = 7;
        } else {
            pointer = s;
            capacity = size;
        }
    }
};
static_assert(sizeof(MsvcWString) == 0x20);

bool PatchToLayout(void* layout, const LayoutSpec& spec) {
    if (spec.zoneCount == 2) {
        // Transpose the native two-window split, including the preview gaps.
        if (!MatchesSpec(layout, kHalves) ||
            U32(layout, kLayoutColumnGaps) != 1 || U32(layout, kLayoutRowGaps)) {
            return false;
        }
        U32(layout, kLayoutColumnGaps) = 0;
        U32(layout, kLayoutRowGaps) = 1;
    } else if (!MatchesSpec(layout, kQuad)) {
        return false;
    }

    BYTE* zoneFirst = (BYTE*)Zones(layout)->first;

    if (spec.zoneCount != 4) {
        alignas(8) BYTE temp[kMaxReasonableZoneCount * kSnapZoneSize];
        const int gridUnitType = (int)U32(zoneFirst, kZoneGridUnitType);

        for (unsigned int i = 0; i < spec.zoneCount; i++) {
            const ZoneSpec& z = spec.zones[i];
            const MsvcWString name(z.name);
            const unsigned int origin[2] = {z.column, z.row};
            const unsigned int span[2] = {z.columnSpan, z.rowSpan};
            SnapZoneCtor_Original(temp + i * kSnapZoneSize, &name, origin, span,
                                  gridUnitType);
        }

        ZoneAssign_Original(Zones(layout), temp, spec.zoneCount);

        for (unsigned int i = 0; i < spec.zoneCount; i++) {
            SnapZoneDtor_Original(temp + i * kSnapZoneSize);
        }
    } else {
        for (unsigned int i = 0; i < 4; i++) {
            BYTE* zone = zoneFirst + i * kSnapZoneSize;
            U32(zone, kZoneOriginColumn) = spec.zones[i].column;
            U32(zone, kZoneOriginRow) = spec.zones[i].row;
            U32(zone, kZoneColumnSpan) = spec.zones[i].columnSpan;
            U32(zone, kZoneRowSpan) = spec.zones[i].rowSpan;
        }
    }

    U32(layout, kLayoutColumns) = spec.columns;
    U32(layout, kLayoutRows) = spec.rows;
    return MatchesSpec(layout, spec);
}

bool HideDefault(const void* layout, SIZE_T zones, const Settings& settings) {
    const unsigned int columns = U32(layout, kLayoutColumns);
    const unsigned int rows = U32(layout, kLayoutRows);
    if (columns == 2 && rows == 2) {
        return (zones == 3 && settings.hideSideStack) ||
               (settings.hideQuad && MatchesSpec(layout, kQuad));
    }

    // Windows varies the split ratios and order with the available work area.
    if (columns == 1 || rows == 1) {
        const unsigned int units = columns == 1 ? rows : columns;
        if (zones == 2) {
            return units == 2 ? settings.hideEqualSplit
                              : settings.hideUnequalSplit;
        }
        if (zones == 3) {
            return units == 3 ? settings.hideThirds : settings.hideWideCenter;
        }
    }
    return false;
}

// Return whether we added any custom layouts during this call.
bool ApplyLayoutSettings(RawVector* vec, bool addCustom) {
    const SIZE_T count = GetVectorCount(vec, kSnapLayoutSize);
    if (!count || count > kMaxReasonableLayoutCount ||
        !EmplaceLayout_Original || !LayoutAssign_Original ||
        !LayoutVectorDtor_Original) {
        return false;
    }

    const Settings settings = g_settings.load();
    const void* quad = nullptr;
    const void* halves = nullptr;
    struct Entry {
        const void* source;
        const LayoutSpec* convertTo;
    };
    Entry entries[kMaxReasonableLayoutCount];
    SIZE_T total = 0;
    SIZE_T firstIndex = 0;
    bool present[ARRAYSIZE(kGrids)] = {};
    for (SIZE_T i = 0; i < count; i++) {
        const BYTE* layout = (const BYTE*)vec->first + i * kSnapLayoutSize;
        const SIZE_T zones = GetVectorCount(Zones(layout), kSnapZoneSize);
        if (!zones || zones > kMaxReasonableZoneCount ||
            !U32(layout, kLayoutColumns) || !U32(layout, kLayoutRows)) {
            return false;
        }
        if (MatchesSpec(layout, kQuad)) {
            quad = layout;
        }
        if (MatchesSpec(layout, kHalves)) {
            halves = layout;
        }

        // Reuse the portrait 1 x 2 split even if the default split is hidden.
        bool keep = !HideDefault(layout, zones, settings);
        for (SIZE_T g = 0; g < ARRAYSIZE(kGrids); g++) {
            if (settings.enabled[g] && MatchesSpec(layout, kGrids[g])) {
                if (kGrids[g].showFirst) {
                    firstIndex = total;
                }
                present[g] = true;
                keep = true;
            }
        }
        if (keep) {
            entries[total++] = {layout, nullptr};
        }
    }

    const SIZE_T kept = total;
    for (SIZE_T g = 0; addCustom && g < ARRAYSIZE(kGrids); g++) {
        const LayoutSpec& grid = kGrids[g];
        const void* source = grid.zoneCount == 2 ? halves : quad;
        if (!settings.enabled[g] || present[g] || !source ||
            (grid.zoneCount != 4 && !CanRebuildZones())) {
            continue;
        }
        if (total == ARRAYSIZE(entries)) {
            return false;
        }
        if (grid.showFirst) {
            firstIndex = total;
        }
        entries[total++] = {source, &grid};
    }
    if (firstIndex) {
        std::rotate(entries, entries + firstIndex, entries + firstIndex + 1);
    } else if (kept == count && total == count) {
        return false;
    }

    // Stage copies so a hidden layout can still serve as a template, and
    // leave the returned vector intact if conversion or validation fails.
    struct StagedLayouts {
        RawVector layouts{};
        ~StagedLayouts() { LayoutVectorDtor_Original(&layouts); }
    } staged;
    for (SIZE_T i = 0; i < total; i++) {
        const Entry& entry = entries[i];
        void* clone = EmplaceLayout_Original(&staged.layouts, entry.source);
        if (!clone || clone != (BYTE*)staged.layouts.last - kSnapLayoutSize) {
            return false;
        }
        if (entry.convertTo && !PatchToLayout(clone, *entry.convertTo)) {
            Wh_Log(L"Failed to convert cloned layout (%s)",
                   entry.convertTo->setting);
            return false;
        }
    }
    if (GetVectorCount(&staged.layouts, kSnapLayoutSize) != total) {
        return false;
    }
    LayoutAssign_Original(vec, staged.layouts.first, total);
    return total > kept;
}

RawVector* Layouts_Hook(void* thisPtr, RawVector* returnBuffer) {
    RawVector* result = Layouts_Original(thisPtr, returnBuffer);
    if (!result) {
        return result;
    }

    if (g_inSnapBarLoad) {
        if (ApplyLayoutSettings(result, !g_snapBarCustomAdded)) {
            g_snapBarCustomAdded = true;
        }
        return result;
    }

    g_layoutsAndSuggestionsCount = -1;
    g_flyoutLayoutsBefore = GetVectorCount(result, kSnapLayoutSize);
    ApplyLayoutSettings(result, true);
    g_flyoutLayoutsAfter = GetVectorCount(result, kSnapLayoutSize);
    return result;
}

RawVector* SuggestedLayouts_Hook(void* thisPtr, RawVector* returnBuffer) {
    RawVector* result = SuggestedLayouts_Original(thisPtr, returnBuffer);
    if (!result || result != returnBuffer || !LayoutAssign_Original ||
        !g_settings.load().hideAppSuggestions) {
        return result;
    }

    // Both pickers build app groups from this copy. An empty range lets
    // Windows refresh the suggestion list and calculate its own height.
    const SIZE_T count = GetVectorCount(result, kSnapLayoutSize);
    if (count && count <= kMaxReasonableLayoutCount) {
        LayoutAssign_Original(result, nullptr, 0);
    }
    return result;
}

HRESULT LayoutsAndSuggestions_Hook(void* thisPtr, void** value) {
    const HRESULT hr = LayoutsAndSuggestions_Original(thisPtr, value);
    if (SUCCEEDED(hr) && value && *value && !g_inSnapBarLoad) {
        g_layoutsAndSuggestionsVector = *value;
    }
    return hr;
}

HRESULT InspectableVectorSize_Hook(void* thisPtr, unsigned int* value) {
    const HRESULT hr = InspectableVectorSize_Original(thisPtr, value);
    if (SUCCEEDED(hr) && value && !g_inSnapBarLoad &&
        thisPtr == g_layoutsAndSuggestionsVector) {
        g_layoutsAndSuggestionsCount = static_cast<int>(*value);
    }
    return hr;
}

HRESULT PickerHeight_Hook(void* thisPtr, int* value) {
    const HRESULT hr = PickerHeight_Original(thisPtr, value);

    const SIZE_T perRow = g_flyoutLayoutsBefore == 4   ? 2
                          : g_flyoutLayoutsBefore == 6 ? 3
                                                       : 0;
    if (FAILED(hr) || !value || !perRow || g_layoutsAndSuggestionsCount <= 0 ||
        g_flyoutLayoutsBefore == g_flyoutLayoutsAfter) {
        return hr;
    }

    const SIZE_T after = static_cast<SIZE_T>(g_layoutsAndSuggestionsCount);
    if (after < g_flyoutLayoutsAfter) {
        return hr;
    }
    // Keep Windows' suggestions in both counts when calculating the row delta.
    const SIZE_T before = after - g_flyoutLayoutsAfter + g_flyoutLayoutsBefore;
    const int rowsAfter = static_cast<int>((after + perRow - 1) / perRow);
    const int rowsBefore = static_cast<int>((before + perRow - 1) / perRow);
    const int delta = (rowsAfter - rowsBefore) * kAdditionalLayoutRowHeight;
    if (*value > -delta) {
        *value += delta;
    }
    return hr;
}

void SnapBarLoadLayouts_Hook(void* thisPtr, double scale, int options,
                             bool flag) {
    struct Restore {
        bool inLoad = g_inSnapBarLoad, added = g_snapBarCustomAdded;
        ~Restore() {
            g_inSnapBarLoad = inLoad;
            g_snapBarCustomAdded = added;
        }
    } restore;
    g_inSnapBarLoad = true;
    g_snapBarCustomAdded = false;
    SnapBarLoadLayouts_Original(thisPtr, scale, options, flag);
}

bool HookSnapLayoutDll(bool applyHookOperations) {
    HMODULE module = GetModuleHandleW(L"SnapLayout.dll");
    bool expected = false;
    if (!module ||
        !g_snapLayoutHookClaimed.compare_exchange_strong(expected, true)) {
        return module != nullptr;
    }

    WindhawkUtils::SYMBOL_HOOK snapLayoutDllHooks[] = {
        {{LR"(public: class std::vector<struct SnapLayout,class std::allocator<struct SnapLayout> > __cdecl SnapModel::Layouts(void)const )"},
         &Layouts_Original, Layouts_Hook},
        {{LR"(public: class std::vector<struct SnapLayout,class std::allocator<struct SnapLayout> > __cdecl SnapModel::SuggestedLayouts(void)const )"},
         &SuggestedLayouts_Original, SuggestedLayouts_Hook, true},
        {{LR"(private: struct SnapLayout & __cdecl std::vector<struct SnapLayout,class std::allocator<struct SnapLayout> >::_Emplace_one_at_back<struct SnapLayout const &>(struct SnapLayout const &))"},
         &EmplaceLayout_Original},
        {{LR"(private: void __cdecl std::vector<struct SnapLayout,class std::allocator<struct SnapLayout> >::_Assign_counted_range<struct SnapLayout *>(struct SnapLayout *,unsigned __int64))"},
         &LayoutAssign_Original},
        {{LR"(public: __cdecl std::vector<struct SnapLayout,class std::allocator<struct SnapLayout> >::~vector<struct SnapLayout,class std::allocator<struct SnapLayout> >(void))"},
         &LayoutVectorDtor_Original},
        {{LR"(public: __cdecl SnapZone::SnapZone(class std::basic_string<wchar_t,struct std::char_traits<wchar_t>,class std::allocator<wchar_t> > const &,struct Origin const &,struct Span const &,enum winrt::Windows::UI::Xaml::GridUnitType))"},
         &SnapZoneCtor_Original, nullptr, true},
        {{LR"(public: __cdecl SnapZone::~SnapZone(void))"},
         &SnapZoneDtor_Original, nullptr, true},
        {{LR"(private: void __cdecl std::vector<struct SnapZone,class std::allocator<struct SnapZone> >::_Assign_counted_range<struct SnapZone *>(struct SnapZone *,unsigned __int64))"},
         &ZoneAssign_Original, nullptr, true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::SnapLayout::implementation::SnapLayoutPickerViewModel,struct winrt::SnapLayout::ISnapLayoutPickerViewModel>::get_PickerHeight(int *))"},
         &PickerHeight_Original, PickerHeight_Hook, true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::SnapLayout::implementation::SnapLayoutPickerViewModel,struct winrt::SnapLayout::ISnapLayoutPickerViewModel>::get_LayoutsAndSuggestions(void * *))"},
         &LayoutsAndSuggestions_Original, LayoutsAndSuggestions_Hook, true},
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::impl::inspectable_observable_vector<class std::vector<struct winrt::Windows::Foundation::IInspectable,class std::allocator<struct winrt::Windows::Foundation::IInspectable> >,struct winrt::impl::single_threaded_collection_base>,struct winrt::Windows::Foundation::Collections::IVector<struct winrt::Windows::Foundation::IInspectable> >::get_Size(unsigned int *))"},
         &InspectableVectorSize_Original, InspectableVectorSize_Hook, true},
        {{LR"(public: void __cdecl winrt::SnapLayout::implementation::SnapBarViewModel::LoadLayouts(double,enum winrt::SnapLayout::SnapModelOptions,bool))"},
         &SnapBarLoadLayouts_Original, SnapBarLoadLayouts_Hook},
    };

    if (!WindhawkUtils::HookSymbols(module, snapLayoutDllHooks,
                                    ARRAYSIZE(snapLayoutDllHooks))) {
        Wh_Log(L"Failed to resolve one or more required SnapLayout.dll symbols");
        return false;
    }

    Wh_Log(L"SnapLayout.dll symbols resolved; zone helpers %s",
           CanRebuildZones() ? L"available"
                             : L"missing (2+1+2 and 1x2 disabled)");
    if (!SuggestedLayouts_Original) {
        Wh_Log(L"SuggestedLayouts unavailable, app suggestions unchanged");
    }

    if (applyHookOperations && !Wh_ApplyHookOperations()) {
        Wh_Log(L"Failed to apply SnapLayout.dll hook operations");
        return false;
    }
    return true;
}

HMODULE WINAPI LoadLibraryExW_Hook(LPCWSTR lpLibFileName, HANDLE hFile,
                                   DWORD dwFlags) {
    HMODULE module = LoadLibraryExW_Original(lpLibFileName, hFile, dwFlags);
    if (module && !g_snapLayoutHookClaimed) {
        HookSnapLayoutDll(true);
    }
    return module;
}

void LoadSettings() {
    Settings settings{};
    for (SIZE_T i = 0; i < ARRAYSIZE(kGrids); i++) {
        settings.enabled[i] = Wh_GetIntSetting(kGrids[i].setting) != 0;
    }
    settings.hideAppSuggestions = Wh_GetIntSetting(L"hideAppSuggestions") != 0;
    settings.hideEqualSplit =
        Wh_GetIntSetting(L"defaultLayouts.hideEqualSplit") != 0;
    settings.hideUnequalSplit =
        Wh_GetIntSetting(L"defaultLayouts.hideUnequalSplit") != 0;
    settings.hideThirds = Wh_GetIntSetting(L"defaultLayouts.hideThirds") != 0;
    settings.hideSideStack =
        Wh_GetIntSetting(L"defaultLayouts.hideSideStack") != 0;
    settings.hideQuad = Wh_GetIntSetting(L"defaultLayouts.hideQuad") != 0;
    settings.hideWideCenter =
        Wh_GetIntSetting(L"defaultLayouts.hideWideCenter") != 0;
    g_settings.store(settings);
}

}

BOOL Wh_ModInit() {
#if defined(_M_ARM64) || defined(__aarch64__)
    Wh_Log(L"ARM64 is not supported by this mod");
    return FALSE;
#endif

    Wh_Log(L">");
    LoadSettings();

    if (GetModuleHandleW(L"SnapLayout.dll")) {
        return HookSnapLayoutDll(false);
    }

    auto pLoadLibraryExW = reinterpret_cast<decltype(&LoadLibraryExW)>(
        GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "LoadLibraryExW"));
    if (!pLoadLibraryExW ||
        !WindhawkUtils::SetFunctionHook(pLoadLibraryExW, LoadLibraryExW_Hook,
                                        &LoadLibraryExW_Original)) {
        Wh_Log(L"Failed to hook kernelbase!LoadLibraryExW");
        return FALSE;
    }

    Wh_Log(L"SnapLayout.dll isn't loaded yet; waiting for Windows to load it");
    return TRUE;
}

void Wh_ModAfterInit() {
    HookSnapLayoutDll(true);
}

void Wh_ModSettingsChanged() {
    LoadSettings();
}
