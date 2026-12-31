#pragma once

namespace Sonne
{

namespace Str
{
    inline constexpr char const *Ready               = "Ready";
    inline constexpr char const *ScanningRegions     = "Scanning writable memory regions…";
    inline constexpr char const *InitialScanDone     = "address(es) found.";
    inline constexpr char const *NoCandidates        = "No candidates to filter.";
    inline constexpr char const *UseSameSize         = "Use a type of the same size as the initial scan.";
    inline constexpr char const *CheckingCandidates  = "Checking which candidates have the new value…";
    inline constexpr char const *FilterDonePrefix    = "Filter: ";
    inline constexpr char const *FilterDoneSuffix    = " address(es) left.";
    inline constexpr char const *SavedCountPrefix    = "Addresses saved this session: ";
    inline constexpr char const *StartingNewScan     = "Starting new scan…";
    inline constexpr char const *ErrEnterValue       = "Enter a value.";
    inline constexpr char const *ErrBadFloat32       = "Invalid float32 value.";
    inline constexpr char const *ErrBadFloat64       = "Invalid float64 value.";
    inline constexpr char const *ErrFloatSize        = "Floating point requires a size of 4 or 8 bytes.";
    inline constexpr char const *ErrBadSigned        = "Invalid signed integer.";
    inline constexpr char const *ErrSignedRange      = "The signed value does not fit in the chosen type.";
    inline constexpr char const *ErrBadUnsigned      = "Invalid unsigned integer.";
    inline constexpr char const *ErrUnsignedRange    = "The unsigned value does not fit in the chosen type.";
    inline constexpr char const *WindowTitle         = "Sonne";
    inline constexpr char const *Subtitle            = "Scans and edits the memory of this process";
    inline constexpr char const *LabelValue          = "Value";
    inline constexpr char const *BtnNewScan          = "New scan";
    inline constexpr char const *BtnFilter           = "Filter: keep addresses equal to the new value";
    inline constexpr char const *BtnFilterShort      = "Filter";
    inline constexpr char const *BtnSaveAll          = "Save all results";
    inline constexpr char const *BtnSaveAllShort     = "Save all";
    inline constexpr char const *BtnSave             = "Save";
    inline constexpr char const *LabelType           = "Value type";
    inline constexpr char const *LabelFrozen         = "Frozen";
    inline constexpr char const *BtnEdit             = "Edit";
    inline constexpr char const *BtnWrite            = "Write";
    inline constexpr char const *BtnCancel           = "Cancel";
    inline constexpr char const *BtnSetValue         = "Set to Value";
    inline constexpr char const *BtnRemove           = "Remove";
    inline constexpr char const *TabResults          = "Results";
    inline constexpr char const *TabSaved            = "Saved";
    inline constexpr char const *TabScan             = "Scan";
    inline constexpr char const *Processing          = " (processing)";
    inline constexpr char const *Unreadable          = "[unreadable]";

    // Keypad keys (also compared by name in the click handler)
    inline constexpr char const *KeyDel   = "Del";
    inline constexpr char const *KeyClear = "Clear";
    inline constexpr char const *KeyHex   = "Hex";
    inline constexpr char const *Key00    = "00";

    inline constexpr char const *KeypadKeys[4][4] = {
        {"1", "2", "3", KeyDel},
        {"4", "5", "6", "-"},
        {"7", "8", "9", "."},
        {"0", Key00, KeyClear, KeyHex}};

    // ImGui widget IDs
    inline constexpr char const *IdTabs       = "scanner-tabs";
    inline constexpr char const *IdResultList = "result-list";
    inline constexpr char const *IdSavedList  = "saved-list";

    // Log messages (LogInitFailedFmt is used with std::format)
    inline constexpr char const *LogInitFailedFmt = "overlay init failed: ctx={} window={} clientVersion={} surface={}x{}";
    inline constexpr char const *LogInitReady     = "overlay initialized, rendering frames";
} // namespace Str

} // namespace Sonne
