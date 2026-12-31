#pragma once

#include <array>

namespace Sonne
{

namespace Str
{
    inline constexpr char const *Ready               = "Ready";
    inline constexpr char const *ScanningRegions     = "Scanning writable memory regions…";
    inline constexpr char const *InitialScanDone     = "Initial scan complete.";
    inline constexpr char const *NoCandidates        = "No candidates to filter.";
    inline constexpr char const *UseSameSize         = "Use the same size as the initial scan.";
    inline constexpr char const *CheckingCandidates  = "Checking which candidates have the new value…";
    inline constexpr char const *FilterDonePrefix    = "Filter complete: ";
    inline constexpr char const *FilterDoneSuffix    = " address(es) match the new value.";
    inline constexpr char const *SavedCountPrefix    = "Addresses saved this session: ";
    inline constexpr char const *StartingNewScan     = "Starting new scan…";
    inline constexpr char const *ErrEnterValue       = "Enter a value and choose the size: 1, 2, 4 or 8 bytes.";
    inline constexpr char const *ErrBadFloat32       = "Invalid float32 value.";
    inline constexpr char const *ErrBadFloat64       = "Invalid float64 value.";
    inline constexpr char const *ErrFloatSize        = "Floating point requires a size of 4 or 8 bytes.";
    inline constexpr char const *ErrBadSigned        = "Invalid signed integer.";
    inline constexpr char const *ErrSignedRange      = "The signed value does not fit in the chosen size.";
    inline constexpr char const *ErrBadUnsigned      = "Invalid unsigned integer.";
    inline constexpr char const *ErrUnsignedRange    = "The unsigned value does not fit in the chosen size.";
    inline constexpr char const *WindowTitle         = "Sonne - Memory Scanner";
    inline constexpr char const *Subtitle            = "Scans and edits the memory of this process";
    inline constexpr char const *LabelValue          = "Value";
    inline constexpr char const *LabelInterpretation = "Interpretation";
    inline constexpr char const *LabelSize           = "Size";
    inline constexpr char const *KindSigned          = "Signed integer";
    inline constexpr char const *KindUnsigned        = "Unsigned integer";
    inline constexpr char const *KindFloat           = "Floating point";
    inline constexpr char const *LabelSizeBytes      = "Size (bytes)";
    inline constexpr char const *KindSignedShort     = "Signed";
    inline constexpr char const *KindUnsignedShort   = "Unsigned";
    inline constexpr char const *KindFloatShort      = "Float";
    inline constexpr char const *BtnNewScan          = "New scan";
    inline constexpr char const *BtnFilter           = "Filter: keep addresses equal to the new value";
    inline constexpr char const *BtnFilterShort      = "Keep equal to the new value";
    inline constexpr char const *BtnSaveAll          = "Save all results";
    inline constexpr char const *BtnSave             = "Save";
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

    inline constexpr std::array<char const *, 4> SizeNames{"1 byte", "2 bytes", "4 bytes", "8 bytes"};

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
