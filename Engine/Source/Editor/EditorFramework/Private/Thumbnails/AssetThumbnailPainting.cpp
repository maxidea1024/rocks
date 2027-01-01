#include <Core/Function.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPainting.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <RasterCodec/RasterDecode.h>
#include <Task/WorkerScheduler.h>

// Docs/Design/RocksStrata 52.4절 7.
namespace rocks::editor {

namespace {

namespace asset_thumbnail_painting_file {

// 일감과 워커가 나누어 쥐는 것이다. 맡긴 뒤에는 워커만 쓰고, 끝난 것을 본 뒤에는 일감만 읽는다.
struct PaintingWork {
    explicit PaintingWork(Allocator& allocator) noexcept : image(allocator) {
    }

    SharedPtr<AssetThumbnailPainting> painting;
    raster::RasterImage image;
};

bool IsValidImage(const raster::RasterImage& image, int32 maxSize) noexcept {
    const uint32 limit = static_cast<uint32>(maxSize);
    return image.format == raster::PixelFormat::RGBA8 && image.width > 0 && image.height > 0 &&
           image.width <= limit && image.height <= limit &&
           image.pixels.Size() ==
               usize{image.width} * image.height * raster::PixelBytes(image.format);
}

Result<void> Run(PaintingWork& work, const WorkerTaskContext& context, int32 maxSize) noexcept {
    if (context.IsCancellationRequested()) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    if (auto painted = work.painting->Paint(context, work.image); !painted) {
        return painted;
    }

    return IsValidImage(work.image, maxSize) ? Result<void>::Success()
                                             : Result<void>::Failure(ErrorCode::CorruptData);
}

class PaintingJob final : public AssetThumbnailPixelJob {
public:
    PaintingJob(SharedPtr<PaintingWork>&& work, WorkerTaskHandle&& task) noexcept
        : work_(Move(work)), task_(Move(task)) {
    }

    ~PaintingJob() noexcept override {
        // 기다리지 않는다. 일의 재료는 워커가 함께 쥔다.
        (void)task_.RequestCancel();
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        const auto status = task_.Status();
        if (!status) {
            return Result<bool>::Failure(status.Error());
        }

        switch (status.Value().state) {
        case WorkerTaskState::Pending:
        case WorkerTaskState::Running:
        case WorkerTaskState::Completing:
            return Result<bool>::Success(false);
        case WorkerTaskState::Succeeded:
            size = IntVec2(static_cast<int32>(work_->image.width),
                           static_cast<int32>(work_->image.height));
            return Result<bool>::Success(true);
        case WorkerTaskState::Failed:
            return Result<bool>::Failure(status.Value().error);
        case WorkerTaskState::Cancelled:
            break;
        }

        return Result<bool>::Failure(ErrorCode::Cancelled);
    }

    Result<void> Paint(raster::RasterImage& image) noexcept override {
        const raster::RasterImage& painted = work_->image;
        if (image.width != painted.width || image.height != painted.height ||
            image.pixels.Size() != painted.pixels.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        image.pixels.Clear();
        return image.pixels.TryAppend(painted.pixels.View());
    }

private:
    SharedPtr<PaintingWork> work_;
    WorkerTaskHandle task_;
};

} // namespace asset_thumbnail_painting_file

} // namespace

using namespace asset_thumbnail_painting_file;

Result<UniquePtr<AssetThumbnailJob>>
StartThumbnailPainting(const AssetThumbnailArgs& args,
                       SharedPtr<AssetThumbnailPainting> painting) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (!painting || args.maxSize <= 0) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (!args.work.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto work = SharedPtr<PaintingWork>::TryMake(args.allocator, args.allocator);
    if (!work) {
        return Made::Failure(work.Error());
    }

    work.Value()->painting = Move(painting);
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        args.allocator,
        [shared = work.Value(), maxSize = args.maxSize](WorkerTaskContext& context) noexcept {
            if (auto done = Run(*shared, context, maxSize); !done) {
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

    auto job =
        UniquePtr<PaintingJob>::TryMake(args.allocator, Move(work.Value()), Move(task.Value()));
    return job ? Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())))
               : Made::Failure(job.Error());
}

} // namespace rocks::editor
