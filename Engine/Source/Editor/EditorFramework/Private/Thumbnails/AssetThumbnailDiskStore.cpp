#include "AssetThumbnailDiskStore.h"

#include "AssetThumbnailFile.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

AssetThumbnailDiskStore::AssetThumbnailDiskStore(Allocator& allocator,
                                                 platform::FileSystem& files) noexcept
    : allocator_(allocator), files_(files), directory_(allocator), jobs_(allocator),
      scheduler_(allocator) {
}

AssetThumbnailDiskStore::~AssetThumbnailDiskStore() noexcept {
    if (!started_) {
        return;
    }

    // 맡긴 쓰기는 끝낸다(만든 그림을 버리지 않는다). 일감은 워커가 멈춘 뒤 부순다.
    if (auto stopped = scheduler_.Shutdown(WorkerShutdownMode::Drain); !stopped) {
        Log::Error(LogEditorFramework,
                   "The asset thumbnail worker did not shut down cleanly ({Error})",
                   ErrorCodeName(stopped.Error()));
    }
}

Result<void> AssetThumbnailDiskStore::Start(StringView directory) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto copied = directory_.TryAssign(directory); !copied) {
        return copied;
    }

    if (auto worker = scheduler_.Start(WorkerSchedulerConfig{.workerCount = 1}); !worker) {
        return worker;
    }

    started_ = true;
    return Result<void>::Success();
}

Result<void> AssetThumbnailDiskStore::SubmitTrim() noexcept {
    auto trim = UniquePtr<Job>::TryMake(allocator_, allocator_);
    if (!trim) {
        return Result<void>::Failure(trim.Error());
    }

    trim.Value()->kind = Kind::Trim;
    return Submit(Move(trim.Value()));
}

bool AssetThumbnailDiskStore::IsFinished(const Job& job) noexcept {
    const auto status = job.task.Status();
    if (!status) {
        return true;
    }

    switch (status.Value().state) {
    case WorkerTaskState::Pending:
    case WorkerTaskState::Running:
    case WorkerTaskState::Completing:
        return false;
    case WorkerTaskState::Succeeded:
    case WorkerTaskState::Failed:
    case WorkerTaskState::Cancelled:
        return true;
    }

    return true;
}

void AssetThumbnailDiskStore::Run(Job& job) noexcept {
    switch (job.kind) {
    case Kind::Read: {
        const auto read =
            ReadAssetThumbnail(files_, allocator_, directory_.View(), job.key, job.image);
        job.found = read && read.Value();
        job.error = read ? ErrorCode::None : read.Error();
        return;
    }
    case Kind::Write: {
        const auto written =
            WriteAssetThumbnail(files_, allocator_, directory_.View(), job.key, job.image);
        job.error = written ? ErrorCode::None : written.Error();
        return;
    }
    case Kind::Trim: {
        const auto trimmed = TrimAssetThumbnails(files_, allocator_, directory_.View(),
                                                 AssetThumbnailFolderMaxBytes);
        job.error = trimmed ? ErrorCode::None : trimmed.Error();
        return;
    }
    }
}

Result<void> AssetThumbnailDiskStore::Submit(UniquePtr<Job>&& job) noexcept {
    if (auto reserved = jobs_.TryEnsureCapacity(jobs_.Size() + 1); !reserved) {
        return reserved;
    }

    Job* running = job.Get();
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        allocator_, [this, running](WorkerTaskContext&) noexcept { Run(*running); });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto submitted = scheduler_.Submit(Move(body.Value()));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    running->task = Move(submitted.Value());
    // 위에서 확보했으므로 실패하지 않는다.
    (void)jobs_.TryPushBack(Move(job));
    return Result<void>::Success();
}

AssetThumbnailDiskStore::Job* AssetThumbnailDiskStore::FindRead(const ContentHash& key,
                                                                usize& at) const noexcept {
    for (at = 0; at < jobs_.Size(); ++at) {
        if (jobs_[at]->kind == Kind::Read && jobs_[at]->key == key) {
            return jobs_[at].Get();
        }
    }

    return nullptr;
}

Result<void> AssetThumbnailDiskStore::BeginRead(const ContentHash& key) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    usize at = 0;
    if (FindRead(key, at) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto job = UniquePtr<Job>::TryMake(allocator_, allocator_);
    if (!job) {
        return Result<void>::Failure(job.Error());
    }

    job.Value()->key = key;
    return Submit(Move(job.Value()));
}

AssetThumbnailRead AssetThumbnailDiskStore::PollRead(const ContentHash& key,
                                                     raster::RasterImage& out) noexcept {
    usize at = 0;
    Job* job = FindRead(key, at);
    if (job == nullptr) {
        return AssetThumbnailRead::Missing;
    }

    if (!IsFinished(*job)) {
        return AssetThumbnailRead::Pending;
    }

    hasRead_ = true;
    const bool found = job->found;
    if (found) {
        out = Move(job->image);
    } else if (job->error != ErrorCode::None) {
        Log::Warning(LogEditorFramework,
                     "An asset thumbnail file could not be read ({Error}); it is made again",
                     ErrorCodeName(job->error));
    }

    (void)jobs_.TryRemoveAt(at);
    return found ? AssetThumbnailRead::Found : AssetThumbnailRead::Missing;
}

Result<void> AssetThumbnailDiskStore::Write(const ContentHash& key,
                                            raster::RasterImage&& image) noexcept {
    if (image.format != raster::PixelFormat::RGBA8 || image.width == 0 || image.height == 0 ||
        image.width > AssetThumbnailMaxSize || image.height > AssetThumbnailMaxSize) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!started_) {
        return Result<void>::Success();
    }

    auto job = UniquePtr<Job>::TryMake(allocator_, allocator_);
    if (!job) {
        return Result<void>::Failure(job.Error());
    }

    job.Value()->kind = Kind::Write;
    job.Value()->key = key;
    job.Value()->image = Move(image);
    return Submit(Move(job.Value()));
}

void AssetThumbnailDiskStore::Tick() noexcept {
    for (usize at = jobs_.Size(); at > 0; --at) {
        const Job& job = *jobs_[at - 1];
        if (job.kind == Kind::Read || !IsFinished(job)) {
            continue;
        }

        if (job.error != ErrorCode::None && job.error != reportedError_) {
            Log::Warning(LogEditorFramework,
                         "The asset thumbnail folder could not be updated ({Error}); thumbnails "
                         "are made again the next time the editor starts",
                         ErrorCodeName(job.error));
        }

        reportedError_ = job.error;
        (void)jobs_.TryRemoveAt(at - 1);
    }

    if (!hasRead_ || hasTrimmed_ || !jobs_.IsEmpty()) {
        return;
    }

    hasTrimmed_ = true;
    if (auto trimmed = SubmitTrim(); !trimmed) {
        Log::Warning(LogEditorFramework,
                     "Old asset thumbnails could not be removed ({Error}); it is tried again the "
                     "next time the editor starts",
                     ErrorCodeName(trimmed.Error()));
    }
}

bool AssetThumbnailDiskStore::HasPendingWork() const noexcept {
    // 정리와 쓰기는 화면이 기다리지 않는다. 끝난 것은 다음 프레임이 거둔다.
    for (const UniquePtr<Job>& job : jobs_) {
        if (job->kind == Kind::Read) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
