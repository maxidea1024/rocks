#include "SoundThumbnail.h"

#include "SoundWaveSummary.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AssetRuntime/PackageBulkFile.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

namespace {

// 워커가 하는 일의 재료와 결과다. 일감과 워커가 나누어 쥔다. 일을 건 뒤에는 워커만 쓰고, 끝난 것을
// 본 뒤에는 일감만 읽는다.
struct SoundWaveWork {
    explicit SoundWaveWork(Allocator& allocator) noexcept
        : where(allocator), unsaved(allocator), summary(allocator) {
    }

    SoundSamplesDesc desc;
    // 원본이 파일에 있으면 그 자리다.
    PackageBulkFile where;
    bool isInFile = false;
    // 아직 저장하지 않은 원본이다(isInFile이 거짓일 때).
    Array<uint8> unsaved;
    uint32 columns = 0;
    SoundWaveSummary summary;
};

Result<void> ReadSource(const SoundClip& clip, const EditorPackageInfo& info,
                        SoundWaveWork& out) noexcept {
    if (clip.source.format == SoundSourceStorage::None || clip.source.bulk.IsEmpty() ||
        clip.frameCount == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (info.store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    out.desc = {.format = clip.source.format,
                .channels = clip.channelCount,
                .sampleRate = clip.sampleRate,
                .frames = clip.frameCount};
    auto located = info.store->LocateFile(clip.source.bulk, out.where);
    if (!located) {
        return Result<void>::Failure(located.Error());
    }

    out.isInFile = located.Value();
    if (out.isInFile) {
        return Result<void>::Success();
    }

    auto bytes = info.store->Read(clip.source.bulk);
    return bytes ? out.unsaved.TryAppend(bytes.Value()) : Result<void>::Failure(bytes.Error());
}

Result<void> ReadClip(EditorPackageSet& packages, AssetId asset, SoundWaveWork& out) noexcept {
    auto opened = packages.Open(asset);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const EditorPackageInfo* info = packages.Find(asset);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ObjectRegistry& registry = packages.Registry();
    auto object = registry.FindChild(packages.Access(), opened.Value(), "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto borrowed = registry.Resolve<SoundClip>(packages.Access(), object.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto clip = borrowed.Value().Get();
    return clip ? ReadSource(*clip.Value(), *info, out) : Result<void>::Failure(clip.Error());
}

// 열려 있지 않던 패키지는 다시 닫는다.
Result<void> FindSource(EditorPackageSet& packages, AssetId asset, SoundWaveWork& out) noexcept {
    Array<AssetId> before(out.unsaved.GetAllocator());
    if (auto listed = packages.CollectOpen(before); !listed) {
        return listed;
    }

    auto read = ReadClip(packages, asset, out);
    auto closed = packages.CloseTemporary(before.View());
    if (!read) {
        return read;
    }

    return closed;
}

Result<void> Summarize(SoundWaveWork& work, const WorkerTaskContext& context) noexcept {
    if (context.IsCancellationRequested()) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    if (work.isInFile) {
        Allocator& allocator = work.unsaved.GetAllocator();
        Array<uint8> samples(allocator);
        auto read =
            ReadPackageBulkFile(allocator, platform::PhysicalFileSystem(), work.where, samples);
        if (!read) {
            return read;
        }

        return SummarizeSoundWave(work.desc, samples.View(), work.columns, &context, work.summary);
    }

    return SummarizeSoundWave(work.desc, work.unsaved.View(), work.columns, &context, work.summary);
}

class SoundThumbnailJob final : public AssetThumbnailPixelJob {
public:
    SoundThumbnailJob(SharedPtr<SoundWaveWork>&& work, WorkerTaskHandle&& task, int32 size) noexcept
        : work_(Move(work)), task_(Move(task)), size_(size) {
    }

    ~SoundThumbnailJob() noexcept override {
        // 기다리지 않는다. 일의 재료는 워커가 함께 쥔다.
        (void)task_.RequestCancel();
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        size = IntVec2(size_, size_);
        auto status = task_.Status();
        if (!status) {
            return Result<bool>::Failure(status.Error());
        }

        switch (status.Value().state) {
        case WorkerTaskState::Pending:
        case WorkerTaskState::Running:
        case WorkerTaskState::Completing:
            return Result<bool>::Success(false);
        case WorkerTaskState::Succeeded:
            return Result<bool>::Success(true);
        case WorkerTaskState::Failed:
            return Result<bool>::Failure(status.Value().error);
        case WorkerTaskState::Cancelled:
            break;
        }

        return Result<bool>::Failure(ErrorCode::Cancelled);
    }

    Result<void> Paint(raster::RasterImage& image) noexcept override {
        PaintSoundWave(work_->summary, image);
        return Result<void>::Success();
    }

private:
    SharedPtr<SoundWaveWork> work_;
    WorkerTaskHandle task_;
    int32 size_ = 0;
};

} // namespace

Result<UniquePtr<AssetThumbnailJob>> MakeSoundThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.packages == nullptr || !args.work.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto work = SharedPtr<SoundWaveWork>::TryMake(args.allocator, args.allocator);
    if (!work) {
        return Made::Failure(work.Error());
    }

    work.Value()->columns = static_cast<uint32>(args.maxSize);
    if (auto found = FindSource(*args.packages, args.asset, *work.Value()); !found) {
        return Made::Failure(found.Error());
    }

    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        args.allocator, [shared = work.Value()](WorkerTaskContext& context) noexcept {
            if (auto done = Summarize(*shared, context); !done) {
                context.Fail(done.Error());
            }
        });
    if (!body) {
        return Made::Failure(body.Error());
    }

    auto task = args.work.Execute(Move(body.Value()));
    if (!task) {
        return Made::Failure(task.Error());
    }

    auto job = UniquePtr<SoundThumbnailJob>::TryMake(args.allocator, Move(work.Value()),
                                                     Move(task.Value()), args.maxSize);
    return job ? Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())))
               : Made::Failure(job.Error());
}

} // namespace rocks::editor
