#include "AgentChatDisk.h"

#include "AgentChatPath.h"

#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

Result<void> ResultOf(platform::FileStatus status) noexcept {
    return status ? Result<void>::Success() : Result<void>::Failure(FileErrorCode(status));
}

} // namespace

AgentChatDisk::AgentChatDisk(Allocator& allocator, platform::FileSystem& files) noexcept
    : allocator_(allocator), files_(files), jobs_(allocator) {
}

AgentChatDisk::~AgentChatDisk() noexcept {
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        stopping_ = true;
    }

    changed_.NotifyAll();
    if (thread_.IsJoinable()) {
        static_cast<void>(thread_.Join());
    }
}

void AgentChatDisk::Append(StringView path, StringView bytes) noexcept {
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        if (!jobs_.IsEmpty() && jobs_.Last().work == Work::Append &&
            jobs_.Last().path.View() == path && jobs_.Last().bytes.TryAppend(bytes)) {
            return;
        }
    }

    Put(Work::Append, path, bytes);
}

void AgentChatDisk::Replace(StringView path, StringView bytes) noexcept {
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        // 아직 쓰지 않은 앞 내용은 쓸 까닭이 없다.
        for (Job& job : jobs_) {
            if (job.work == Work::Replace && job.path.View() == path &&
                job.bytes.TryAssign(bytes)) {
                return;
            }
        }
    }

    Put(Work::Replace, path, bytes);
}

void AgentChatDisk::RemoveFolder(StringView path) noexcept {
    Put(Work::RemoveFolder, path, {});
}

void AgentChatDisk::Put(Work work, StringView path, StringView bytes) noexcept {
    if (!thread_.IsJoinable()) {
        platform::ThreadOptions options;
        options.name = "EditorAgentDisk";
        options.priority = platform::ThreadPriority::BelowNormal;
        if (thread_.Start(&WorkThread, this, options) != platform::ThreadStatus::Success) {
            Fail(ErrorCode::DependencyFailed);
            return;
        }
    }

    Job job(allocator_);
    job.work = work;
    Result<void> kept = job.path.TryAssign(path);
    if (kept) {
        kept = job.bytes.TryAssign(bytes);
    }

    if (kept) {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        kept = jobs_.TryPushBack(Move(job));
    }

    if (!kept) {
        Fail(kept.Error());
        return;
    }

    changed_.NotifyAll();
}

void AgentChatDisk::Fail(ErrorCode error) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    failure_ = failure_ == ErrorCode::None ? error : failure_;
}

bool AgentChatDisk::TakeFailure(ErrorCode& error) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    error = failure_;
    failure_ = ErrorCode::None;
    return error != ErrorCode::None;
}

void AgentChatDisk::Flush() noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    while (busy_ || !jobs_.IsEmpty()) {
        static_cast<void>(changed_.Wait(mutex_));
    }
}

void AgentChatDisk::WorkThread(void* disk) noexcept {
    static_cast<AgentChatDisk*>(disk)->Run();
}

void AgentChatDisk::Run() noexcept {
    for (;;) {
        Job job(allocator_);
        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            while (jobs_.IsEmpty() && !stopping_) {
                static_cast<void>(changed_.Wait(mutex_));
            }

            if (jobs_.IsEmpty()) {
                return;
            }

            job = Move(jobs_[0]);
            static_cast<void>(jobs_.TryRemoveAt(0));
            busy_ = true;
        }

        if (auto done = Do(job); !done) {
            Fail(done.Error());
        }

        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            busy_ = false;
        }

        changed_.NotifyAll();
    }
}

Result<void> AgentChatDisk::Do(const Job& job) noexcept {
    const StringView path = job.path.View();
    if (job.work == Work::RemoveFolder) {
        const platform::FileStatus removed =
            platform::DeleteDirectoryTree(files_, path.Data(), path.ByteCount());
        return removed.code == platform::FileCode::NotFound ? Result<void>::Success()
                                                            : ResultOf(removed);
    }

    const StringView folder = AgentPathFolder(path);
    if (auto made = platform::MakeDirectoryTree(files_, folder.Data(), folder.ByteCount());
        !made) {
        return ResultOf(made);
    }

    if (job.work == Work::Append) {
        return DoAppend(job);
    }

    const StringView bytes = job.bytes.View();
    const auto written = WriteFileAtomically(
        files_, allocator_, folder, AgentPathName(path),
        Span<const uint8>(reinterpret_cast<const uint8*>(bytes.Data()), bytes.ByteCount()));
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> AgentChatDisk::DoAppend(const Job& job) noexcept {
    const StringView path = job.path.View();
    platform::File file;
    platform::FileStatus status =
        file.Open(files_, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadWriteExisting);
    if (status.code == platform::FileCode::NotFound) {
        status = file.Open(files_, path.Data(), path.ByteCount(), platform::FileOpenMode::CreateNew);
    }

    if (!status) {
        return ResultOf(status);
    }

    uint64 position = 0;
    status = file.Seek(0, platform::FileSeekOrigin::End, position);
    if (status) {
        status = file.WriteAll(job.bytes.View().Data(), job.bytes.ByteCount()).status;
    }

    const platform::FileStatus closed = file.Close();
    return ResultOf(status ? closed : status);
}

} // namespace rocks::editor
