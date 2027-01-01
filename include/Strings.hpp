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
    inline constexpr char const *BtnNewScan          = "New scan";
    inline constexpr char const *BtnFilter           = "Filter";
    inline constexpr char const *BtnSaveAll          = "Save all";
    inline constexpr char const *BtnRemoveAll        = "Remove all";
    inline constexpr char const *BtnWrite            = "Write";
    inline constexpr char const *BtnCancel           = "Cancel";
    inline constexpr char const *TabResults          = "Results";
    inline constexpr char const *TabSaved            = "Saved";
    inline constexpr char const *TabScan             = "Scan";
    inline constexpr char const *Unreadable          = "[unreadable]";

    inline constexpr char const *TabFixed            = "Fixed";
    inline constexpr char const *BtnFind             = "New search";
    inline constexpr char const *BtnStop             = "Stop";
    inline constexpr char const *ChooseBase          = "Choose a saved one";
    inline constexpr char const *NoSaved             = "Save an address first";
    inline constexpr char const *FixedHelp           = "Choose a saved address, and Sonne looks for a fixed one that leads to it.";
    inline constexpr char const *FixedNext           = "Right ones: run the game again, scan and save the value, choose it here and tap Filter.";
    inline constexpr char const *PointerScanning     = "Looking for pointers…";
    inline constexpr char const *PointersFound       = "fixed address(es) found.";
    inline constexpr char const *NoPointers          = "No fixed address leads there.";
    inline constexpr char const *NoneLeadsThere      = "None leads there: nothing was removed.";
    inline constexpr char const *LabelBase           = "Base";
    inline constexpr char const *BadPointer          = "[the pointer leads nowhere]";
    inline constexpr char const *FixedLoaded         = "fixed address(es) of this app.";
    inline constexpr char const *ErrFixedFile        = "Could not write the file of the fixed ones.";
    inline constexpr char const *NotLoaded           = "[library not loaded]";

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
} // namespace Str

} // namespace Sonne
