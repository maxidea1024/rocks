#include <HlodBuild/HlodJobFolder.h>

#include "HlodJobFiles.h"

#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

constexpr StringView JobFileName = "Job.bin";
constexpr StringView ResultExtension = ".standin";
constexpr usize MaxJobBytes = usize{64} << 20;
constexpr usize MaxResultBytes = usize{1} << 30;

// 이미 없으면 지운 것과 같다.
Result<void> DeletionResult(platform::FileStatus deleted) noexcept {
    const ErrorCode error = deleted ? ErrorCode::None : FileErrorCode(deleted);
    return error == ErrorCode::None || error == ErrorCode::NotFound ? Result<void>::Success()
                                                                    : Result<void>::Failure(error);
}

Result<void> DeleteFolder(platform::FileSystem& files, StringView folder) noexcept {
    return DeletionResult(platform::DeleteDirectoryTree(files, folder.Data(), folder.ByteCount()));
}

Result<void> DeleteResultFile(platform::FileSystem& files, StringView path) noexcept {
    return DeletionResult(files.Delete(path.Data(), path.ByteCount()));
}

// 결과 파일의 목록이다. 이름이 셀과 층의 id라 차례가 정해진다.
Result<void> ListResults(platform::FileSystem& files, StringView folder,
                         Array<String>& out) noexcept {
    bool exists = false;
    return ListDirectoryFiles(files, folder, ResultExtension, out, exists);
}

} // namespace

HlodJobFolder::HlodJobFolder(Allocator& allocator, platform::FileSystem& files) noexcept
    : allocator_(allocator), files_(files), folder_(allocator), pending_(allocator) {
}

Result<HlodJobStart> HlodJobFolder::Open(StringView root, const Guid& published,
                                         const HlodJobChoice& choice, bool discard) noexcept {
    using Out = Result<HlodJobStart>;
    folder_.Clear();
    isForced_ = choice.force;
    Array<String> names(allocator_);
    bool exists = false;
    if (auto listed = ListDirectoryFolders(files_, root, names, exists); !listed) {
        return Out::Failure(listed.Error());
    }

    for (const String& name : names) {
        auto folder = TryFormat(allocator_, "{}/{}", root, name.View());
        if (!folder) {
            return Out::Failure(folder.Error());
        }

        auto start = Examine(folder.Value().View(), published, choice, discard);
        if (!start) {
            return start;
        }

        if (start.Value() == HlodJobStart::Pending) {
            return start;
        }

        if (start.Value() == HlodJobStart::Resumed) {
            folder_ = Move(folder.Value());
            return start;
        }

        if (auto deleted = DeleteFolder(files_, folder.Value().View()); !deleted) {
            return Out::Failure(deleted.Error());
        }
    }

    auto started = Start(root, published, choice);
    return started ? Out::Success(HlodJobStart::New) : Out::Failure(started.Error());
}

// New면 쓸 수 없는 일이라 지운다.
Result<HlodJobStart> HlodJobFolder::Examine(StringView folder, const Guid& published,
                                            const HlodJobChoice& choice, bool discard) noexcept {
    using Out = Result<HlodJobStart>;
    auto path = TryFormat(allocator_, "{}/{}", folder, JobFileName);
    if (!path) {
        return Out::Failure(path.Error());
    }

    Array<uint8> bytes(allocator_);
    bool exists = false;
    if (auto read = ReadWholeFile(files_, path.Value().View(), MaxJobBytes, bytes, exists); !read) {
        return Out::Failure(read.Error());
    }

    auto job = hlod_job::ReadJob(allocator_, bytes.View());
    if (!job) {
        return job.Error() == ErrorCode::CorruptData ? Out::Success(HlodJobStart::New)
                                                     : Out::Failure(job.Error());
    }

    if (discard) {
        return Out::Success(HlodJobStart::New);
    }

    const bool isSameChoice = job.Value().choice == choice;
    if (job.Value().publishId == published) {
        // 확정까지 하고 멈춘 굽기다. 남은 정리는 새 굽기의 지우는 규칙이 한다.
        isForced_ = isForced_ && !isSameChoice;
        return Out::Success(HlodJobStart::New);
    }

    if (!(job.Value().base == published)) {
        return Out::Success(HlodJobStart::New);
    }

    if (isSameChoice) {
        publishId_ = job.Value().publishId;
        isForced_ = job.Value().isForced;
        return Out::Success(HlodJobStart::Resumed);
    }

    Array<String> results(allocator_);
    if (auto listed = ListResults(files_, folder, results); !listed) {
        return Out::Failure(listed.Error());
    }

    if (results.IsEmpty()) {
        return Out::Success(HlodJobStart::New);
    }

    pending_ = Move(job.Value().choice);
    return Out::Success(HlodJobStart::Pending);
}

Result<void> HlodJobFolder::Start(StringView root, const Guid& published,
                                  const HlodJobChoice& choice) noexcept {
    hlod_job::JobRecord job(allocator_);
    auto id = TryNewGuid();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    job.base = published;
    job.publishId = id.Value();
    job.isForced = isForced_;
    if (auto copied = job.choice.TryCopyFrom(choice); !copied) {
        return copied;
    }

    auto bytes = hlod_job::WriteJob(allocator_, job);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    auto folder = TryFormat(allocator_, "{}/{}", root, job.publishId);
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    auto written = WriteFileAtomically(files_, allocator_, folder.Value().View(), JobFileName,
                                       bytes.Value().View());
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    folder_ = Move(folder.Value());
    publishId_ = job.publishId;
    return Result<void>::Success();
}

Result<String> HlodJobFolder::ResultPath(const Guid& sourceCell,
                                         const AssetId& layer) const noexcept {
    if (folder_.IsEmpty()) {
        return Result<String>::Failure(ErrorCode::InvalidArgument);
    }

    return TryFormat(allocator_, "{}/{}_{}{}", folder_.View(), sourceCell, layer.value,
                     ResultExtension);
}

Result<void> HlodJobFolder::Save(const HlodStandInResult& result) noexcept {
    auto path = ResultPath(result.sourceCell, result.layer);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto bytes = hlod_job::WriteResult(allocator_, result);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    // 다음에 읽지 못할 크기로는 쓰지 않는다.
    if (bytes.Value().Size() > MaxResultBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto written =
        WriteFileAtomically(files_, allocator_, path.Value().View(), bytes.Value().View());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> HlodJobFolder::Load(Array<HlodStandInResult>& out) noexcept {
    Array<String> paths(allocator_);
    if (auto listed = ListResults(files_, folder_.View(), paths); !listed) {
        return listed;
    }

    for (const String& path : paths) {
        Array<uint8> bytes(allocator_);
        bool exists = false;
        if (auto read = ReadWholeFile(files_, path.View(), MaxResultBytes, bytes, exists); !read) {
            return read;
        }

        auto result = hlod_job::ReadResult(allocator_, bytes.View());
        if (!result && result.Error() != ErrorCode::CorruptData) {
            return Result<void>::Failure(result.Error());
        }

        if (!result) {
            if (auto deleted = DeleteResultFile(files_, path.View()); !deleted) {
                return deleted;
            }

            continue;
        }

        if (auto added = out.TryPushBack(Move(result.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> HlodJobFolder::Remove(const Guid& sourceCell, const AssetId& layer) noexcept {
    auto path = ResultPath(sourceCell, layer);
    return path ? DeleteResultFile(files_, path.Value().View())
                : Result<void>::Failure(path.Error());
}

Result<void> HlodJobFolder::Finish() noexcept {
    if (folder_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto deleted = DeleteFolder(files_, folder_.View());
    if (deleted) {
        folder_.Clear();
    }

    return deleted;
}

} // namespace rocks
