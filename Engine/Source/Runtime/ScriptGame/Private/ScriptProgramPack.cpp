#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/HashMap.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Hash/Crc32.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <ScriptGame/ScriptProgram.h>
#include <SparksVm/BytecodeFile.h>
#include <SparksVm/Opcode.h>
#include "ScriptGameAllocator.h"

// 쿠킹한 프로그램 묶음(`.sparkpack`)의 쓰기와 읽기다(Docs/Design/SparksRelease.ko.md 3절).
namespace rocks {

namespace {

constexpr uint8 PackMagic[4] = {'S', 'P', 'P', 'K'};
constexpr uint32 PackFormatVersion = 1;

// 헤더(magic부터 모듈 수까지)와 꼬리(crc32)의 byte 수다.
constexpr usize PackHeaderBytes = 4 + 4 + 4 + 4 + 4;
constexpr usize PackCrcBytes = 4;

// data 뒤 선언 묶음의 길이 칸이다(SparksRelease 8.1절).
constexpr usize PackDeclarationSizeBytes = 8;

// 모듈 행의 고정 칸(경로 길이, 묶음 표시, offset, 크기, hash) byte 수다.
constexpr usize PackRowBytes = 4 + 4 + 8 + 8 + ContentHash::Bytes;

// 모듈 byte의 정렬이다(data 시작 기준).
constexpr uint64 PackAlignment = 8;

constexpr uint32 MaxPackModules = 65536;
constexpr uint32 MaxPackPathBytes = 4096;
constexpr uint64 MaxPackModuleBytes = 64ull * 1024 * 1024;
constexpr uint64 MaxPackBytes = 1024ull * 1024 * 1024;

constexpr uint64 PackAligned(uint64 offset) noexcept {
    return (offset + PackAlignment - 1) / PackAlignment * PackAlignment;
}

// 읽은 모듈 행 하나다(묶음 byte를 빌린다).
struct PackRow {
    StringView path;
    bool joins = false;
    uint64 offset = 0;
    uint64 bytes = 0;
    ContentHash hash;
};

Result<UniquePtr<ScriptProgram>> PackFailure(ErrorCode error) noexcept {
    return Result<UniquePtr<ScriptProgram>>::Failure(error);
}

Result<UniquePtr<ScriptProgram>> PackInvalid(StringBuilderBase& reason, StringView name,
                                             StringView why) noexcept {
    reason.AppendFormat("the cooked Sparks program is not valid: {}: {}", name, why);
    return PackFailure(ErrorCode::CorruptData);
}

} // namespace

Result<void> ScriptProgram::WritePack(Array<uint8>& out) const noexcept {
    out.Clear();
    if (modules_.Size() > MaxPackModules) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = detail::ScriptGameAllocator();
    Array<usize> rows(allocator); // 모듈마다 행의 offset 칸 자리다(아래에서 채운다)
    if (!rows.TryReserve(modules_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(PackMagic, sizeof(PackMagic)));
    writer.WriteU32LE(PackFormatVersion);
    writer.WriteU32LE(sparks::BytecodeFormatVersion);
    writer.WriteU32LE(static_cast<uint32>(strip_));
    writer.WriteU32LE(static_cast<uint32>(modules_.Size()));
    usize group = 0;
    for (usize at = 0; at < modules_.Size(); ++at) {
        const bool joins = at != 0 && groupEnds_[group] > at;
        if (at != 0 && !joins) {
            ++group;
        }

        const sparks::BytecodeModule& module = *modules_[at];
        const StringView path =
            module.path == sparks::NoBytecodeIndex ? StringView() : module.String(module.path);
        if (path.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (path.ByteCount() > MaxPackPathBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        writer.WriteU32LE(static_cast<uint32>(path.ByteCount()));
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount()));
        writer.WriteU32LE(joins ? 1 : 0);
        static_cast<void>(rows.TryPushBack(writer.Size())); // 예약했다
        writer.WriteZeros(8 + 8 + ContentHash::Bytes);
    }

    const usize dataBytesAt = writer.Size();
    writer.WriteU64LE(0);
    const usize dataAt = writer.Size();
    Array<uint8> bytes(allocator);
    for (usize at = 0; at < modules_.Size(); ++at) {
        bytes.Clear();
        if (auto written = sparks::WriteBytecodeFile(*modules_[at], bytes); !written) {
            return written;
        }

        if (writer.Failed()) {
            return writer.Status();
        }

        const uint64 end = writer.Size() - dataAt;
        const uint64 offset = PackAligned(end);
        if (bytes.Size() > MaxPackModuleBytes ||
            dataAt + offset + bytes.Size() + PackDeclarationSizeBytes + PackCrcBytes >
                MaxPackBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        writer.WriteZeros(static_cast<usize>(offset - end));
        writer.WriteBytes(bytes.View());
        writer.PatchLittleEndian<uint64>(rows[at], offset);
        writer.PatchLittleEndian<uint64>(rows[at] + 8, bytes.Size());
        if (!writer.Failed()) {
            const ContentHash hash = ContentHasher::Hash(bytes.View());
            platform::MemoryCopy(out.Data() + rows[at] + 16, hash.bytes, ContentHash::Bytes);
        }
    }

    writer.PatchLittleEndian<uint64>(dataBytesAt, writer.Size() - dataAt);
    if (declarations_.Size() >
        MaxPackBytes - writer.Size() - PackDeclarationSizeBytes - PackCrcBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    writer.WriteU64LE(declarations_.Size());
    writer.WriteBytes(declarations_.View());
    if (writer.Failed()) {
        return writer.Status();
    }

    writer.WriteU32LE(Crc32(out.View()));
    return writer.Status();
}

Result<UniquePtr<ScriptProgram>> ScriptProgram::LoadPack(Span<const uint8> bytes, StringView name,
                                                         StringBuilderBase& reason) noexcept {
    Allocator& allocator = detail::ScriptGameAllocator();
    if (bytes.Size() > MaxPackBytes) {
        return PackInvalid(reason, name, "the file is larger than 1 GiB");
    }

    // 버전은 crc보다 먼저 본다: 다른 버전의 파일은 손상이 아니라 다시 쿠킹할 파일이다.
    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(sizeof(PackMagic));
    const uint32 format = reader.ReadU32LE();
    const uint32 bytecode = reader.ReadU32LE();
    if (reader.Failed()) {
        return PackInvalid(reason, name, "the file is too short");
    }

    if (platform::MemoryCompare(magic.Data(), PackMagic, sizeof(PackMagic)) != 0) {
        return PackInvalid(reason, name, "the file does not start with SPPK");
    }

    if (format != PackFormatVersion || bytecode != sparks::BytecodeFormatVersion) {
        reason.AppendFormat("the cooked Sparks program {} was made by another engine version "
                            "(format {}, bytecode {}; this executable reads format {}, bytecode "
                            "{}); cook the content again",
                            name, format, bytecode, PackFormatVersion,
                            sparks::BytecodeFormatVersion);
        return PackFailure(ErrorCode::Unsupported);
    }

    if (bytes.Size() < PackHeaderBytes + 8 + PackDeclarationSizeBytes + PackCrcBytes) {
        return PackInvalid(reason, name, "the file is too short");
    }

    const usize body = bytes.Size() - PackCrcBytes;
    if (Crc32(bytes.Slice(0, body)) != LoadLittleEndian<uint32>(bytes.Data() + body)) {
        return PackInvalid(reason, name, "the checksum does not match");
    }

    reader = ByteReader(bytes.Slice(0, body));
    static_cast<void>(reader.Skip(sizeof(PackMagic) + 4 + 4)); // 위에서 읽었다
    const uint32 strip = reader.ReadU32LE();
    if (strip > static_cast<uint32>(sparks::CodeStrip::Client)) {
        return PackInvalid(reason, name, "the stripped code is not a known kind");
    }

    const uint32 count = reader.ReadU32LE();
    if (count > MaxPackModules || count > reader.Remaining() / PackRowBytes) {
        return PackInvalid(reason, name, "the module count is out of range");
    }

    Array<PackRow> rows(allocator);
    HashMap<StringView, usize> paths(allocator);
    if (!rows.TryReserve(count) || !paths.Reserve(count)) {
        return PackFailure(ErrorCode::OutOfMemory);
    }

    uint64 end = 0; // 앞 모듈의 끝이다
    for (uint32 at = 0; at < count; ++at) {
        PackRow row;
        const uint32 pathBytes = reader.ReadU32LE();
        if (pathBytes == 0 || pathBytes > MaxPackPathBytes) {
            return PackInvalid(reason, name, "a module path length is out of range");
        }

        const Span<const uint8> path = reader.Take(pathBytes);
        const uint32 joins = reader.ReadU32LE();
        row.offset = reader.ReadU64LE();
        row.bytes = reader.ReadU64LE();
        static_cast<void>(reader.ReadInto(Span<uint8>(row.hash.bytes, ContentHash::Bytes)));
        if (reader.Failed()) {
            return PackInvalid(reason, name, "the module table is cut off");
        }

        if (joins > 1 || (at == 0 && joins != 0)) {
            return PackInvalid(reason, name, "a module group mark is not valid");
        }

        if (row.bytes > MaxPackModuleBytes || row.offset != PackAligned(end)) {
            return PackInvalid(reason, name, "a module lies outside its place");
        }

        row.path = StringView(reinterpret_cast<const char*>(path.Data()), path.Size());
        row.joins = joins != 0;
        end = row.offset + row.bytes;
        auto inserted = paths.Insert(row.path, at);
        if (!inserted) {
            return PackFailure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return PackInvalid(reason, name, "a module is listed twice");
        }

        static_cast<void>(rows.TryPushBack(row)); // 예약했다
    }

    const uint64 dataBytes = reader.ReadU64LE();
    if (reader.Failed() || dataBytes != end || dataBytes > reader.Remaining()) {
        return PackInvalid(reason, name, "the module data length does not match the table");
    }

    const Span<const uint8> data = reader.Take(static_cast<usize>(dataBytes));
    const uint64 declarationBytes = reader.ReadU64LE();
    if (reader.Failed() || declarationBytes != reader.Remaining()) {
        return PackInvalid(reason, name, "the declaration length does not match the file");
    }

    auto made = UniquePtr<ScriptProgram>::TryMake(allocator);
    if (!made) {
        return PackFailure(made.Error());
    }

    ScriptProgram& program = *made.Value();
    program.strip_ = static_cast<sparks::CodeStrip>(strip);
    if (!program.modules_.TryReserve(count) || !program.pointers_.TryReserve(count) ||
        !program.files_.TryReserve(count) || !program.packages_.TryReserve(count) ||
        !program.groupEnds_.TryReserve(count) ||
        !program.declarations_.TryAppend(reader.Take(static_cast<usize>(declarationBytes)))) {
        return PackFailure(ErrorCode::OutOfMemory);
    }

    uint64 previousEnd = 0;
    for (usize at = 0; at < rows.Size(); ++at) {
        const PackRow& row = rows[at];
        for (uint64 gap = previousEnd; gap < row.offset; ++gap) {
            if (data[static_cast<usize>(gap)] != 0) {
                return PackInvalid(reason, name, "the space between modules is not zero");
            }
        }

        previousEnd = row.offset + row.bytes;
        const Span<const uint8> code =
            data.Slice(static_cast<usize>(row.offset), static_cast<usize>(row.bytes));
        if (!(ContentHasher::Hash(code) == row.hash)) {
            reason.AppendFormat("the cooked Sparks program is not valid: {}: module '{}' does not "
                                "match its hash",
                                name, row.path);
            return PackFailure(ErrorCode::CorruptData);
        }

        auto module = SharedPtr<sparks::BytecodeModule>::TryMake(allocator, allocator);
        if (!module) {
            return PackFailure(module.Error());
        }

        sparks::BytecodeRejection rejection;
        if (auto decoded = sparks::ReadBytecodeFile(code, *module.Value(), rejection); !decoded) {
            if (decoded.Error() == ErrorCode::OutOfMemory) {
                return PackFailure(ErrorCode::OutOfMemory);
            }

            reason.AppendFormat("the cooked Sparks program is not valid: {}: module '{}' could not "
                                "be read ({})",
                                name, row.path, sparks::BytecodeLoadErrorName(rejection.error));
            return PackFailure(ErrorCode::CorruptData);
        }

        const sparks::BytecodeModule& loaded = *module.Value();
        if (loaded.path == sparks::NoBytecodeIndex || loaded.String(loaded.path) != row.path) {
            reason.AppendFormat("the cooked Sparks program is not valid: {}: the entry '{}' holds "
                                "another module",
                                name, row.path);
            return PackFailure(ErrorCode::CorruptData);
        }

        StringBuilder<192> text(allocator);
        text.AppendFormat("{}:{}", name, row.path);
        String file(allocator);
        if (text.HasFailed() || !file.TryAssign(text.View())) {
            return PackFailure(ErrorCode::OutOfMemory);
        }

        static_cast<void>(program.pointers_.TryPushBack(module.Value().Get())); // 예약했다
        static_cast<void>(program.modules_.TryPushBack(Move(module.Value())));  // 예약했다
        static_cast<void>(program.files_.TryPushBack(Move(file)));              // 예약했다
        static_cast<void>(program.packages_.TryPushBack(String(allocator)));    // 묶음에는 없다
        if (row.joins) {
            program.groupEnds_[program.groupEnds_.Size() - 1] = at + 1;
        } else {
            static_cast<void>(program.groupEnds_.TryPushBack(at + 1)); // 예약했다
        }
    }

    return Move(made);
}

} // namespace rocks
