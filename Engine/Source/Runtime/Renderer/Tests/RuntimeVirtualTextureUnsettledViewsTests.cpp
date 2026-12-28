#include <Core/Memory/SystemAllocator.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/ReadbackRing.h>
#include <Renderer/RuntimeVirtualTextureUnsettledViews.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 바뀔 때만 그리는 view를 가상 텍스처가 자리 잡을 때까지 더 그리는 규칙을
// 확인한다(Docs/Design/VirtualTexture 4.6절).
namespace unsettled_views_tests_file {

constexpr uint32 Lap = 16;
// 판이 늦게 오는 만큼을 더한 한 바퀴다.
constexpr uint32 FullLap = Lap + render::ReadbackRingSize;

render::ViewDesc ViewOf(uint32 index) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{index, 1}};
    view.renderSize = IntVec2(640, 360);
    return view;
}

render::RuntimeVirtualTextureProgress ProgressOf(bool isSettled, uint64 drawnPages) noexcept {
    return {.textures = 1, .isSettled = isSettled, .drawnPages = drawnPages, .feedbackLap = Lap};
}

struct Views {
    explicit Views(Allocator& allocator) noexcept : views(allocator) {
    }

    bool Draw(const render::ViewDesc& view, const render::RuntimeVirtualTextureProgress& progress,
              bool hasSceneChanges = false) noexcept {
        return views.Note(view, hasSceneChanges, progress, ++frame);
    }

    // 더 그리지 않아도 될 때까지 그린 프레임 수다. limit을 넘으면 0이다.
    uint32 DrawUntilDone(const render::ViewDesc& view,
                         const render::RuntimeVirtualTextureProgress& progress,
                         uint32 limit = 1000) noexcept {
        for (uint32 count = 1; count <= limit; ++count) {
            if (!Draw(view, progress)) {
                return count;
            }
        }

        return 0;
    }

    render::RuntimeVirtualTextureUnsettledViews views;
    uint64 frame = 0;
};

// 장면이 이미 자리 잡았어도 바뀐 화면을 한 바퀴 다 본 뒤에 끝난다.
TEST(RuntimeVirtualTextureUnsettledViews_DrawsAWholeLap) {
    SystemAllocator allocator;
    Views test(allocator);
    CHECK(test.DrawUntilDone(ViewOf(1), ProgressOf(true, 5)) == FullLap);
    CHECK(test.views.Count() == 0);
    // 끝난 뒤에 다시 그리면 처음부터 센다.
    CHECK(test.DrawUntilDone(ViewOf(1), ProgressOf(true, 5)) == FullLap);
}

TEST(RuntimeVirtualTextureUnsettledViews_WaitsForThePages) {
    SystemAllocator allocator;
    Views test(allocator);
    const render::ViewDesc view = ViewOf(1);
    uint64 pages = 0;
    for (uint32 count = 0; count < FullLap * 4; ++count) {
        CHECK(test.Draw(view, ProgressOf(false, ++pages)));
    }

    CHECK(!test.Draw(view, ProgressOf(true, pages)));
}

// 페이지가 더 그려지지 않으면 자리 잡지 않아도 그만둔다. 그려지면 다시 센다.
TEST(RuntimeVirtualTextureUnsettledViews_GivesUpWithoutProgress) {
    SystemAllocator allocator;
    Views test(allocator);
    const render::ViewDesc view = ViewOf(1);
    CHECK(test.DrawUntilDone(view, ProgressOf(false, 7)) == FullLap * 2);

    for (uint32 count = 0; count < FullLap; ++count) {
        CHECK(test.Draw(view, ProgressOf(false, 7)));
    }

    CHECK(test.Draw(view, ProgressOf(false, 8)));
    CHECK(test.DrawUntilDone(view, ProgressOf(false, 8)) == FullLap * 2);
}

// 카메라나 장면이 바뀌면 그때부터 한 바퀴다.
TEST(RuntimeVirtualTextureUnsettledViews_RestartsOnChanges) {
    SystemAllocator allocator;
    const auto next = [](uint32 change, render::ViewDesc& view) noexcept {
        switch (change) {
        case 0:
            view.cameraLocation.x += 1.0;
            break;
        case 1:
            view.cameraRotation.yaw += 1.0;
            break;
        case 2:
            view.horizontalFov += 0.1;
            break;
        case 3:
            view.orthoWidth += 1.0;
            break;
        case 4:
            view.renderSize.x += 1;
            break;
        default:
            break;
        }
    };
    constexpr uint32 SceneChange = 5;
    for (uint32 change = 0; change <= SceneChange; ++change) {
        Views test(allocator);
        render::ViewDesc view = ViewOf(1);
        for (uint32 count = 1; count < FullLap; ++count) {
            CHECK(test.Draw(view, ProgressOf(true, 1)));
        }

        next(change, view);
        CHECK(test.Draw(view, ProgressOf(true, 1), change == SceneChange));
        CHECK(test.DrawUntilDone(view, ProgressOf(true, 1)) == FullLap - 1);
    }
}

// 이어서 그리는 view, id가 없는 view, 가상 텍스처가 없는 장면은 더 그릴 까닭이 없다.
TEST(RuntimeVirtualTextureUnsettledViews_SkipsOtherViews) {
    SystemAllocator allocator;
    Views test(allocator);
    render::ViewDesc view = ViewOf(1);
    CHECK(test.Draw(view, ProgressOf(false, 1)));
    view.realtimeUpdate = true;
    CHECK(!test.Draw(view, ProgressOf(false, 1)));
    CHECK(test.views.Count() == 0);

    view.realtimeUpdate = false;
    CHECK(test.Draw(view, ProgressOf(false, 1)));
    render::RuntimeVirtualTextureProgress none = ProgressOf(false, 0);
    none.textures = 0;
    CHECK(!test.Draw(view, none));
    CHECK(test.views.Count() == 0);

    CHECK(!test.Draw(render::ViewDesc{}, ProgressOf(false, 1)));
    CHECK(test.views.Count() == 0);
}

// view마다 따로 센다. 닫혀서 오래 그리지 않은 것은 잊는다.
TEST(RuntimeVirtualTextureUnsettledViews_TracksViewsApart) {
    SystemAllocator allocator;
    Views test(allocator);
    CHECK(test.Draw(ViewOf(1), ProgressOf(true, 1)));
    CHECK(test.Draw(ViewOf(2), ProgressOf(true, 1)));
    CHECK(test.views.Count() == 2);
    CHECK(test.DrawUntilDone(ViewOf(1), ProgressOf(true, 1)) == FullLap - 1);
    CHECK(test.views.Count() == 1);

    test.frame += 5000;
    CHECK(test.Draw(ViewOf(3), ProgressOf(true, 1)));
    CHECK(test.views.Count() == 1);
    test.views.Clear();
    CHECK(test.views.Count() == 0);
}

// 적을 자리가 없으면 끝없이 그리지 않는다.
TEST(RuntimeVirtualTextureUnsettledViews_StopsWithoutMemory) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    {
        Views test(failing);
        failing.FailOnAttempt(1);
        CHECK(!test.Draw(ViewOf(1), ProgressOf(false, 1)));
        failing.DisableFailure();
        CHECK(test.Draw(ViewOf(1), ProgressOf(false, 1)));
    }
}

} // namespace unsettled_views_tests_file
