#include <Plume/PlumeCompiledFormat.h>

#include "PlumeLog.h"

#include <Core/Algorithms.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

constexpr uint8 CompiledMagic[4] = {'P', 'L', 'M', 'C'};
constexpr usize CompiledHeaderBytes = 16;
constexpr usize CompiledTableEntryBytes = 20;
constexpr usize CompiledBodyAlignment = 8;

usize AlignCompiledOffset(usize offset) noexcept {
    return (offset + CompiledBodyAlignment - 1) / CompiledBodyAlignment * CompiledBodyAlignment;
}

bool KnownSection(uint32 kind) noexcept {
    return kind >= 1 && kind <= PlumeCompiledSectionCount;
}

Result<void> Corrupt(const char* cause) noexcept {
    Log::Error(LogPlume, "Compiled Plume system is corrupt: {Cause}", cause);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

struct SectionEntry {
    uint32 kind = 0;
    uint64 offset = 0;
    uint64 size = 0;
};

} // namespace

Result<void> WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView> sections,
                                      Array<uint8>& out) noexcept {
    Span<const uint8> ordered[PlumeCompiledSectionCount];
    bool present[PlumeCompiledSectionCount] = {};
    for (const PlumeCompiledSectionView& section : sections) {
        const uint32 kind = static_cast<uint32>(section.kind);
        if (!KnownSection(kind)) {
            Log::Error(LogPlume, "Compiled Plume system section kind {Kind} is unknown", kind);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (present[kind - 1]) {
            Log::Error(LogPlume, "Compiled Plume system section kind {Kind} is given twice", kind);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        present[kind - 1] = true;
        ordered[kind - 1] = section.bytes;
    }

    uint32 count = 0;
    for (const Span<const uint8> bytes : ordered) {
        count += bytes.IsEmpty() ? 0 : 1;
    }

    out.Clear();
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(CompiledMagic, sizeof(CompiledMagic)));
    writer.WriteU32LE(PlumeCompiledFormatVersion);
    writer.WriteU32LE(count);
    writer.WriteU32LE(0);
    usize offset = AlignCompiledOffset(CompiledHeaderBytes + count * CompiledTableEntryBytes);
    for (uint32 index = 0; index < PlumeCompiledSectionCount; ++index) {
        if (ordered[index].IsEmpty()) {
            continue;
        }

        writer.WriteU32LE(index + 1);
        writer.WriteU64LE(offset);
        writer.WriteU64LE(ordered[index].Size());
        offset = AlignCompiledOffset(offset + ordered[index].Size());
    }

    for (const Span<const uint8> bytes : ordered) {
        if (bytes.IsEmpty()) {
            continue;
        }

        writer.WriteZeros(AlignCompiledOffset(writer.Size()) - writer.Size());
        writer.WriteBytes(bytes);
    }

    return writer.Status();
}

Result<void> ReadPlumeCompiledSystem(Span<const uint8> bytes, PlumeCompiledSections& out) noexcept {
    out = PlumeCompiledSections{};
    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(sizeof(CompiledMagic));
    const uint32 version = reader.ReadU32LE();
    const uint32 count = reader.ReadU32LE();
    const uint32 reserved = reader.ReadU32LE();
    if (reader.Failed()) {
        return Corrupt("header is truncated");
    }

    if (!platform::MemoryEquals(magic.Data(), CompiledMagic, sizeof(CompiledMagic))) {
        return Corrupt("magic does not match");
    }

    if (version != PlumeCompiledFormatVersion) {
        Log::Error(LogPlume,
                   "Compiled Plume system has format version {Version}, expected {Expected}",
                   version, PlumeCompiledFormatVersion);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (reserved != 0) {
        return Corrupt("reserved header field is not zero");
    }

    if (count > PlumeCompiledSectionCount) {
        return Corrupt("section count is out of range");
    }

    const usize tableEnd = CompiledHeaderBytes + count * CompiledTableEntryBytes;
    SectionEntry entries[PlumeCompiledSectionCount];
    bool seen[PlumeCompiledSectionCount] = {};
    for (uint32 index = 0; index < count; ++index) {
        SectionEntry& entry = entries[index];
        entry.kind = reader.ReadU32LE();
        entry.offset = reader.ReadU64LE();
        entry.size = reader.ReadU64LE();
        if (reader.Failed()) {
            return Corrupt("section table is truncated");
        }

        if (!KnownSection(entry.kind)) {
            return Corrupt("section kind is unknown");
        }

        if (seen[entry.kind - 1]) {
            return Corrupt("section kind appears twice");
        }

        seen[entry.kind - 1] = true;
        if (entry.size == 0) {
            return Corrupt("section is empty (empty sections are not written)");
        }

        if (entry.offset < tableEnd || entry.offset % CompiledBodyAlignment != 0 ||
            entry.offset > bytes.Size() || entry.size > bytes.Size() - entry.offset) {
            return Corrupt("section lies outside the body");
        }
    }

    algo::Sort(Span<SectionEntry>(entries, count),
               [](const SectionEntry& left, const SectionEntry& right) noexcept {
                   return left.offset < right.offset;
               });
    for (uint32 index = 1; index < count; ++index) {
        if (entries[index - 1].offset + entries[index - 1].size > entries[index].offset) {
            return Corrupt("sections overlap");
        }
    }

    for (uint32 index = 0; index < count; ++index) {
        const SectionEntry& entry = entries[index];
        out.sections[entry.kind - 1] =
            Span<const uint8>(bytes.Data() + entry.offset, static_cast<usize>(entry.size));
    }

    return Result<void>::Success();
}

} // namespace rocks
