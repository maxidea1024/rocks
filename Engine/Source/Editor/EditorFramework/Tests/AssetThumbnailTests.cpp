#include "AssetThumbnailTestSupport.h"

#include <Base/Compiler.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 에셋 썸네일 요소의 시험이다(Docs/Design/RocksStrata 52.4절 6): 준비 전은 종류 그림과 띠, 준비되면
// 0.25초 QuadOut, 이미 있으면 바로, 비율을 지키는 자리, 다른 에셋으로 바꾸기, 요소가 사라지면
// 요청도 놓음. 시각은 시험이 올린다.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_thumbnail_tests_file {

using namespace rocks;
using namespace asset_thumbnail_test;
using editor::AssetThumbnail;
using editor::AssetThumbnailContent;

constexpr Vec2 ThumbnailArea{100, 100};
constexpr Vec2 IconSize{64, 64};
constexpr float StripHeight = 2.0f;
// 나타나는 시간(0.25초)의 반이다(2진 소수로 정확한 값).
constexpr double HalfFade = 0.125;
// 시간 비율 0.5의 QuadOut 값이다.
constexpr float HalfFadeOpacity = 0.75f;

struct ElementBench {
    explicit ElementBench(ThumbnailRig& thumbnailRig) noexcept
        : rig(thumbnailRig), app(rig.env.allocator) {
        auto overlay = SharedPtr<ui::Overlay>::TryMake(rig.env.allocator, rig.env.allocator);
        REQUIRE(overlay);
        root = overlay.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.BeginFrame();
    }

    SharedPtr<AssetThumbnail> Add() noexcept {
        auto made = SharedPtr<AssetThumbnail>::TryMake(rig.env.allocator, rig.env.allocator,
                                                       rig.service.Get());
        if (!made || !root->TryAddSlot(made.Value(), 0)) {
            return {};
        }

        return made.Value();
    }

    // 배치하고 그린 상자를 list에 담는다.
    void Paint(AssetThumbnail& thumbnail, ui::PaintList& list) noexcept {
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(ThumbnailArea, {}), 1));
        REQUIRE(thumbnail.OnPaint(list, 0));
    }

    // 한 프레임을 지난다(프레임 타이머는 배치할 때 돈다).
    void Step(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(ThumbnailArea, {}), 1));
    }

    ThumbnailRig& rig;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
};

AssetThumbnailContent ContentOf(uint64 id) noexcept {
    AssetThumbnailContent content;
    content.asset = FixedId(id);
    content.icon = ui::StyleBrush::Color(ui::ThemeSlot::Foreground);
    content.icon.imageSize = IconSize;
    content.tint = ui::ThemeSlot::Foreground;
    content.hasStrip = true;
    return content;
}

TEST(AssetThumbnail_FadesInWhenImageArrives) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    ElementBench bench(rig);
    const SharedPtr<AssetThumbnail> thumbnail = bench.Add();
    REQUIRE(thumbnail);
    REQUIRE(thumbnail->Show(ContentOf(AxleId)));
    CHECK(!thumbnail->HasImage());
    CHECK(thumbnail->ImageOpacity() == 0.0f);

    // 준비 전은 가운데 종류 그림과 아래 띠다.
    {
        ui::PaintList list(rig.env.allocator);
        bench.Paint(*thumbnail, list);
        const Span<const ui::PaintBox> boxes = list.Boxes();
        REQUIRE(boxes.Size() == 2);
        CHECK(boxes[0].geometry.size == IconSize);
        CHECK(boxes[1].geometry.size == Vec2(ThumbnailArea.x, StripHeight));
    }

    rig.Settle();
    REQUIRE(thumbnail->HasImage());
    CHECK(thumbnail->ImageOpacity() == 0.0f);
    bench.Step(HalfFade);
    CHECK(thumbnail->ImageOpacity() == HalfFadeOpacity);
    {
        ui::PaintList list(rig.env.allocator);
        bench.Paint(*thumbnail, list);
        CHECK(list.Boxes().Size() == 3);
    }

    // 다 나타나면 종류 그림은 그리지 않는다. 8 × 4 그림은 폭에 맞고 세로 가운데다.
    bench.Step(HalfFade);
    CHECK(thumbnail->ImageOpacity() == 1.0f);
    ui::PaintList list(rig.env.allocator);
    bench.Paint(*thumbnail, list);
    const Span<const ui::PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].resource == rig.service->Find(FixedId(AxleId)).texture);
    CHECK(boxes[0].geometry.size == Vec2(ThumbnailArea.x, ThumbnailArea.y * 0.5f));
}

// 목록이 반납한 행은 만들 것을 남기지 않는다. 다시 보이면 있던 그림이 바로 나온다.
TEST(AssetThumbnail_ClearDropsRequest) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    ElementBench bench(rig);
    const SharedPtr<AssetThumbnail> thumbnail = bench.Add();
    REQUIRE(thumbnail);
    REQUIRE(thumbnail->Show(ContentOf(AxleId)));
    thumbnail->Clear();
    rig.Settle();
    CHECK(rig.jobs.made.IsEmpty());
    CHECK(!thumbnail->HasImage());

    REQUIRE(thumbnail->Show(ContentOf(AxleId)));
    rig.Settle();
    CHECK(thumbnail->HasImage());
    thumbnail->Clear();
    CHECK(!thumbnail->HasImage());
    REQUIRE(thumbnail->Show(ContentOf(AxleId)));
    CHECK(thumbnail->ImageOpacity() == 1.0f);
    CHECK(rig.jobs.made.Size() == 1);
}

TEST(AssetThumbnail_ShowsLoadedImageAtOnce) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    const AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();

    ElementBench bench(rig);
    const SharedPtr<AssetThumbnail> thumbnail = bench.Add();
    REQUIRE(thumbnail);
    REQUIRE(thumbnail->Show(ContentOf(AxleId)));
    CHECK(thumbnail->HasImage());
    CHECK(thumbnail->ImageOpacity() == 1.0f);

    // 다른 에셋으로 바꾸면 앞 그림이 남지 않는다.
    REQUIRE(thumbnail->Show(ContentOf(WheelId)));
    CHECK(!thumbnail->HasImage());
    rig.Settle();
    CHECK(thumbnail->HasImage());

    // 폴더 카드는 요청하지 않는다.
    AssetThumbnailContent folder = ContentOf(AxleId);
    folder.asset = AssetId{};
    folder.hasStrip = false;
    REQUIRE(thumbnail->Show(folder));
    CHECK(!thumbnail->HasImage());
    ui::PaintList list(rig.env.allocator);
    bench.Paint(*thumbnail, list);
    CHECK(list.Boxes().Size() == 1);
}

TEST(AssetThumbnail_ReleasesRequestWithElement) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    // 화면 트리 밖의 요소다.
    auto made =
        SharedPtr<AssetThumbnail>::TryMake(rig.env.allocator, rig.env.allocator, rig.service.Get());
    REQUIRE(made);
    SharedPtr<AssetThumbnail> thumbnail = Move(made.Value());
    REQUIRE(thumbnail->Show(ContentOf(AxleId)));
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);
    thumbnail.Reset();
    rig.Settle();
    CHECK(rig.jobs.made.IsEmpty());

    // 서비스가 없으면 종류 그림만이다.
    auto alone = SharedPtr<AssetThumbnail>::TryMake(rig.env.allocator, rig.env.allocator, nullptr);
    REQUIRE(alone);
    REQUIRE(alone.Value()->Show(ContentOf(AxleId)));
    CHECK(!alone.Value()->HasImage());
}

} // namespace asset_thumbnail_tests_file

#endif
