#include "ScriptModulesAllocator.h"

#include <Base/Endian.h>
#include <Core/Algorithms.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Hash/Crc32.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <ScriptModules/ScriptModulePackage.h>
#include <ScriptRuntime/ScriptModuleReferences.h>
#include <SparksVm/Bytecode.h>

// 외부 스크립트 모듈 꾸러미(`.sparkmod`)의 쓰기와 읽기다(Docs/Design/SparksRelease.ko.md 7.1절).
namespace rocks {

namespace {

constexpr uint8 ModuleMagic[4] = {'S', 'P', 'M', 'D'};
constexpr uint32 ModuleFormatVersion = 1;
constexpr uint32 MaxModuleDependencies = 65536;
constexpr uint32 MaxDependencyPathBytes = 4096;
constexpr usize ModuleCrcBytes = 4;

// 의존 행의 고정 칸(경로 길이, hash) byte 수다.
constexpr usize DependencyRowBytes = 4 + ContentHash::Bytes;
static_assert(sizeof(ContentHash::bytes) == sparks::BytecodeHashBytes);

Result<UniquePtr<ScriptModulePackage>> ModuleFailure(ErrorCode error) noexcept {
    return Result<UniquePtr<ScriptModulePackage>>::Failure(error);
}

Result<UniquePtr<ScriptModulePackage>> ModuleInvalid(StringBuilderBase& reason,
                                                     StringView why) noexcept {
    reason.AppendFormat("the Sparks module package is not valid: {}", why);
    return ModuleFailure(ErrorCode::CorruptData);
}

StringView ModulePathOf(const sparks::BytecodeModule& module) noexcept {
    return module.path == sparks::NoBytecodeIndex ? StringView() : module.String(module.path);
}

} // namespace

bool IsScriptModuleName(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > ScriptModuleNameMaxBytes || name.Data()[0] < 'A' ||
        name.Data()[0] > 'Z') {
        return false;
    }

    for (char letter : name) {
        if (!((letter >= 'A' && letter <= 'Z') || (letter >= 'a' && letter <= 'z') ||
              (letter >= '0' && letter <= '9') || letter == '_')) {
            return false;
        }
    }

    return true;
}

ScriptModulePackage::ScriptModulePackage() noexcept
    : name_(detail::ScriptModulesAllocator()), dependencies_(detail::ScriptModulesAllocator()) {
}

const ScriptModuleDependency* ScriptModulePackage::FindDependency(StringView path) const noexcept {
    const Span<const ScriptModuleDependency> rows = dependencies_.View();
    const usize at = algo::LowerBound(
        rows, path, [](const ScriptModuleDependency& row, StringView key) noexcept {
            return StringView::CompareBytes(row.path.View(), key) < 0;
        });
    return at < rows.Size() && rows[at].path.View() == path ? &rows[at] : nullptr;
}

Result<void> ScriptModulePackage::Write(const ScriptProgram& program, StringView name,
                                        Array<uint8>& out, StringBuilderBase& reason) noexcept {
    out.Clear();
    if (!IsScriptModuleName(name)) {
        reason.AppendFormat("'{}' is not a Sparks package name", name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto selected = program.SelectPackage(name);
    if (!selected) {
        reason.AppendFormat("the modules of package '{}' could not be taken from the program ({})",
                            name, ErrorCodeName(selected.Error()));
        return Result<void>::Failure(selected.Error());
    }

    if (selected.Value()->ModuleCount() == 0) {
        reason.AppendFormat("the program has no module of package '{}'", name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::ScriptModulesAllocator();
    Array<const sparks::BytecodeModule*> others(allocator);
    if (!others.TryReserve(program.ModuleCount())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < program.ModuleCount(); ++at) {
        if (program.ModulePackage(at) != name) {
            static_cast<void>(others.TryPushBack(&program.Module(at))); // 예약했다
        }
    }

    if (others.Size() > MaxModuleDependencies) {
        reason.AppendFormat("the program has more than {} game modules", MaxModuleDependencies);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 표는 경로 순이다: 목록의 적재 순서가 바뀌어도 byte가 같다.
    others.Sort(
        [](const sparks::BytecodeModule* left, const sparks::BytecodeModule* right) noexcept {
            return StringView::CompareBytes(ModulePathOf(*left), ModulePathOf(*right)) < 0;
        });

    Array<uint8> pack(allocator);
    if (auto packed = selected.Value()->WritePack(pack); !packed) {
        reason.AppendFormat("the modules of package '{}' could not be written ({})", name,
                            ErrorCodeName(packed.Error()));
        return packed;
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(ModuleMagic, sizeof(ModuleMagic)));
    writer.WriteU32LE(ModuleFormatVersion);
    writer.WriteU32LE(static_cast<uint32>(name.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
    writer.WriteU32LE(static_cast<uint32>(others.Size()));
    for (const sparks::BytecodeModule* other : others) {
        const StringView path = ModulePathOf(*other);
        if (path.IsEmpty() || path.ByteCount() > MaxDependencyPathBytes) {
            reason.Append("a game module path is empty or longer than 4096 bytes");
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        writer.WriteU32LE(static_cast<uint32>(path.ByteCount()));
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount()));
        writer.WriteBytes(Span<const uint8>(other->interfaceHash));
    }

    writer.WriteU64LE(pack.Size());
    writer.WriteBytes(pack.View());
    if (writer.Failed()) {
        return writer.Status();
    }

    if (writer.Size() + ModuleCrcBytes > ScriptModulePackageMaxBytes) {
        reason.AppendFormat("the package of '{}' is larger than 256 MiB", name);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    writer.WriteU32LE(Crc32(out.View()));
    return writer.Status();
}

Result<UniquePtr<ScriptModulePackage>>
ScriptModulePackage::Read(Span<const uint8> bytes, StringBuilderBase& reason) noexcept {
    if (bytes.Size() > ScriptModulePackageMaxBytes) {
        return ModuleInvalid(reason, "the file is larger than 256 MiB");
    }

    // 버전은 crc보다 먼저 본다: 다른 버전의 파일은 손상이 아니라 다시 만들 파일이다.
    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(sizeof(ModuleMagic));
    const uint32 format = reader.ReadU32LE();
    if (reader.Failed() || reader.Remaining() < ModuleCrcBytes) {
        return ModuleInvalid(reason, "the file is too short");
    }

    if (platform::MemoryCompare(magic.Data(), ModuleMagic, sizeof(ModuleMagic)) != 0) {
        return ModuleInvalid(reason, "the file does not start with SPMD");
    }

    if (format != ModuleFormatVersion) {
        reason.AppendFormat("the Sparks module package was made by another engine version (format "
                            "{}; this executable reads format {}); build the module again",
                            format, ModuleFormatVersion);
        return ModuleFailure(ErrorCode::Unsupported);
    }

    const usize body = bytes.Size() - ModuleCrcBytes;
    if (Crc32(bytes.Slice(0, body)) != LoadLittleEndian<uint32>(bytes.Data() + body)) {
        return ModuleInvalid(reason, "the checksum does not match");
    }

    reader = ByteReader(bytes.Slice(0, body));
    static_cast<void>(reader.Skip(sizeof(ModuleMagic) + 4)); // 위에서 읽었다
    const uint32 nameBytes = reader.ReadU32LE();
    if (reader.Failed() || nameBytes > ScriptModuleNameMaxBytes) {
        return ModuleInvalid(reason, "the module name length is out of range");
    }

    const Span<const uint8> nameText = reader.Take(nameBytes);
    const uint32 count = reader.ReadU32LE();
    if (reader.Failed()) {
        return ModuleInvalid(reason, "the module header is cut off");
    }

    const StringView name(reinterpret_cast<const char*>(nameText.Data()), nameText.Size());
    if (!IsScriptModuleName(name)) {
        return ModuleInvalid(reason, "the module name is not a Sparks package name");
    }

    if (count > MaxModuleDependencies || count > reader.Remaining() / DependencyRowBytes) {
        return ModuleInvalid(reason, "the game module count is out of range");
    }

    Allocator& allocator = detail::ScriptModulesAllocator();
    auto made = UniquePtr<ScriptModulePackage>::TryMake(allocator);
    if (!made) {
        return ModuleFailure(made.Error());
    }

    ScriptModulePackage& package = *made.Value();
    if (!package.name_.TryAssign(name) || !package.dependencies_.TryReserve(count)) {
        return ModuleFailure(ErrorCode::OutOfMemory);
    }

    for (uint32 at = 0; at < count; ++at) {
        const uint32 pathBytes = reader.ReadU32LE();
        if (reader.Failed() || pathBytes == 0 || pathBytes > MaxDependencyPathBytes) {
            return ModuleInvalid(reason, "a game module path length is out of range");
        }

        const Span<const uint8> pathText = reader.Take(pathBytes);
        ScriptModuleDependency row(allocator);
        static_cast<void>(
            reader.ReadInto(Span<uint8>(row.interfaceHash.bytes, ContentHash::Bytes)));
        if (reader.Failed()) {
            return ModuleInvalid(reason, "the game module table is cut off");
        }

        const StringView path(reinterpret_cast<const char*>(pathText.Data()), pathText.Size());
        // 엄격한 오름차순이라 같은 경로도 여기서 걸린다.
        if (at != 0 &&
            StringView::CompareBytes(package.dependencies_[at - 1].path.View(), path) >= 0) {
            return ModuleInvalid(reason, "the game module table is not in path order");
        }

        if (auto assigned = row.path.TryAssign(path); !assigned) {
            // 잘못된 UTF-8은 할당 실패가 아니라 손상이다.
            return assigned.Error() == ErrorCode::OutOfMemory
                       ? ModuleFailure(ErrorCode::OutOfMemory)
                       : ModuleInvalid(reason, "a game module path is not UTF-8");
        }

        static_cast<void>(package.dependencies_.TryPushBack(Move(row))); // 예약했다
    }

    const uint64 packBytes = reader.ReadU64LE();
    if (reader.Failed() || packBytes != reader.Remaining()) {
        return ModuleInvalid(reason, "the program length does not match the file");
    }

    auto program =
        ScriptProgram::LoadPack(reader.Take(static_cast<usize>(packBytes)), name, reason);
    if (!program) {
        return ModuleFailure(program.Error());
    }

    if (program.Value()->ModuleCount() == 0) {
        return ModuleInvalid(reason, "the package holds no module");
    }

    // 묶음 안의 모듈이 게임 모듈 표에도 있으면 어느 쪽을 쓸지 정할 수 없다.
    for (usize at = 0; at < program.Value()->ModuleCount(); ++at) {
        if (package.FindDependency(ModulePathOf(program.Value()->Module(at))) != nullptr) {
            return ModuleInvalid(reason, "a module is also listed as a game module");
        }
    }

    package.program_ = Move(program.Value());
    // 표에 없는 경로를 쓰는 bytecode는 interface를 맞춰 보지 않은 채 묶이게 된다.
    const auto isKnown = [](void* context, StringView path) noexcept {
        const auto& self = *static_cast<const ScriptModulePackage*>(context);
        bool known = self.FindDependency(path) != nullptr;
        for (usize at = 0; at < self.program_->ModuleCount() && !known; ++at) {
            known = ModulePathOf(self.program_->Module(at)) == path;
        }

        return known;
    };
    for (usize at = 0; at < package.program_->ModuleCount(); ++at) {
        const StringView unknown =
            FindUnknownModuleReference(package.program_->Module(at), isKnown, &package);
        if (!unknown.IsEmpty()) {
            reason.AppendFormat("the Sparks module package is not valid: it uses the module '{}', "
                                "which is not in its game module table",
                                unknown);
            return ModuleFailure(ErrorCode::CorruptData);
        }
    }

    return Move(made);
}

} // namespace rocks
