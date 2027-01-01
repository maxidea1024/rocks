#include <Base/Compiler.h>
#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPainting.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <RasterCodec/RasterDecode.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 워커가 그리는 썸네일 일감의 시험이다(Docs/Design/RocksStrata 52.4절 7): 그림을 옮김, 그리기의
// 오류, 잘못된 그림, 끝나기 전에 버린 일감.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_thumbnail_painting_tests_file {

using namespace rocks;
using editor::AssetThumbnailArgs;
using editor::AssetThumbnailPainting;
using editor::AssetThumbnailWork;
using editor::StartThumbnailPainting;

namespace {

constexpr int32 MaxSize = 8;

// width × height 그림을 value로 채운다. error가 있으면 그리지 않는다.
class FlatPainting final : public AssetThumbnailPainting {
public:
    Result<void> Paint(const WorkerTaskContext&, raster::RasterImage& out) noexcept override {
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        out.format = raster::PixelFormat::RGBA8;
        out.width = width;
        out.height = height;
        if (auto sized = out.pixels.TryResize(usize{width} * height * 4); !sized) {
            return sized;
        }

        for (uint8& pixel : out.pixels) {
            pixel = 77;
        }

        return Result<void>::Success();
    }

    uint32 width = 8;
    uint32 height = 2;
    ErrorCode error = ErrorCode::None;
};

struct PaintingRig {
    PaintingRig() noexcept : workers(allocator) {
        auto made = SharedPtr<FlatPainting>::TryMake(allocator);
        if (made && workers.Start(WorkerSchedulerConfig{.workerCount = 1})) {
            painting = Move(made.Value());
        }
    }

    ~PaintingRig() noexcept {
        CHECK(workers.Shutdown());
    }

    AssetThumbnailArgs Args() noexcept {
        return {.allocator = allocator,
                .asset = {},
                .type = {},
                .work = AssetThumbnailWork::CreateLambda(
                    [this](Function<void(WorkerTaskContext&)>&& body) noexcept {
                        return workers.Submit(Move(body));
                    }),
                .maxSize = MaxSize};
    }

    // 그림을 끝까지 그린 뒤 Prepare의 답이다.
    ErrorCode Run(IntVec2& size) noexcept {
        auto job = StartThumbnailPainting(Args(), SharedPtr<AssetThumbnailPainting>(painting));
        CHECK(workers.Shutdown() && workers.Start(WorkerSchedulerConfig{.workerCount = 1}));
        if (!job) {
            return job.Error();
        }

        const auto prepared = job.Value()->Prepare(size);
        if (!prepared || !prepared.Value()) {
            return prepared ? ErrorCode::NotReady : prepared.Error();
        }

        raster::RasterImage image(allocator);
        image.format = raster::PixelFormat::RGBA8;
        image.width = static_cast<uint32>(size.x);
        image.height = static_cast<uint32>(size.y);
        CHECK(image.pixels.TryResize(usize{image.width} * image.height * 4));
        const auto painted = job.Value()->AsPixelJob()->Paint(image);
        CHECK(painted && image.pixels[0] == 77 && image.pixels[image.pixels.Size() - 1] == 77);
        return painted ? ErrorCode::None : painted.Error();
    }

    SystemAllocator allocator;
    WorkerScheduler workers;
    SharedPtr<FlatPainting> painting;
};

} // namespace

TEST(AssetThumbnailPainting_CopiesTheImage) {
    PaintingRig rig;
    REQUIRE(rig.painting);
    IntVec2 size;
    CHECK(rig.Run(size) == ErrorCode::None && size == IntVec2(8, 2));

    rig.painting->error = ErrorCode::NotFound;
    CHECK(rig.Run(size) == ErrorCode::NotFound);

    // 최대 크기를 넘거나 빈 그림이다.
    rig.painting->error = ErrorCode::None;
    rig.painting->width = 9;
    CHECK(rig.Run(size) == ErrorCode::CorruptData);
    rig.painting->width = 0;
    CHECK(rig.Run(size) == ErrorCode::CorruptData);
}

TEST(AssetThumbnailPainting_RejectsMissingParts) {
    PaintingRig rig;
    REQUIRE(rig.painting);
    CHECK(StartThumbnailPainting(rig.Args(), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(StartThumbnailPainting(
              {.allocator = rig.allocator, .asset = {}, .type = {}, .maxSize = MaxSize},
              SharedPtr<AssetThumbnailPainting>(rig.painting))
              .Error() == ErrorCode::NotReady);
}

// 끝나기 전에 버린 일감은 워커를 기다리지 않는다. 그리는 것은 워커가 놓을 때까지 남는다.
TEST(AssetThumbnailPainting_DropsUnfinishedJob) {
    PaintingRig rig;
    REQUIRE(rig.painting);
    auto gate = rig.workers.TryCreateEvent();
    REQUIRE(gate);
    AssetThumbnailArgs args = rig.Args();
    args.work =
        AssetThumbnailWork::CreateLambda([&](Function<void(WorkerTaskContext&)>&& body) noexcept {
            return rig.workers.Submit(Move(body),
                                      Span<const WorkerTaskHandle>(&gate.Value().Handle(), 1));
        });
    const WeakPtr<FlatPainting> weak(rig.painting);
    {
        auto job = StartThumbnailPainting(args, SharedPtr<AssetThumbnailPainting>(rig.painting));
        REQUIRE(job);
        rig.painting.Reset();
        IntVec2 size;
        const auto waiting = job.Value()->Prepare(size);
        CHECK(waiting && !waiting.Value() && weak.Lock());
    }

    CHECK(gate.Value().TryTrigger());
    CHECK(rig.workers.Shutdown());
    CHECK(!weak.Lock());
    CHECK(rig.workers.Start(WorkerSchedulerConfig{.workerCount = 1}));
}

} // namespace asset_thumbnail_painting_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
