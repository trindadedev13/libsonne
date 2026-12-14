// NOTE: Vibecoded with manusAI
// ELF shared-library merger.
//
//   merger libmain.so libsonne.so [-o libmain_merged.so] [-q]
//
// Copies libsonne.so's loadable image, symbols and relocations into libmain.so.
// The Android system dependencies are retained; only the two ELF objects are
// combined.
//
// How it works
// ------------
//  1. The loadable image of the source library (all PT_LOAD segments, keeping
//     their original relative layout) is copied into the target as new
//     sections, one per group of 16 KiB pages with the same permissions.
//     Keeping the relative layout is what makes this safe:
//     every PC-relative reference inside the copied code stays valid, and the
//     whole image is translated by a single constant `delta`.
//  2. Dynamic symbols are appended to the target's .dynsym/.dynstr. Bionic's
//     version names (e.g. LIBC) and original weak/strong bindings are kept.
//  3. Dynamic relocations are appended with translated addresses/addends and
//     remapped symbol indices.
//  4. DT_INIT_ARRAY / DT_FINI_ARRAY are rebuilt as a combined array that runs
//     the target's and the merged constructors/destructors.
//  5. .eh_frame_hdr is regenerated so that the unwinder sees the FDEs of both
//     libraries (otherwise C++ exceptions thrown by merged code would not be
//     caught).
//  6. Missing DT_NEEDED entries are added and DT_FLAGS gets BIND_NOW:
//     the imported image carries the *old* contents of its PLT slots (pointers
//     to the PLT it had before the move), and only an eager pass over the PLT
//     relocations replaces them before the first call.
//
// libmain.so already uses TLS; it stays in place. libsonne.so itself has no
// TLS or text relocations. Its Android packed RELR entries are expanded to
// ordinary RELA entries in the output.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <print>
#include <string>
#include <unordered_map>
#include <vector>

#include <LIEF/ELF.hpp>

namespace fs = std::filesystem;

namespace
{

using LIEF::ELF::Binary;
using LIEF::ELF::Builder;
using LIEF::ELF::DynamicEntry;
using LIEF::ELF::DynamicEntryArray;
using LIEF::ELF::Relocation;
using LIEF::ELF::Section;
using LIEF::ELF::Segment;
using LIEF::ELF::Symbol;
using LIEF::ELF::SymbolVersion;

// Both supplied Android DSOs use 16 KiB PT_LOAD alignment. Keep new load
// segments aligned the same way (also valid on 4 KiB Android devices).
constexpr uint64_t kPageSize = 0x4000;

// Page permission bits used while rebuilding the image layout.
enum PagePerm : uint8_t
{
    kPermRead = 1u << 0,
    kPermWrite = 1u << 1,
    kPermExec = 1u << 2,
};

struct Options
{
    bool verbose = true;
    std::string output;
};

template <typename T>
constexpr T align_up(T value, T alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

template <typename T>
constexpr T align_down(T value, T alignment)
{
    return value & ~(alignment - 1);
}

/// One group of pages of the source image that became a section of the target.
struct MergedRegion
{
    Section *section = nullptr;
    uint64_t orig_vaddr = 0;
};

struct Merger
{
    Merger(Binary &target, Binary &toMerge, Options opts)
        : target_(target),
          src_(toMerge),
          opts_(std::move(opts))
    {
    }

    bool run();

private:
    // ---- helpers ---------------------------------------------------------
    void log(const std::string &msg) const
    {
        if (opts_.verbose)
        {
            std::println("[merge] {}", msg);
        }
    }
    void warn(const std::string &msg)
    {
        std::println(stderr, "[merge] warning: {}", msg);
        warnings_++;
    }
    void error(const std::string &msg)
    {
        std::println(stderr, "[merge] error: {}", msg);
        failed_ = true;
    }

    /// Translate an address of the source library into the merged address space.
    uint64_t tr(uint64_t addr) const
    {
        return addr + delta_;
    }

    std::optional<size_t> sectionOf(uint64_t orig_vaddr) const;

    static std::vector<Segment *> loadSegments(Binary &bin);

    // ---- steps -----------------------------------------------------------
    bool checkInputs();
    bool buildImage();
    bool copyImage();
    bool merge_symbols();
    bool mergeRelocations();
    bool mergeArrays();
    bool mergeEhFrame();
    bool mergeDependencies();
    bool finish();
    bool writeOutput();

    // ---- state -----------------------------------------------------------
    Binary &target_;
    Binary &src_;
    Options opts_;

    std::vector<uint8_t> image_;
    uint64_t img_start_ = 0;
    uint64_t delta_ = 0;
    std::vector<MergedRegion> regions_;
    size_t warnings_ = 0;
    bool failed_ = false;

    std::unordered_map<std::string, Symbol *> targetSyms_;
    std::unordered_map<const Symbol *, Symbol *> symMap_;
    std::unordered_map<std::string, uint16_t> versionNames_;
    std::vector<std::unique_ptr<SymbolVersion>> versions_;
};

// ---------------------------------------------------------------------------
// small utilities
// ---------------------------------------------------------------------------

std::vector<Segment *> Merger::loadSegments(Binary &bin)
{
    std::vector<Segment *> out;
    for (Segment &seg : bin.segments())
    {
        if (seg.type() == Segment::TYPE::LOAD)
        {
            out.push_back(&seg);
        }
    }
    std::ranges::sort(out,
                      [](const Segment *a, const Segment *b)
                      {
                          return a->virtual_address() < b->virtual_address();
                      });
    return out;
}

std::optional<size_t> Merger::sectionOf(uint64_t orig_vaddr) const
{
    for (const MergedRegion &region : regions_)
    {
        if (region.orig_vaddr <= orig_vaddr &&
            orig_vaddr < region.orig_vaddr + region.section->size())
        {
            auto idx = target_.get_section_idx(*region.section);
            if (!idx)
            {
                return std::nullopt;
            }
            return *idx;
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// 0. input validation
// ---------------------------------------------------------------------------

bool Merger::checkInputs()
{
    const auto &t_header = target_.header();
    const auto &s_header = src_.header();

    if (t_header.file_type() != LIEF::ELF::Header::FILE_TYPE::DYN ||
        s_header.file_type() != LIEF::ELF::Header::FILE_TYPE::DYN)
    {
        error("both files must be shared objects (ET_DYN)");
        return false;
    }
    if (t_header.identity_class() != s_header.identity_class())
    {
        error("ELF class mismatch (32-bit vs 64-bit)");
        return false;
    }
    if (t_header.identity_data() != s_header.identity_data())
    {
        error("endianness mismatch");
        return false;
    }
    if (t_header.machine_type() != s_header.machine_type())
    {
        error("machine type mismatch");
        return false;
    }
    if (!target_.has(DynamicEntry::TAG::RELA) && !target_.has(DynamicEntry::TAG::REL))
    {
        error("the target library has no dynamic relocations table");
        return false;
    }

    for (const Section &sec : src_.sections())
    {
        if (sec.name() == ".tdata" || sec.name() == ".tbss")
        {
            error("the library to merge uses TLS (" + std::string{sec.name()} +
                  "), which cannot be merged");
            return false;
        }
    }
    if (src_.has(DynamicEntry::TAG::TEXTREL))
    {
        error("the library to merge requires text relocations");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// 1. build the source image and copy it into the target
// ---------------------------------------------------------------------------

bool Merger::buildImage()
{
    const std::vector<Segment *> loads = loadSegments(src_);
    if (loads.empty())
    {
        error("the library to merge has no PT_LOAD segment");
        return false;
    }

    img_start_ = align_down(loads.front()->virtual_address(), kPageSize);
    uint64_t img_end = 0;
    for (const Segment *seg : loads)
    {
        img_end = std::max<uint64_t>(img_end, seg->virtual_address() + seg->virtual_size());
    }
    img_end = align_up(img_end, kPageSize);
    image_.assign(img_end - img_start_, 0);

    for (const Segment *seg : loads)
    {
        const auto content = seg->content();
        const uint64_t offset = seg->virtual_address() - img_start_;
        if (offset + content.size() > image_.size())
        {
            error("segment content does not fit in the image");
            return false;
        }
        std::memcpy(image_.data() + offset, content.data(), content.size());
    }

    log(std::format(
        "source image: {:#x}..{:#x} ({:#x} bytes)", img_start_, img_end, image_.size()));
    return true;
}

bool Merger::copyImage()
{
    const std::vector<Segment *> loads = loadSegments(src_);
    const size_t npages = image_.size() / kPageSize;

    // permission of every page of the image
    std::vector<uint8_t> perms(npages, 0);
    std::vector<bool> covered(npages, false);
    for (const Segment *seg : loads)
    {
        const uint64_t p0 =
            (align_down(seg->virtual_address(), kPageSize) - img_start_) / kPageSize;
        const uint64_t p1 =
            (align_up(seg->virtual_address() + seg->virtual_size(), kPageSize) - img_start_) /
            kPageSize;
        uint8_t perm = kPermRead;
        if (seg->has(Segment::FLAGS::W))
        {
            perm |= kPermWrite;
        }
        if (seg->has(Segment::FLAGS::X))
        {
            perm |= kPermExec;
        }
        for (uint64_t p = p0; p < p1 && p < npages; ++p)
        {
            perms[p] |= perm;
            covered[p] = true;
        }
    }
    // pages not mapped by any segment inherit the previous page's permissions
    uint8_t last = 0;
    for (size_t p = 0; p < npages; ++p)
    {
        if (!covered[p])
        {
            perms[p] = last;
        }
        last = perms[p];
    }

    // group consecutive pages with identical permissions into a single section
    std::vector<std::tuple<size_t, size_t, uint8_t>> groups;
    for (size_t p = 0; p < npages;)
    {
        size_t q = p;
        while (q + 1 < npages && perms[q + 1] == perms[p])
        {
            ++q;
        }
        groups.emplace_back(p, q + 1, perms[p]);
        p = q + 1;
    }

    for (const auto &[p0, p1, perm] : groups)
    {
        std::vector<uint8_t> content(image_.begin() + p0 * kPageSize,
                                     image_.begin() + p1 * kPageSize);

        Section sec(std::format(".lmerge.{}", regions_.size()));
        sec.type(Section::TYPE::PROGBITS);
        uint64_t flags = static_cast<uint64_t>(Section::FLAGS::ALLOC);
        if (perm & kPermWrite)
        {
            flags |= static_cast<uint64_t>(Section::FLAGS::WRITE);
        }
        if (perm & kPermExec)
        {
            flags |= static_cast<uint64_t>(Section::FLAGS::EXECINSTR);
        }
        sec.flags(flags);
        sec.alignment(kPageSize);
        sec.content(std::move(content));

        Section *added = target_.add(sec, /*loaded=*/true);
        if (added == nullptr)
        {
            error("cannot add the merged section to the target");
            return false;
        }
        regions_.push_back({added, img_start_ + p0 * kPageSize});
        log(std::format("section {} -> {:#x} ({:#x} bytes, {}{}{})",
                        added->name(),
                        added->virtual_address(),
                        added->size(),
                        (perm & kPermRead) ? "r" : "-",
                        (perm & kPermWrite) ? "w" : "-",
                        (perm & kPermExec) ? "x" : "-"));
    }

    if (regions_.empty())
    {
        error("nothing was copied");
        return false;
    }

    delta_ = regions_.front().section->virtual_address() - regions_.front().orig_vaddr;
    for (const MergedRegion &region : regions_)
    {
        if (region.section->virtual_address() != region.orig_vaddr + delta_)
        {
            error(std::format("layout drift on section {} (got {:#x}, expected {:#x})",
                              region.section->name(),
                              region.section->virtual_address(),
                              region.orig_vaddr + delta_));
            return false;
        }
    }
    log(std::format("delta = {:#x}", delta_));
    return true;
}

// ---------------------------------------------------------------------------
// 2. dynamic symbols
// ---------------------------------------------------------------------------

bool Merger::merge_symbols()
{
    const bool has_versym = target_.has(DynamicEntry::TAG::VERSYM);

    if (has_versym)
    {
        for (const Symbol &sym : target_.dynamic_symbols())
        {
            const SymbolVersion *ver = sym.symbol_version();
            if (ver == nullptr)
            {
                continue;
            }
            const auto *aux = ver->symbol_version_auxiliary();
            if (aux != nullptr && !aux->name().empty())
            {
                versionNames_.emplace(aux->name(), ver->value());
            }
        }
    }

    auto make_version = [&](const Symbol &sym) -> SymbolVersion *
    {
        if (!has_versym)
        {
            return nullptr;
        }
        uint16_t value = SymbolVersion::GLOBAL_VERSION;
        if (const SymbolVersion *ver = sym.symbol_version())
        {
            const auto *aux = ver->symbol_version_auxiliary();
            if (aux != nullptr)
            {
                auto it = versionNames_.find(std::string{aux->name()});
                if (it != versionNames_.end())
                {
                    value = it->second;
                }
            }
        }
        versions_.push_back(std::make_unique<SymbolVersion>(value));
        return versions_.back().get();
    };

    // Names of the version definitions (e.g. "LIBC"): the matching dynamic
    // symbols are only placeholders, they must not be copied.
    std::unordered_map<std::string, bool> version_definition_names;
    for (const auto &definition : src_.symbols_version_definition())
    {
        for (const auto &aux : definition.symbols_aux())
        {
            version_definition_names.emplace(aux.name(), true);
        }
    }

    for (Symbol &sym : target_.dynamic_symbols())
    {
        if (!sym.name().empty())
        {
            targetSyms_.emplace(sym.name(), &sym);
        }
    }

    size_t imported = 0;
    size_t exported = 0;
    size_t conflicts = 0;

    for (const Symbol &sym : src_.dynamic_symbols())
    {
        if (sym.name().empty() || sym.type() == Symbol::TYPE::SECTION ||
            sym.type() == Symbol::TYPE::FILE ||
            version_definition_names.contains(std::string{sym.name()}))
        {
            continue;
        }
        const std::string &name = std::string{sym.name()};

        // ---- undefined: it becomes an import of the merged library
        if (sym.shndx() == 0)
        {
            auto it = targetSyms_.find(name);
            if (it != targetSyms_.end())
            {
                symMap_.emplace(&sym, it->second);
                continue;
            }
            Symbol imported_sym;
            imported_sym.name(name);
            imported_sym.value(0);
            imported_sym.size(0);
            // Preserve the binding, type and visibility from the Bionic ELF.
            imported_sym.binding(sym.binding());
            imported_sym.type(sym.type());
            imported_sym.visibility(sym.visibility());
            imported_sym.shndx(0);
            Symbol &added = target_.add_dynamic_symbol(imported_sym, make_version(sym));
            targetSyms_.emplace(name, &added);
            symMap_.emplace(&sym, &added);
            ++imported;
            log(std::format("  + import {}", name));
            continue;
        }

        // ---- defined symbol
        auto it = targetSyms_.find(name);
        if (it != targetSyms_.end())
        {
            symMap_.emplace(&sym, it->second);
            ++conflicts;
            log(std::format("  ! conflict, keeping the target's symbol: {}", name));
            continue;
        }

        Symbol new_sym;
        new_sym.name(name);
        new_sym.size(sym.size());
        new_sym.binding(sym.binding());
        new_sym.type(sym.type());
        new_sym.visibility(sym.visibility());

        if (sym.shndx() == static_cast<uint16_t>(Symbol::SECTION_INDEX::ABS))
        {
            new_sym.value(sym.value());
            new_sym.shndx(sym.shndx());
        }
        else
        {
            new_sym.value(tr(sym.value()));
            const std::optional<size_t> idx = sectionOf(sym.value());
            if (!idx)
            {
                warn(std::format(
                    "symbol {} ({:#x}) points outside of the merged image", name, sym.value()));
                new_sym.shndx(static_cast<uint16_t>(Symbol::SECTION_INDEX::ABS));
            }
            else
            {
                new_sym.shndx(static_cast<uint16_t>(*idx));
            }
        }

        Symbol &added = target_.add_dynamic_symbol(new_sym, make_version(sym));
        targetSyms_.emplace(name, &added);
        symMap_.emplace(&sym, &added);
        ++exported;
        log(std::format("  + {} @ {:#x}", name, new_sym.value()));
    }

    log(std::format(
        "symbols: {} exported, {} imported, {} conflicts", exported, imported, conflicts));
    return true;
}

// ---------------------------------------------------------------------------
// 3. dynamic relocations
// ---------------------------------------------------------------------------

bool Merger::mergeRelocations()
{
    auto remap_symbol = [&](const Relocation &rel) -> Symbol *
    {
        const Symbol *sym = rel.symbol();
        if (sym == nullptr || sym->name().empty())
        {
            return nullptr;
        }
        auto it = symMap_.find(sym);
        if (it == symMap_.end())
        {
            warn(std::format("relocation references the unmapped symbol {}", sym->name()));
            return nullptr;
        }
        return it->second;
    };

    // value stored at a given address of the source image
    auto image_value = [&](uint64_t addr) -> uint64_t
    {
        uint64_t value = 0;
        if (addr >= img_start_ && addr + sizeof(value) <= img_start_ + image_.size())
        {
            std::memcpy(&value, image_.data() + (addr - img_start_), sizeof(value));
        }
        return value;
    };

    size_t dynamic_count = 0;
    size_t plt_count = 0;

    for (const bool plt : {false, true})
    {
        auto range = plt ? src_.pltgot_relocations() : src_.dynamic_relocations();
        for (const Relocation &rel : range)
        {
            Relocation copy(tr(rel.address()), rel.type(), Relocation::ENCODING::RELA);

            if (rel.is_relative())
            {
                // RELR-encoded entries keep the value in place instead of an addend
                copy.addend(static_cast<int64_t>(
                    rel.is_relatively_encoded() ? tr(image_value(rel.address()))
                                                : rel.addend() + static_cast<int64_t>(delta_)));
            }
            else
            {
                copy.addend(rel.addend());
                if (Symbol *sym = remap_symbol(rel))
                {
                    copy.symbol(sym);
                }
            }

            if (plt)
            {
                target_.add_pltgot_relocation(copy);
                ++plt_count;
            }
            else
            {
                target_.add_dynamic_relocation(copy);
                ++dynamic_count;
            }
        }
    }

    log(std::format("relocations: {} dynamic, {} plt", dynamic_count, plt_count));
    return true;
}

// ---------------------------------------------------------------------------
// 4. DT_INIT_ARRAY / DT_FINI_ARRAY
// ---------------------------------------------------------------------------

bool Merger::mergeArrays()
{
    struct Slot
    {
        uint64_t value = 0;
        enum class Kind
        {
            Plain,
            Relative,
            Symbol
        } kind = Kind::Plain;
        Relocation::TYPE type = Relocation::TYPE::X86_64_RELATIVE;
        Symbol *symbol = nullptr;
    };

    auto collect = [&](Binary &bin, DynamicEntry::TAG tag, bool from_source)
    {
        std::vector<Slot> slots;
        auto *entry = bin.get(tag);
        if (entry == nullptr)
        {
            return slots;
        }
        auto *array = static_cast<DynamicEntryArray *>(entry);
        if (array == nullptr || array->array().empty())
        {
            return slots;
        }

        const std::vector<uint64_t> &values = array->array();
        const uint64_t base = array->value();

        std::unordered_map<uint64_t, const Relocation *> relocs;
        for (const Relocation &rel : bin.dynamic_relocations())
        {
            if (base <= rel.address() && rel.address() < base + values.size() * 8)
            {
                relocs.emplace(rel.address(), &rel);
            }
        }

        for (size_t i = 0; i < values.size(); ++i)
        {
            Slot slot;
            auto it = relocs.find(base + i * 8);
            if (it == relocs.end())
            {
                slot.kind = Slot::Kind::Plain;
                slot.value = (from_source && values[i] != 0) ? tr(values[i]) : values[i];
            }
            else if (const Relocation *rel = it->second; rel->is_relative())
            {
                slot.kind = Slot::Kind::Relative;
                slot.type = rel->type();
                // Android packs many AArch64 R_RELATIVE entries into RELR. For those,
                // the addend is stored in the array slot itself, not in r_addend.
                const uint64_t addend = rel->is_relatively_encoded() ? values[i] : rel->addend();
                slot.value = from_source ? tr(addend) : addend;
            }
            else
            {
                const Symbol *sym = rel->symbol();
                Symbol *mapped = nullptr;
                if (sym != nullptr && !sym->name().empty())
                {
                    auto found = targetSyms_.find(std::string{sym->name()});
                    if (found != targetSyms_.end())
                    {
                        mapped = found->second;
                    }
                }
                if (mapped == nullptr || mapped->shndx() == 0)
                {
                    warn(std::format("constructor slot {} references an unresolved symbol {}",
                                     i,
                                     sym != nullptr ? sym->name() : "<none>"));
                    slot.kind = Slot::Kind::Plain;
                    slot.value = 0;
                }
                else
                {
                    slot.kind = Slot::Kind::Symbol;
                    slot.type = rel->type();
                    slot.symbol = mapped;
                    slot.value = mapped->value();
                }
            }
            slots.push_back(slot);
        }
        return slots;
    };

    struct ArraySpec
    {
        DynamicEntry::TAG array_tag;
        DynamicEntry::TAG size_tag;
        const char *name;
    };
    const ArraySpec specs[] = {
        {DynamicEntry::TAG::INIT_ARRAY, DynamicEntry::TAG::INIT_ARRAYSZ, ".lmerge.init_array"},
        {DynamicEntry::TAG::FINI_ARRAY, DynamicEntry::TAG::FINI_ARRAYSZ, ".lmerge.fini_array"},
    };

    for (const ArraySpec &spec : specs)
    {
        std::vector<Slot> slots = collect(target_, spec.array_tag, false);
        const size_t target_slots = slots.size();
        const std::vector<Slot> merged = collect(src_, spec.array_tag, true);
        slots.insert(slots.end(), merged.begin(), merged.end());
        if (slots.empty())
        {
            continue;
        }

        std::vector<uint8_t> content(slots.size() * sizeof(uint64_t), 0);
        for (size_t i = 0; i < slots.size(); ++i)
        {
            std::memcpy(content.data() + i * sizeof(uint64_t), &slots[i].value, sizeof(uint64_t));
        }

        Section sec(spec.name);
        sec.type(spec.array_tag == DynamicEntry::TAG::INIT_ARRAY ? Section::TYPE::INIT_ARRAY
                                                                 : Section::TYPE::FINI_ARRAY);
        sec.flags(static_cast<uint64_t>(Section::FLAGS::ALLOC) |
                  static_cast<uint64_t>(Section::FLAGS::WRITE));
        sec.alignment(kPageSize);
        sec.content(std::move(content));

        Section *added = target_.add(sec, /*loaded=*/true);
        if (added == nullptr)
        {
            error(std::string("cannot add ") + spec.name);
            return false;
        }

        auto *array = target_.get(spec.array_tag);
        DynamicEntryArray *array_entry = nullptr;
        if (array != nullptr)
        {
            array_entry = static_cast<DynamicEntryArray *>(array);
        }
        if (array_entry == nullptr)
        {
            DynamicEntryArray created(spec.array_tag, {});
            DynamicEntry &added_entry = target_.add(created);
            array_entry = static_cast<DynamicEntryArray *>(&added_entry);
        }
        std::vector<uint64_t> values;
        values.reserve(slots.size());
        for (const Slot &slot : slots)
        {
            values.push_back(slot.value);
        }
        array_entry->value(added->virtual_address());
        array_entry->array(values);

        const uint64_t array_size = values.size() * sizeof(uint64_t);
        if (auto *size_entry = target_.get(spec.size_tag))
        {
            size_entry->value(array_size);
        }
        else
        {
            // Some DSOs have an array but omit the matching size tag when empty;
            // the merged array is now non-empty, so add the required DT_*_ARRAYSZ.
            target_.add(DynamicEntry(spec.size_tag, array_size));
        }

        for (size_t i = 0; i < slots.size(); ++i)
        {
            const Slot &slot = slots[i];
            if (slot.kind == Slot::Kind::Plain)
            {
                continue;
            }
            const uint64_t addr = added->virtual_address() + i * sizeof(uint64_t);
            Relocation rel(addr, slot.type, Relocation::ENCODING::RELA);
            if (slot.kind == Slot::Kind::Relative)
            {
                rel.addend(static_cast<int64_t>(slot.value));
            }
            else
            {
                rel.symbol(slot.symbol);
                rel.addend(0);
            }
            target_.add_dynamic_relocation(rel);
        }

        log(std::format("{}: {} slots ({} from the target, {} merged) @ {:#x}",
                        spec.name,
                        slots.size(),
                        target_slots,
                        merged.size(),
                        added->virtual_address()));
    }
    return true;
}

// ---------------------------------------------------------------------------
// 5. .eh_frame / .eh_frame_hdr
// ---------------------------------------------------------------------------

namespace ehframe
{

struct Fde
{
    uint64_t pc = 0;
    uint64_t addr = 0;
};

uint32_t read_u32(const std::vector<uint8_t> &b, size_t o)
{
    uint32_t v = 0;
    std::memcpy(&v, b.data() + o, sizeof(v));
    return v;
}

uint64_t read_u64(const std::vector<uint8_t> &b, size_t o)
{
    uint64_t v = 0;
    std::memcpy(&v, b.data() + o, sizeof(v));
    return v;
}

int64_t read_s32(const std::vector<uint8_t> &b, size_t o)
{
    int32_t v = 0;
    std::memcpy(&v, b.data() + o, sizeof(v));
    return v;
}

uint64_t read_uleb(const std::vector<uint8_t> &b, size_t &o)
{
    uint64_t result = 0;
    unsigned shift = 0;
    uint8_t byte = 0;
    do
    {
        byte = b[o++];
        result |= static_cast<uint64_t>(byte & 0x7f) << shift;
        shift += 7;
    } while (byte & 0x80);
    return result;
}

int64_t read_sleb(const std::vector<uint8_t> &b, size_t &o)
{
    int64_t result = 0;
    unsigned shift = 0;
    uint8_t byte = 0;
    do
    {
        byte = b[o++];
        result |= static_cast<int64_t>(byte & 0x7f) << shift;
        shift += 7;
    } while (byte & 0x80);
    if ((byte & 0x40) != 0)
    {
        result -= static_cast<int64_t>(1) << shift;
    }
    return result;
}

/// Decode a DW_EH_PE encoded pointer. Returns false for encodings we do not know.
bool decode_ptr(const std::vector<uint8_t> &b,
                size_t &o,
                uint8_t enc,
                uint64_t base,
                uint64_t field_addr,
                uint64_t &value)
{
    if (enc == 0xff)
    {
        return true;
    }
    const uint8_t format = enc & 0x0f;
    const uint8_t application = enc & 0x70;

    switch (format)
    {
    case 0x00:
        value = read_u64(b, o);
        o += 8;
        break;
    case 0x01:
        value = read_uleb(b, o);
        break;
    case 0x02:
        value = static_cast<uint16_t>(read_u32(b, o) & 0xffff);
        o += 2;
        break;
    case 0x03:
        value = read_u32(b, o);
        o += 4;
        break;
    case 0x04:
        value = read_u64(b, o);
        o += 8;
        break;
    case 0x09:
        value = static_cast<uint64_t>(read_sleb(b, o));
        break;
    case 0x0a:
        value = static_cast<uint64_t>(static_cast<int16_t>(read_u32(b, o) & 0xffff));
        o += 2;
        break;
    case 0x0b:
        value = static_cast<uint64_t>(read_s32(b, o));
        o += 4;
        break;
    case 0x0c:
        value = read_u64(b, o);
        o += 8;
        break;
    default:
        return false;
    }

    switch (application)
    {
    case 0x10:
        value += field_addr;
        break; // pcrel
    case 0x30:
        value += base;
        break; // datarel
    case 0x50:
        value = base - value;
        break; // funcrel
    default:
        break;
    }
    return true;
}

/// Extract the (initial_location, fde_address) pair of every FDE of a .eh_frame.
std::vector<Fde> parse(const std::vector<uint8_t> &data, uint64_t section_addr)
{
    std::vector<Fde> fdes;
    std::unordered_map<uint64_t, uint8_t> cie_encoding;
    size_t pos = 0;

    while (pos + 4 <= data.size())
    {
        const uint32_t length = read_u32(data, pos);
        if (length == 0)
        {
            break;
        }
        size_t header = 4;
        uint64_t real_length = length;
        if (length == 0xffffffff)
        {
            if (pos + 12 > data.size())
            {
                break;
            }
            real_length = read_u64(data, pos + 4);
            header = 12;
        }
        const size_t end = pos + header + real_length;
        if (end > data.size() || pos + header + 4 > data.size())
        {
            break;
        }
        const uint32_t cie_ptr = read_u32(data, pos + header);

        if (cie_ptr == 0)
        {
            // CIE: read the augmentation string to get the FDE pointer encoding
            size_t o = pos + header + 4;
            const uint8_t version = data[o++];
            const size_t aug_start = o;
            while (o < data.size() && data[o] != 0)
            {
                ++o;
            }
            const std::string aug(reinterpret_cast<const char *>(data.data() + aug_start),
                                  o - aug_start);
            ++o;
            read_uleb(data, o); // code alignment factor
            read_sleb(data, o); // data alignment factor
            if (version == 1)
            {
                ++o; // return address register (byte)
            }
            else
            {
                read_uleb(data, o);
            }

            uint8_t fde_encoding = 0x00;
            if (!aug.empty() && aug[0] == 'z')
            {
                read_uleb(data, o); // augmentation data length
                for (size_t i = 1; i < aug.size(); ++i)
                {
                    const char ch = aug[i];
                    if (ch == 'R')
                    {
                        fde_encoding = data[o++];
                    }
                    else if (ch == 'P')
                    {
                        const uint8_t enc = data[o++];
                        uint64_t ignored = 0;
                        if (!decode_ptr(
                                data, o, enc & 0x7f, section_addr, section_addr + o, ignored))
                        {
                            fde_encoding = 0xff;
                        }
                    }
                    else if (ch == 'L')
                    {
                        ++o;
                    }
                    else if (ch == 'S' || ch == 'B')
                    {
                        // no data
                    }
                    else
                    {
                        break;
                    }
                }
            }
            cie_encoding[section_addr + pos] = fde_encoding;
        }
        else
        {
            const uint64_t cie_addr = section_addr + pos + header - cie_ptr;
            auto it = cie_encoding.find(cie_addr);
            if (it != cie_encoding.end() && it->second != 0xff)
            {
                size_t o = pos + header + 4;
                uint64_t pc = 0;
                if (decode_ptr(data, o, it->second & 0x7f, section_addr, section_addr + o, pc))
                {
                    fdes.push_back({pc, section_addr + pos});
                }
            }
        }
        pos = end;
    }
    return fdes;
}

/// Serialize a .eh_frame_hdr (version 1, pcrel|sdata4 / udata4 / datarel|sdata4).
std::vector<uint8_t> build_hdr(uint64_t table_addr, uint64_t eh_frame, std::vector<Fde> fdes)
{
    std::ranges::sort(fdes, {}, &Fde::pc);

    auto put32 = [](std::vector<uint8_t> &out, uint64_t value)
    {
        const auto v = static_cast<int32_t>(value);
        const auto *p = reinterpret_cast<const uint8_t *>(&v);
        out.insert(out.end(), p, p + 4);
    };

    std::vector<uint8_t> out;
    out.reserve(12 + fdes.size() * 8);
    out.push_back(1);    // version
    out.push_back(0x1b); // DW_EH_PE_pcrel | DW_EH_PE_sdata4
    out.push_back(0x03); // DW_EH_PE_udata4
    out.push_back(0x3b); // DW_EH_PE_datarel | DW_EH_PE_sdata4
    put32(out, eh_frame - table_addr);
    put32(out, fdes.size());
    for (const Fde &fde : fdes)
    {
        put32(out, fde.pc - table_addr);
        put32(out, fde.addr - table_addr);
    }
    return out;
}

} // namespace ehframe

bool Merger::mergeEhFrame()
{
    std::vector<ehframe::Fde> fdes;

    if (const Section *sec = target_.get_section(".eh_frame"))
    {
        const auto span = sec->content();
        const std::vector<uint8_t> content(span.begin(), span.end());
        for (const auto &fde : ehframe::parse(content, sec->virtual_address()))
        {
            fdes.push_back(fde);
        }
    }
    if (const Section *sec = src_.get_section(".eh_frame"))
    {
        const auto span = sec->content();
        const std::vector<uint8_t> content(span.begin(), span.end());
        for (const auto &fde : ehframe::parse(content, sec->virtual_address()))
        {
            fdes.push_back({tr(fde.pc), tr(fde.addr)});
        }
    }
    if (fdes.empty())
    {
        return true;
    }

    // Reserve the table first (LIEF assigns its virtual address), then fill it.
    Section sec(".lmerge.eh_frame_hdr");
    sec.type(Section::TYPE::PROGBITS);
    sec.flags(static_cast<uint64_t>(Section::FLAGS::ALLOC));
    sec.alignment(kPageSize);
    sec.content(std::vector<uint8_t>(12 + fdes.size() * 8, 0));

    Section *added = target_.add(sec, /*loaded=*/true);
    if (added == nullptr)
    {
        error("cannot add .eh_frame_hdr");
        return false;
    }

    const Section *eh_frame = target_.get_section(".eh_frame");
    const uint64_t eh_frame_addr = eh_frame != nullptr ? eh_frame->virtual_address() : 0;
    added->content(ehframe::build_hdr(added->virtual_address(), eh_frame_addr, fdes));

    Segment *gnu_eh = nullptr;
    for (Segment &seg : target_.segments())
    {
        if (seg.type() == Segment::TYPE::GNU_EH_FRAME)
        {
            gnu_eh = &seg;
            break;
        }
    }
    if (gnu_eh != nullptr)
    {
        gnu_eh->virtual_address(added->virtual_address());
        gnu_eh->physical_size(added->size());
        gnu_eh->virtual_size(added->size());
    }
    else
    {
        warn("the target has no PT_GNU_EH_FRAME segment; exception handling across "
             "the merged code may not work");
    }

    log(std::format("eh_frame: {} FDEs, header at {:#x}", fdes.size(), added->virtual_address()));
    return true;
}

// ---------------------------------------------------------------------------
// 6. dependencies and dynamic flags
// ---------------------------------------------------------------------------

bool Merger::mergeDependencies()
{
    for (const DynamicEntry &entry : src_.dynamic_entries())
    {
        if (entry.tag() != DynamicEntry::TAG::NEEDED)
        {
            continue;
        }
        const auto &lib = static_cast<const LIEF::ELF::DynamicEntryLibrary &>(entry);
        if (target_.has_library(lib.name()))
        {
            continue;
        }
        target_.add_library(lib.name());
        log(std::format("+ DT_NEEDED {}", lib.name()));
    }

    // The imported image brings its own .plt/.got with the *original* slot
    // contents (pointers to its old PLT).  Those words are only rewritten by
    // the dynamic loader when it processes the PLT relocations, which under
    // lazy binding happens on the first call -- and by then the stale pointer
    // has already been branched to.  Forcing eager binding guarantees that
    // every slot is relocated before the library is used.
    auto *flags = target_.get(DynamicEntry::TAG::FLAGS);
    if (flags == nullptr)
    {
        // DynamicEntryFlags' constructor is private: DT_FLAGS is a plain d_val
        // entry, so a generic DynamicEntry is enough for the loader.
        target_.add(LIEF::ELF::DynamicEntry(
            DynamicEntry::TAG::FLAGS,
            static_cast<uint64_t>(LIEF::ELF::DynamicEntryFlags::FLAG::BIND_NOW)));
        log("+ DT_FLAGS DF_BIND_NOW (the merged PLT slots are resolved eagerly)");
    }
    else
    {
        auto *elf_flags = static_cast<LIEF::ELF::DynamicEntryFlags *>(flags);
        if (elf_flags != nullptr && !elf_flags->has(LIEF::ELF::DynamicEntryFlags::FLAG::BIND_NOW))
        {
            elf_flags->add(LIEF::ELF::DynamicEntryFlags::FLAG::BIND_NOW);
            log("+ DF_BIND_NOW (the merged PLT slots are resolved eagerly)");
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// 7. write
// ---------------------------------------------------------------------------

bool Merger::writeOutput()
{
    Builder builder(target_);
    // The init/fini arrays are already laid out by hand: rebuilding them would
    // move them and drop the relocations we added.
    builder.config().init_array = false;
    builder.config().fini_array = false;
    builder.build();
    builder.write(opts_.output);
    return true;
}

bool Merger::run()
{
    if (!checkInputs() || !buildImage() || !copyImage() || !merge_symbols() ||
        !mergeRelocations() || !mergeArrays() || !mergeEhFrame() || !mergeDependencies() ||
        !writeOutput())
    {
        return false;
    }
    if (warnings_ > 0)
    {
        log(std::format("done with {} warning(s)", warnings_));
    }
    log(std::format("written {}", opts_.output));
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    const char *prog_name = argv[0];
    Options opts;
    std::vector<std::string> files;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "-o" && i + 1 < argc)
        {
            opts.output = argv[++i];
        }
        else if (arg == "-q" || arg == "--quiet")
        {
            opts.verbose = false;
        }
        else if (arg == "-h" || arg == "--help")
        {
            std::println("usage: {} libmain.so libsonne.so [-o libmain_merged.so] [-q]", prog_name);
            return 0;
        }
        else if (arg.starts_with("-") && arg.size() > 1)
        {
            std::println(stderr, "{} error: unknown option {}", prog_name, arg);
            return 2;
        }
        else
        {
            files.push_back(arg);
        }
    }

    if (files.size() < 2)
    {
        std::println(stderr, "{} error: {} <libTarget.so> <libToMerge.so>", prog_name, prog_name);
        return 2;
    }

    const std::string &path_target = files[0];
    const std::string &path_merge = files[1];
    if (opts.output.empty())
    {
        const fs::path target_path(path_target);
        opts.output = (target_path.parent_path() /
                       (target_path.stem().string() + "_merged" + target_path.extension().string()))
                          .string();
    }

    if (!fs::exists(path_target))
    {
        std::println(stderr, "{} error: {} not exists", prog_name, path_target);
        return 1;
    }
    if (!fs::exists(path_merge))
    {
        std::println(stderr, "{} error: {} not exists", prog_name, path_merge);
        return 1;
    }

    auto elf_target = LIEF::ELF::Parser::parse(path_target);
    if (!elf_target)
    {
        std::println(stderr, "{} error: cannot open file, {}", prog_name, path_target);
        return 1;
    }

    auto elf_merge = LIEF::ELF::Parser::parse(path_merge);
    if (!elf_merge)
    {
        std::println(stderr, "{} error: cannot open file, {}", prog_name, path_merge);
        return 1;
    }

    Merger merger(*elf_target, *elf_merge, std::move(opts));
    return merger.run() ? 0 : 1;
}
