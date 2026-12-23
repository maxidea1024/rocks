#include <ScriptGame/ScriptProgram.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/HashMap.h>
#include <Core/Error.h>
#include <Core/FileError.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/BytecodeFile.h>
#include "ScriptGameAllocator.h"

// 프로그램 목록 읽기다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D4·e2-D3).
namespace rocks {

namespace {

// 목록 형식 번호다(SparksTools 7.5절 — 도구가 쓰는 값).
constexpr int64 ProgramListFormat = 1;

// 목록 파일 크기 상한(16 MiB — SparksTools가 앞 목록을 읽는 상한과 같다)이다.
constexpr uint64 MaxProgramListBytes = 16ull * 1024 * 1024;

// 모듈 파일 크기 상한(64 MiB)이다.
constexpr uint64 MaxProgramModuleBytes = 64ull * 1024 * 1024;

// `cycle`이 없는 항목의 묶음 표지다(하나짜리 묶음).
constexpr int64 ProgramNoCycle = -1;

// 섞인 읽기 문장의 앞부분이다.
constexpr StringView ProgramChanged = "the Sparks program changed while it was read: ";

// 목록 항목 하나의 읽은 값이다(목록 문서의 문자열을 빌린다).
struct ProgramEntry {
    StringView path;
    StringView file;
    StringView fileHash;
    int64 cycle = ProgramNoCycle;
};

Result<UniquePtr<ScriptProgram>> ProgramFailure(ErrorCode error) noexcept {
    return Result<UniquePtr<ScriptProgram>>::Failure(error);
}

// 목록 형식 위반이다(CorruptData).
Result<UniquePtr<ScriptProgram>> ProgramInvalid(StringBuilderBase& reason, StringView list,
                                                StringView why) noexcept {
    reason.AppendFormat("the Sparks program list is not valid: {}: {}", list, why);
    return ProgramFailure(ErrorCode::CorruptData);
}

// text가 소문자 hex 64자인지다.
bool ProgramHexHash(StringView text) noexcept {
    if (text.ByteCount() != ContentHash::HexBytes) {
        return false;
    }

    for (usize at = 0; at < text.ByteCount(); ++at) {
        const char digit = text.Data()[at];
        if (!((digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f'))) {
            return false;
        }
    }

    return true;
}

// file이 목록 폴더 아래 `/` 구분 상대 경로인지다: 비지 않고, 절대·드라이브(':')·역슬래시가 없고,
// 구간이 비거나 `.`·`..`이 아니다.
bool ProgramRelativeFile(StringView file) noexcept {
    if (file.IsEmpty() || file.Data()[0] == '/') {
        return false;
    }

    usize start = 0;
    for (usize at = 0; at <= file.ByteCount(); ++at) {
        const char letter = at < file.ByteCount() ? file.Data()[at] : '/';
        if (letter == '\\' || letter == ':') {
            return false;
        }

        if (letter != '/') {
            continue;
        }

        const StringView segment(file.Data() + start, at - start);
        if (segment.IsEmpty() || segment == "." || segment == "..") {
            return false;
        }

        start = at + 1;
    }

    return true;
}

// path 파일을 out에 읽는다(limit 초과는 Overflow로 돌려준다 — 부르는 쪽이 문장을 정한다).
platform::FileStatus ProgramReadFile(platform::FileSystem& files, StringView path, uint64 limit,
                                     Array<uint8>& out) noexcept {
    platform::File file;
    const platform::FileStatus opened =
        file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
    if (!opened) {
        return opened;
    }

    uint64 size = 0;
    platform::FileStatus status = file.Size(size);
    if (status && size > limit) {
        status = platform::FileStatus{platform::FileCode::Overflow, 0};
    }

    if (status && !out.TryResize(static_cast<usize>(size))) {
        status = platform::FileStatus{platform::FileCode::OutOfMemory, 0};
    }

    if (status && size != 0) {
        status = file.ReadExact(out.Data(), out.Size()).status;
    }

    const platform::FileStatus closed = file.Close();
    return status ? closed : status;
}

// 목록을 읽어 뺀 코드를 strip에, 항목을 entries에 채운다.
Result<void> ProgramReadEntries(const JsonValue& root, StringView list, sparks::CodeStrip& strip,
                                Array<ProgramEntry>& entries, StringBuilderBase& reason) noexcept {
    auto invalid = [&](StringView why) noexcept {
        reason.AppendFormat("the Sparks program list is not valid: {}: {}", list, why);
        return Result<void>::Failure(ErrorCode::CorruptData);
    };
    if (!root.IsObject()) {
        return invalid("the list is not a JSON object");
    }

    const JsonValue format = root.Find("format");
    if (!format.IsValid()) {
        return invalid("'format' is missing");
    }

    auto number = format.TryGetInt64();
    if (!number) {
        return invalid("'format' is not an integer");
    }

    if (number.Value() != ProgramListFormat) {
        reason.AppendFormat("the Sparks program list format {} is not supported: {}",
                            number.Value(), list);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue stripped = root.Find("strip");
    if (stripped.IsValid() &&
        (!stripped.IsString() || !sparks::ParseCodeStrip(stripped.GetString(), strip))) {
        return invalid("'strip' is not \"server\" or \"client\"");
    }

    const JsonValue modules = root.Find("modules");
    if (!modules.IsValid() || !modules.IsArray()) {
        return invalid("'modules' is not an array");
    }

    if (!entries.TryReserve(modules.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const StringView keys[] = {"package", "path", "file", "fileHash"};
    for (usize at = 0; at < modules.Size(); ++at) {
        const JsonValue item = modules.At(at);
        if (!item.IsObject()) {
            return invalid("a module entry is not an object");
        }

        StringView values[4];
        for (usize key = 0; key < 4; ++key) {
            const JsonValue value = item.Find(keys[key]);
            if (!value.IsValid() || !value.IsString() || value.GetString().IsEmpty()) {
                reason.AppendFormat(
                    "the Sparks program list is not valid: {}: module entry {} has no '{}' string",
                    list, at, keys[key]);
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            values[key] = value.GetString();
        }

        ProgramEntry entry;
        entry.path = values[1];
        entry.file = values[2];
        entry.fileHash = values[3];
        if (!ProgramHexHash(entry.fileHash)) {
            reason.AppendFormat("the Sparks program list is not valid: {}: module '{}' has a "
                                "'fileHash' that is not 64 lowercase hex digits",
                                list, entry.path);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (!ProgramRelativeFile(entry.file)) {
            reason.AppendFormat("the Sparks program list is not valid: {}: module '{}' has a "
                                "'file' that is not a relative path below the list folder",
                                list, entry.path);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const JsonValue cycle = item.Find("cycle");
        if (cycle.IsValid()) {
            auto group = cycle.TryGetInt64();
            if (!group || group.Value() < 0) {
                reason.AppendFormat("the Sparks program list is not valid: {}: module '{}' has a "
                                    "'cycle' that is not a non-negative integer",
                                    list, entry.path);
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            entry.cycle = group.Value();
        }

        static_cast<void>(entries.TryPushBack(entry)); // 예약했다
    }

    return Result<void>::Success();
}

// entries의 같은 경로·떨어진 cycle을 보고 묶음 끝을 groupEnds에 채운다.
Result<void> ProgramGroups(Span<const ProgramEntry> entries, StringView list, Allocator& allocator,
                           Array<usize>& groupEnds, StringBuilderBase& reason) noexcept {
    HashMap<StringView, usize> paths(allocator);
    HashMap<int64, usize> cycles(allocator);
    if (!paths.Reserve(entries.Size()) || !groupEnds.TryReserve(entries.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < entries.Size(); ++at) {
        const ProgramEntry& entry = entries[at];
        auto inserted = paths.Insert(entry.path, at);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            reason.AppendFormat(
                "the Sparks program list is not valid: {}: module '{}' is listed twice", list,
                entry.path);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 앞 항목과 같은 cycle이면 그 묶음에 든다.
        const bool joins =
            at > 0 && entry.cycle != ProgramNoCycle && entries[at - 1].cycle == entry.cycle;
        if (joins) {
            groupEnds[groupEnds.Size() - 1] = at + 1;
            continue;
        }

        if (entry.cycle != ProgramNoCycle) {
            auto first = cycles.Insert(entry.cycle, at);
            if (!first) {
                return Result<void>::Failure(first.Error());
            }

            if (first.Value() == InsertOutcome::AlreadyPresent) {
                reason.AppendFormat("the Sparks program list is not valid: {}: cycle {} is not "
                                    "contiguous (module '{}')",
                                    list, entry.cycle, entry.path);
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        static_cast<void>(groupEnds.TryPushBack(at + 1)); // 예약했다
    }

    return Result<void>::Success();
}

} // namespace

ScriptProgram::ScriptProgram() noexcept
    : modules_(detail::ScriptGameAllocator()), pointers_(detail::ScriptGameAllocator()),
      files_(detail::ScriptGameAllocator()), groupEnds_(detail::ScriptGameAllocator()) {
}

Result<void> ScriptProgram::ShareUnchangedModules(const ScriptProgram& previous) noexcept {
    // 앞 세대의 경로 → 번호 표(모듈 경로는 목록 안에서 하나다 — Load가 같은 path를 거부한다).
    HashMap<StringView, usize> earlier(detail::ScriptGameAllocator());
    if (auto reserved = earlier.Reserve(previous.modules_.Size()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < previous.modules_.Size(); ++at) {
        const sparks::BytecodeModule& module = *previous.modules_[at];
        if (module.path != sparks::NoBytecodeIndex) {
            static_cast<void>(earlier.Insert(module.String(module.path), at)); // 예약했다
        }
    }

    for (usize at = 0; at < modules_.Size(); ++at) {
        const sparks::BytecodeModule& mine = *modules_[at];
        const usize* found =
            mine.path == sparks::NoBytecodeIndex ? nullptr : earlier.Find(mine.String(mine.path));
        if (found == nullptr || ScriptModuleRevisionChanged(*previous.modules_[*found], mine)) {
            continue;
        }

        modules_[at] = previous.modules_[*found];
        pointers_[at] = modules_[at].Get();
    }

    return Result<void>::Success();
}

Span<const sparks::BytecodeModule* const> ScriptProgram::Group(usize index) const noexcept {
    const usize begin = index > 0 ? groupEnds_[index - 1] : 0;
    return Span<const sparks::BytecodeModule* const>(pointers_.Data() + begin,
                                                     groupEnds_[index] - begin);
}

Result<UniquePtr<ScriptProgram>> ScriptProgram::Load(platform::FileSystem& files,
                                                     StringView programFile,
                                                     StringBuilderBase& reason) noexcept {
    Allocator& allocator = detail::ScriptGameAllocator();
    // 목록.
    Array<uint8> bytes(allocator);
    const platform::FileStatus listed =
        ProgramReadFile(files, programFile, MaxProgramListBytes, bytes);
    if (!listed) {
        if (listed.code == platform::FileCode::NotFound) {
            reason.AppendFormat("the Sparks program list was not found: {}", programFile);
            return ProgramFailure(ErrorCode::NotFound);
        }

        if (listed.code == platform::FileCode::Overflow) {
            return ProgramInvalid(reason, programFile, "the list is larger than 16 MiB");
        }

        const ErrorCode error = FileErrorCode(listed);
        reason.AppendFormat("the Sparks program list could not be read: {} ({})", programFile,
                            ErrorCodeName(error));
        return ProgramFailure(error);
    }

    JsonDocument document(allocator);
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (!parsed.Succeeded()) {
        reason.AppendFormat(
            "the Sparks program list is not valid: {}: not JSON (line {}, column {})", programFile,
            parsed.position.line, parsed.position.column);
        return ProgramFailure(ErrorCode::CorruptData);
    }

    Array<ProgramEntry> entries(allocator);
    sparks::CodeStrip strip = sparks::CodeStrip::None;
    if (auto read = ProgramReadEntries(document.Root(), programFile, strip, entries, reason);
        !read) {
        return ProgramFailure(read.Error());
    }

    auto made = UniquePtr<ScriptProgram>::TryMake(allocator);
    if (!made) {
        return ProgramFailure(made.Error());
    }

    ScriptProgram& program = *made.Value();
    program.strip_ = strip;
    if (auto grouped =
            ProgramGroups(entries.View(), programFile, allocator, program.groupEnds_, reason);
        !grouped) {
        return ProgramFailure(grouped.Error());
    }

    if (!program.modules_.TryReserve(entries.Size()) ||
        !program.pointers_.TryReserve(entries.Size()) ||
        !program.files_.TryReserve(entries.Size())) {
        return ProgramFailure(ErrorCode::OutOfMemory);
    }

    // 모듈 파일(목록 폴더 기준).
    auto folder = Path::Parent(programFile);
    if (!folder) {
        reason.AppendFormat("the Sparks program list path cannot be used: {}", programFile);
        return ProgramFailure(folder.Error());
    }

    char hex[ContentHash::HexBytes + 1];
    for (const ProgramEntry& entry : entries) {
        String joined(allocator);
        if (folder.Value().IsEmpty()) {
            if (auto assigned = joined.TryAssign(entry.file); !assigned) {
                return ProgramFailure(assigned.Error());
            }
        } else {
            auto combined = Path::Combine(allocator, folder.Value(), entry.file);
            if (!combined) {
                return ProgramFailure(combined.Error());
            }

            joined = Move(combined.Value());
        }

        const StringView path = joined.View();
        bytes.Clear();
        const platform::FileStatus read =
            ProgramReadFile(files, path, MaxProgramModuleBytes, bytes);
        if (!read) {
            if (read.code == platform::FileCode::NotFound) {
                // 읽는 중 바뀐 프로그램이거나 덜 복사된 출력이다(리뷰 nit — 둘을 가리지 않는다).
                reason.AppendFormat("the Sparks module file is missing: {} (the program changed "
                                    "while it was read, or the output is incomplete)",
                                    path);
                return ProgramFailure(ErrorCode::Busy);
            }

            if (read.code == platform::FileCode::Overflow) {
                reason.AppendFormat("the Sparks module file is larger than 64 MiB: {}", path);
                return ProgramFailure(ErrorCode::CorruptData);
            }

            const ErrorCode error = FileErrorCode(read);
            reason.AppendFormat("the Sparks module file could not be read: {} ({})", path,
                                ErrorCodeName(error));
            return ProgramFailure(error);
        }

        ContentHasher::Hash(bytes.View()).ToHex(hex);
        if (StringView(hex, ContentHash::HexBytes) != entry.fileHash) {
            reason.AppendFormat("{}{}", ProgramChanged, path);
            return ProgramFailure(ErrorCode::Busy);
        }

        auto module = SharedPtr<sparks::BytecodeModule>::TryMake(allocator, allocator);
        if (!module) {
            return ProgramFailure(module.Error());
        }

        sparks::BytecodeRejection rejection;
        if (auto decoded = sparks::ReadBytecodeFile(bytes.View(), *module.Value(), rejection);
            !decoded) {
            if (decoded.Error() == ErrorCode::OutOfMemory) {
                return ProgramFailure(ErrorCode::OutOfMemory);
            }

            reason.AppendFormat("the Sparks module '{}' could not be read: {} ({})", entry.path,
                                sparks::BytecodeLoadErrorName(rejection.error), path);
            return ProgramFailure(ErrorCode::CorruptData);
        }

        const sparks::BytecodeModule& loaded = *module.Value();
        const StringView loadedPath =
            loaded.path == sparks::NoBytecodeIndex ? StringView() : loaded.String(loaded.path);
        if (loadedPath != entry.path) {
            reason.AppendFormat("the Sparks program list is not valid: {}: module '{}' is read "
                                "from {}, which holds module '{}'",
                                programFile, entry.path, path, loadedPath);
            return ProgramFailure(ErrorCode::CorruptData);
        }

        static_cast<void>(program.pointers_.TryPushBack(module.Value().Get())); // 예약했다
        static_cast<void>(program.modules_.TryPushBack(Move(module.Value())));  // 예약했다
        static_cast<void>(program.files_.TryPushBack(Move(joined)));            // 예약했다
    }

    return Move(made);
}

} // namespace rocks
