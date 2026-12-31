#include "BakeWorkerProcess.h"

#include "FindBakeWorker.h"

#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Progress/ChildProgressReader.h>

namespace rocks {

namespace BakeWorkerProcess_cpp {

// 진단과 결과 파일의 상한이다.
constexpr uint64 MaxOutputFileBytes = uint64{256} << 20;

bool IsWorkerExit(const platform::ProcessExit& exit, ignis::BakeWorkerExit code) noexcept {
    return exit.kind == platform::ProcessExitKind::Exited && exit.code == static_cast<uint32>(code);
}

// path의 끝 BakeUnitFileMinBytes byte를 읽는다. 읽지 못했거나 파일이 그보다 작으면 false다.
bool ReadFileTail(StringView path, uint8 (&tail)[ignis::BakeUnitFileMinBytes]) noexcept {
    platform::File file;
    uint64 position = 0;
    return file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                     platform::FileOpenMode::ReadExisting) &&
           file.Seek(-static_cast<int64>(ignis::BakeUnitFileMinBytes),
                     platform::FileSeekOrigin::End, position) &&
           file.ReadExact(tail, ignis::BakeUnitFileMinBytes).status;
}

} // namespace BakeWorkerProcess_cpp

ErrorCode BakeWorkerProcess::Run() noexcept {
    platform::Process process;
    bool isStarted = false;
    if (const ErrorCode error = Start(process, isStarted); error != ErrorCode::None || !isStarted) {
        return error;
    }

    ChildProgressReaderDesc readerDesc;
    readerDesc.parent = desc_.parent;
    readerDesc.cancel = desc_.cancel;
    readerDesc.stallLimitMilliseconds = desc_.stallLimitMilliseconds;
    readerDesc.cancelGraceMilliseconds = desc_.cancelGraceMilliseconds;
    readerDesc.extension = desc_.extension;
    readerDesc.extensionContext = desc_.extensionContext;
    readerDesc.control = desc_.control;
    ChildProgressReader reader(allocator_, readerDesc);
    auto exit = reader.Run(process);
    if (!exit) {
        return exit.Error() == ErrorCode::OutOfMemory
                   ? ErrorCode::OutOfMemory
                   : Fail(ignis::BakeWorkerFailure::Exited, platform::ProcessExit::UnknownCode);
    }

    if (const ErrorCode error = ReadDiagnostics(); error != ErrorCode::None) {
        return error;
    }

    // 취소한 worker가 정리를 끝내지 못해 강제로 끝난 것도 취소다.
    if (!reader.Stalled() && desc_.cancel.IsCancellationRequested() &&
        !BakeWorkerProcess_cpp::IsWorkerExit(exit.Value(), ignis::BakeWorkerExit::Success)) {
        out_.status = BakeWorkerRunStatus::Cancelled;
        return ErrorCode::None;
    }

    return CheckExit(exit.Value(), reader.Stalled());
}

ErrorCode BakeWorkerProcess::BuildArguments() noexcept {
    const auto add = [&](Result<String> text) noexcept {
        if (!text) {
            return text.Error();
        }

        return texts_.TryPushBack(static_cast<String&&>(text.Value())) ? ErrorCode::None
                                                                       : ErrorCode::OutOfMemory;
    };

    Result<String> fixed[] = {
        TryFormat(allocator_, "--scene={}", desc_.scenePath),
        TryFormat(allocator_, "--out={}", desc_.outDirectory),
        TryFormat(allocator_, "--backend=Cpu"),
        TryFormat(allocator_, "--threads={}", desc_.threads),
        TryFormat(allocator_, "--memory-budget-mib={}", desc_.memoryBudgetMiB),
        TryFormat(allocator_, "--progress=jsonl"),
        TryFormat(allocator_, "--parent-control"),
    };
    for (Result<String>& text : fixed) {
        if (const ErrorCode error = add(static_cast<Result<String>&&>(text));
            error != ErrorCode::None) {
            return error;
        }
    }

    if (desc_.preview) {
        if (const ErrorCode error = add(TryFormat(allocator_, "--preview"));
            error != ErrorCode::None) {
            return error;
        }
    }

    for (const StringView extra : desc_.extraArguments) {
        if (const ErrorCode error = add(TryFormat(allocator_, "{}", extra));
            error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

platform::FileStatus BakeWorkerProcess::RemoveOldOutput(StringView path) noexcept {
    const platform::FileStatus removed =
        platform::PhysicalFileSystem().Delete(path.Data(), path.ByteCount());
    return removed.code == platform::FileCode::NotFound ? platform::FileStatus{} : removed;
}

ErrorCode BakeWorkerProcess::RemoveOldOutputs(bool& isRemoved) noexcept {
    const StringView names[] = {ignis::BakeResultFileName, ignis::BakeDiagnosticFileName};
    for (const StringView name : names) {
        auto path = TryFormat(allocator_, "{}/{}", desc_.outDirectory, name);
        if (!path) {
            return path.Error();
        }

        if (const platform::FileStatus removed = RemoveOldOutput(path.Value().View()); !removed) {
            return Fail(ignis::BakeWorkerFailure::NotStarted, removed.nativeError);
        }
    }

    isRemoved = true;
    return ErrorCode::None;
}

ErrorCode BakeWorkerProcess::Start(platform::Process& process, bool& isStarted) noexcept {
    bake_worker::BakeWorkerPath path;
    const StringView worker = bake_worker::FindBakeWorker(desc_.workerPath, path);
    if (worker.IsEmpty()) {
        return Fail(ignis::BakeWorkerFailure::NotStarted, 0);
    }

    // worker가 폴더를 정리하기 전에 죽으면 지난 실행의 진단을 이번 것으로 읽게 된다.
    bool isRemoved = false;
    if (const ErrorCode error = RemoveOldOutputs(isRemoved);
        error != ErrorCode::None || !isRemoved) {
        return error;
    }

    if (const ErrorCode error = BuildArguments(); error != ErrorCode::None) {
        return error;
    }

    Array<platform::ProcessArgument> arguments(allocator_);
    for (const String& text : texts_) {
        const StringView view = text.View();
        if (!arguments.TryPushBack(platform::ProcessArgument{view.Data(), view.ByteCount()})) {
            return ErrorCode::OutOfMemory;
        }
    }

    platform::ProcessStartInfo info;
    info.executable = worker.Data();
    info.executableBytes = worker.ByteCount();
    info.arguments = arguments.Data();
    info.argumentCount = arguments.Size();
    info.input = platform::ProcessStreamMode::Pipe;
    info.output = platform::ProcessStreamMode::Pipe;
    info.priority = platform::ProcessPriority::Low;
    if (const platform::FileStatus started = process.Start(info); !started) {
        return Fail(ignis::BakeWorkerFailure::NotStarted, started.nativeError);
    }

    isStarted = true;
    return ErrorCode::None;
}

ErrorCode BakeWorkerProcess::ReadOutput(StringView name, Array<uint8>& bytes,
                                        bool& isRead) noexcept {
    auto path = TryFormat(allocator_, "{}/{}", desc_.outDirectory, name);
    if (!path) {
        return path.Error();
    }

    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                              BakeWorkerProcess_cpp::MaxOutputFileBytes, bytes, existed);
    isRead = static_cast<bool>(read) && existed;
    return !read && read.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                           : ErrorCode::None;
}

ErrorCode BakeWorkerProcess::ReadDiagnostics() noexcept {
    Array<uint8> bytes(allocator_);
    bool isRead = false;
    if (const ErrorCode error = ReadOutput(ignis::BakeDiagnosticFileName, bytes, isRead);
        error != ErrorCode::None || !isRead) {
        return error;
    }

    // 읽을 수 없는 진단 파일은 없는 것과 같다. 성공 여부는 result.rigr과 종료 코드가 정한다.
    auto list = ignis::ReadBakeDiagnosticFile(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), allocator_);
    if (!list) {
        return list.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::None;
    }

    return out_.diagnostics.TryAppend(list.Value().View()) ? ErrorCode::None
                                                           : ErrorCode::OutOfMemory;
}

bool BakeWorkerProcess::HasError() const noexcept {
    for (const ignis::BakeRunDiagnostic& diagnostic : out_.diagnostics) {
        if (diagnostic.severity == IgnisDiagnosticSeverity::Error) {
            return true;
        }
    }

    return false;
}

ErrorCode BakeWorkerProcess::CheckExit(const platform::ProcessExit& exit,
                                       bool hasStalled) noexcept {
    using namespace BakeWorkerProcess_cpp;
    if (hasStalled) {
        return Fail(ignis::BakeWorkerFailure::Stalled, desc_.stallLimitMilliseconds);
    }

    if (IsWorkerExit(exit, ignis::BakeWorkerExit::Success)) {
        return CheckResult();
    }

    // worker가 이유를 적었으면 종료 코드로 같은 실패를 한 번 더 알리지 않는다.
    return HasError() ? ErrorCode::None : Fail(ignis::BakeWorkerFailure::Exited, exit.code);
}

ErrorCode BakeWorkerProcess::CheckResult() noexcept {
    Array<uint8> bytes(allocator_);
    bool isRead = false;
    if (const ErrorCode error = ReadOutput(ignis::BakeResultFileName, bytes, isRead);
        error != ErrorCode::None) {
        return error;
    }

    if (!isRead) {
        return Fail(ignis::BakeWorkerFailure::ResultUnreadable, 0);
    }

    auto file = ignis::ReadBakeResultFile(bytes.View(), allocator_);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory
                   ? ErrorCode::OutOfMemory
                   : Fail(ignis::BakeWorkerFailure::ResultUnreadable,
                          static_cast<uint64>(file.Error()));
    }

    bool matches = false;
    if (file.Value().sceneRevision == desc_.sceneRevision) {
        if (const ErrorCode error = CheckFiles(file.Value(), matches); error != ErrorCode::None) {
            return error;
        }
    }

    if (matches) {
        out_.file = static_cast<ignis::BakeResultFile&&>(file.Value());
        out_.status = BakeWorkerRunStatus::Ok;
        return ErrorCode::None;
    }

    ignis::BakeRunDiagnostic diagnostic;
    diagnostic.code = IgnisDiagnosticCode::ResultChecksumMismatch;
    diagnostic.severity = IgnisDiagnosticSeverity::Error;
    return out_.diagnostics.TryPushBack(diagnostic) ? ErrorCode::None : ErrorCode::OutOfMemory;
}

ErrorCode BakeWorkerProcess::CheckFiles(const ignis::BakeResultFile& file, bool& matches) noexcept {
    Array<ContentHash> units(allocator_);
    Array<ContentHash> allocations(allocator_);
    bool areRead = false;
    if (const ErrorCode error = ReadHashes(ignis::BakeUnitFolderName, file.unitCount,
                                           &ignis::BakeUnitFileName, units, areRead);
        error != ErrorCode::None || !areRead) {
        return error;
    }

    if (const ErrorCode error = ReadHashes(ignis::BakeAllocationFolderName,
                                           static_cast<uint32>(file.allocations.Size()),
                                           &ignis::BakeAllocationFileName, allocations, areRead);
        error != ErrorCode::None || !areRead) {
        return error;
    }

    Optional<ContentHash> volume;
    if (file.volume.HasValue()) {
        ContentHash hash;
        if (const ErrorCode error = ReadTailHash(ignis::BakeAllocationFolderName,
                                                 ignis::BakeVolumeFileName, hash, areRead);
            error != ErrorCode::None || !areRead) {
            return error;
        }

        volume = hash;
    }

    matches = ignis::HashBakeResult(units.View(), allocations.View(), volume) == file.checksum;
    return ErrorCode::None;
}

ErrorCode BakeWorkerProcess::ReadHashes(StringView folder, uint32 count,
                                        Result<String> (*nameOf)(uint32, Allocator&) noexcept,
                                        Array<ContentHash>& hashes, bool& areRead) noexcept {
    areRead = false;
    for (uint32 index = 0; index < count; ++index) {
        const auto name = nameOf(index, allocator_);
        if (!name) {
            return name.Error();
        }

        ContentHash hash;
        bool isRead = false;
        if (const ErrorCode error = ReadTailHash(folder, name.Value().View(), hash, isRead);
            error != ErrorCode::None || !isRead) {
            return error;
        }

        if (!hashes.TryPushBack(hash)) {
            return ErrorCode::OutOfMemory;
        }
    }

    areRead = true;
    return ErrorCode::None;
}

ErrorCode BakeWorkerProcess::ReadTailHash(StringView folder, StringView name, ContentHash& hash,
                                          bool& isRead) noexcept {
    isRead = false;
    auto path = TryFormat(allocator_, "{}/{}/{}", desc_.outDirectory, folder, name);
    if (!path) {
        return path.Error();
    }

    // 할당 파일과 볼륨 파일의 가장 작은 크기는 단위 파일보다 크다.
    static_assert(ignis::BakedAllocationFileMinBytes >= ignis::BakeUnitFileMinBytes);
    static_assert(ignis::BakedVolumeFileMinBytes >= ignis::BakeUnitFileMinBytes);
    uint8 tail[ignis::BakeUnitFileMinBytes];
    if (!BakeWorkerProcess_cpp::ReadFileTail(path.Value().View(), tail)) {
        return ErrorCode::None;
    }

    // 파일의 내용까지 푸는 일은 읽는 쪽(게시)이 한다. 여기서는 worker가 말한 파일들인지만 본다.
    auto read = ignis::ReadBakeUnitFileHash({tail, ignis::BakeUnitFileMinBytes});
    if (read) {
        hash = read.Value();
        isRead = true;
    }

    return ErrorCode::None;
}

ErrorCode BakeWorkerProcess::Fail(ignis::BakeWorkerFailure failure, uint64 value) noexcept {
    ignis::BakeRunDiagnostic diagnostic;
    diagnostic.code = IgnisDiagnosticCode::WorkerFailed;
    diagnostic.severity = IgnisDiagnosticSeverity::Error;
    diagnostic.detail = static_cast<uint64>(failure);
    diagnostic.values[0] = value;
    return out_.diagnostics.TryPushBack(diagnostic) ? ErrorCode::None : ErrorCode::OutOfMemory;
}

} // namespace rocks
