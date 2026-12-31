#include "../Private/CompositeFontEdits.h"
#include "../Private/FontEditorSelfCheck.h"
#include "../Private/FontThumbnail.h"
#include "PrebakedFontBench.h"

#include <Base/Compiler.h>
#include <Core/Function.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <Object/NativeClass.h>
#include <RasterCodec/RasterDecode.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 글꼴 썸네일 일감의 시험이다(Docs/Design/Font 17.8절): 열지 않은 글꼴과 연 글꼴, 저장하지 않은
// 편집, 미리 구운 페이지, 그림이 없는 글꼴.
#if ROCKS_WITH_EDITOR_DATA

namespace font_thumbnail_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::AssetThumbnailArgs;
using editor::AssetThumbnailWork;
using editor::MakeFontThumbnail;

namespace {

constexpr int32 ImageSize = 128;

struct ThumbnailBench {
    ThumbnailBench(AssetEnv& env, EditorPackageSet& packages) noexcept
        : allocator(env.allocator), packages(packages), workers(env.allocator),
          image(env.allocator) {
        ready = textlayouttest::EnsureTextLibraries() && Start();
    }

    ~ThumbnailBench() noexcept {
        CHECK(workers.Shutdown());
    }

    AssetThumbnailArgs Args(AssetId asset) noexcept {
        return {.allocator = allocator,
                .asset = asset,
                .type = ObjectTypeIdOf<Font>(),
                .packages = &packages,
                .work = AssetThumbnailWork::CreateLambda(
                    [this](Function<void(WorkerTaskContext&)>&& body) noexcept {
                        return workers.Submit(Move(body));
                    }),
                .maxSize = ImageSize};
    }

    // asset의 썸네일을 image에 그린다. 연 패키지의 수는 그대로여야 한다.
    ErrorCode Paint(AssetId asset) noexcept {
        Array<AssetId> before(allocator);
        Array<AssetId> after(allocator);
        CHECK(packages.CollectOpen(before));
        auto job = MakeFontThumbnail(Args(asset));
        CHECK(packages.CollectOpen(after) && after.Size() == before.Size());
        // 맡긴 일이 모두 끝날 때까지 기다린다.
        CHECK(workers.Shutdown() && Start());
        if (!job) {
            return job.Error();
        }

        IntVec2 size;
        const auto ready_ = job.Value()->Prepare(size);
        if (!ready_ || !ready_.Value()) {
            return ready_ ? ErrorCode::NotReady : ready_.Error();
        }

        image.format = raster::PixelFormat::RGBA8;
        image.width = static_cast<uint32>(size.x);
        image.height = static_cast<uint32>(size.y);
        const auto painted = image.pixels.TryResize(usize{image.width} * image.height * 4)
                                 ? job.Value()->AsPixelJob()->Paint(image)
                                 : Result<void>::Failure(ErrorCode::OutOfMemory);
        return painted ? ErrorCode::None : painted.Error();
    }

    // 흰 화소의 수다.
    usize InkCount() const noexcept {
        usize count = 0;
        for (usize index = 0; index < image.pixels.Size(); index += 4) {
            count += image.pixels[index] >= 128 ? 1 : 0;
        }

        return count;
    }

    Allocator& allocator;
    EditorPackageSet& packages;
    WorkerScheduler workers;
    raster::RasterImage image;
    bool ready = false;

private:
    bool Start() noexcept {
        return static_cast<bool>(workers.Start(WorkerSchedulerConfig{.workerCount = 1}));
    }
};

} // namespace

TEST(FontThumbnail_PaintsClosedFont) {
    AssetEnv env;
    font_face_test::FontFaceBench faces(env, "font-thumb-closed", "font-thumb-closed-engine");
    REQUIRE(faces.ready && faces.Put(font_import_test::RobotoPath, "Title.ttf") &&
            faces.Session().Import(faces.scene.SourcePath("Title.ttf").View(),
                                   font_face_test::TitlePath, faces.report));
    const AssetIndexEntry* const entry = faces.scene.scene.Entry("/Game/Title_Font");
    REQUIRE(entry != nullptr);
    const AssetId font = entry->id;
    ThumbnailBench bench(env, faces.Packages());
    REQUIRE(bench.ready && faces.Packages().Find(font) == nullptr);
    CHECK(bench.Paint(font) == ErrorCode::None);
    CHECK(bench.image.width == 128 && bench.image.height == 128 && bench.InkCount() > 20);
    CHECK(faces.Packages().Find(font) == nullptr);

    AssetThumbnailArgs unbound = bench.Args(font);
    unbound.packages = nullptr;
    CHECK(MakeFontThumbnail(unbound).Error() == ErrorCode::NotReady);
    CHECK(MakeFontThumbnail({.allocator = env.allocator,
                             .asset = font,
                             .type = ObjectTypeIdOf<Font>(),
                             .packages = &faces.Packages(),
                             .maxSize = ImageSize})
              .Error() == ErrorCode::NotReady);
}

// 열어 고친 것은 저장하지 않아도 보인다.
TEST(FontThumbnail_FollowsUnsavedEdits) {
    AssetEnv env;
    font_test::FontBench font(env, "font-thumb-edits", "font-thumb-edits-engine");
    REQUIRE(font.ready);
    ThumbnailBench bench(env, font.Packages());
    REQUIRE(bench.ready && bench.Paint(font.asset) == ErrorCode::None);
    const usize one = bench.InkCount();
    REQUIRE(editor::AddSelfCheckEntry(env.allocator, {.document = font.document,
                                                      .commands = &font.faces.commands,
                                                      .packages = &font.Packages(),
                                                      .font = font.font}));
    REQUIRE(bench.Paint(font.asset) == ErrorCode::None);
    // 같은 줄이 하나 더 있다.
    CHECK(one > 20 && bench.InkCount() > one * 3 / 2);

    // 그림이 없는 글꼴이다.
    font.Object()->runtimeSource = FontRuntimeSource::DefaultStyle;
    CHECK(bench.Paint(font.asset) == ErrorCode::Unsupported);
    font.Object()->runtimeSource = FontRuntimeSource::Asset;
    REQUIRE(font.faces.Registry().ClearElements(
        font.Packages().Access(), font.font, font.Object()->compositeFont.defaultTypeface.entries));
    CHECK(bench.Paint(font.asset) == ErrorCode::Unsupported);
}

TEST(FontThumbnail_PaintsFirstPage) {
    AssetEnv env;
    font_test::PrebakedBench baked(env, "font-thumb-page", "font-thumb-page-engine");
    REQUIRE(baked.ready && baked.Switch("Title.ttf") == ErrorCode::None &&
            !baked.Pages().IsEmpty());
    const editor::FontPageShape shape = baked.Pages()[0].shape;
    ThumbnailBench bench(env, baked.font.Packages());
    REQUIRE(bench.ready && bench.Paint(baked.font.asset) == ErrorCode::None);
    // 비율은 페이지와 같다.
    CHECK(bench.InkCount() > 0 && bench.image.width <= 128 && bench.image.height <= 128 &&
          uint64{bench.image.width} * shape.height == uint64{bench.image.height} * shape.width);

    REQUIRE(baked.font.faces.Registry().AssignReferences(
        baked.font.Packages().Access(), baked.font.font, baked.font.Object()->prebaked.pages, {}));
    CHECK(bench.Paint(baked.font.asset) == ErrorCode::Unsupported);
}

} // namespace font_thumbnail_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
