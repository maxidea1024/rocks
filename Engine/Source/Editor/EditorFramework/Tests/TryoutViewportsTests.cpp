#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <RenderData/ViewDesc.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Overlay.h>

// Tryout 게임 화면 자리의 등록부 시험이다(Docs/Design/RocksStrata 53.3절): 첫 자리가 지금 자리,
// 누른 자리로 바꿈, 보이는 동안의 바꿈은 화면을 옮기지 않음, 보이던 자리가 빠지면 남은 지금
// 자리로 옮김, 자리가 없으면 맡아 두었다가 생길 때 보임, 붙이지 못한 화면.

using namespace rocks;

namespace tryout_viewports_tests_file {

using editor::TryoutViewports;
using editor::TryoutViewportSlot;

namespace {

// 받은 화면을 쥐고 부름을 세는 자리다.
class RecordingSlot final : public TryoutViewportSlot {
public:
    Result<void> ShowTryoutView(const SharedPtr<ui::Element>& view,
                                const SharedPtr<ui::Element>& toolBarHint) noexcept override {
        ++shows;
        if (fails) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        CHECK(!shown);
        ejected = false;
        shown = view;
        hint = toolBarHint;
        return Result<void>::Success();
    }

    void HideTryoutView() noexcept override {
        ++hides;
        CHECK(shown || ejected);
        shown.Reset();
        hint.Reset();
        ejected = false;
    }

    bool CanEjectTryoutView() const noexcept override {
        return ejects;
    }

    void EjectTryoutView(const Optional<editor::TryoutViewPoint>& at) noexcept override {
        CHECK(shown && !ejected);
        shown.Reset();
        hint.Reset();
        ejected = true;
        point = at;
    }

    editor::TryoutViewPoint EjectedViewPoint() const noexcept override {
        return {.location = viewed};
    }

    void AdjustTryoutView(render::ViewDesc& view) noexcept override {
        ++adjusts;
        view.viewMode = render::RenderViewMode::Unlit;
    }

    SharedPtr<ui::Element> shown;
    SharedPtr<ui::Element> hint;
    uint32 adjusts = 0;
    uint32 shows = 0;
    uint32 hides = 0;
    bool fails = false;
    // 조종을 놓을 수 있는 자리다.
    bool ejects = true;
    bool ejected = false;
    Optional<editor::TryoutViewPoint> point;
    // 편집 카메라의 자리다.
    Vec3d viewed{7.0, 8.0, 9.0};
};

SharedPtr<ui::Element> MakeView(Allocator& allocator) noexcept {
    auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    CHECK(made.IsOk());
    return made ? SharedPtr<ui::Element>(made.Value()) : SharedPtr<ui::Element>();
}

} // namespace

TEST(TryoutViewports_ShowsInTheCurrentSlot) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        RecordingSlot first;
        RecordingSlot second;
        REQUIRE(viewports.Add(first));
        CHECK(viewports.Add(first).Error() == ErrorCode::AlreadyExists);
        REQUIRE(viewports.Add(second));
        CHECK(viewports.Count() == 2 && !viewports.IsShown());

        const SharedPtr<ui::Element> view = MakeView(allocator);
        viewports.Show(view);
        CHECK(viewports.IsShownIn(first) && first.shown == view && second.shows == 0);

        // 보이는 동안 다른 자리를 눌러도 화면은 그대로다. 다음 화면이 그 자리에 뜬다.
        viewports.SetCurrent(second);
        CHECK(viewports.IsShownIn(first) && first.hides == 0);
        viewports.Hide();
        CHECK(!viewports.IsShown() && first.hides == 1);
        viewports.Hide();
        CHECK(first.hides == 1);
        viewports.Show(view);
        CHECK(viewports.IsShownIn(second) && first.shows == 1);

        // 다시 보이면 앞 화면을 먼저 뗀다.
        const SharedPtr<ui::Element> next = MakeView(allocator);
        viewports.Show(next);
        CHECK(second.hides == 1 && second.shown == next);
        viewports.Hide();
        viewports.Remove(first);
        viewports.Remove(second);
        CHECK(viewports.Count() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TryoutViewports_MovesWhenItsSlotCloses) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        RecordingSlot first;
        RecordingSlot second;
        RecordingSlot stranger;
        const SharedPtr<ui::Element> view = MakeView(allocator);
        // 자리가 없으면 맡아 두었다가 처음 생긴 자리에 보인다.
        viewports.Show(view);
        CHECK(!viewports.IsShown());
        REQUIRE(viewports.Add(first));
        CHECK(viewports.IsShownIn(first));
        REQUIRE(viewports.Add(second));
        CHECK(second.shows == 0);

        viewports.Remove(stranger);
        viewports.SetCurrent(stranger);
        CHECK(viewports.Count() == 2 && viewports.IsShownIn(first));

        viewports.Remove(first);
        CHECK(first.hides == 1 && !first.shown);
        CHECK(viewports.IsShownIn(second) && second.shown == view);
        viewports.Remove(second);
        CHECK(!viewports.IsShown() && second.hides == 1);
        REQUIRE(viewports.Add(first));
        CHECK(viewports.IsShownIn(first) && first.shows == 2);

        // 끝난 화면은 새 자리에 다시 뜨지 않는다.
        viewports.Hide();
        REQUIRE(viewports.Add(second));
        CHECK(second.shows == 1);
        viewports.Remove(first);
        viewports.Remove(second);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TryoutViewports_KeepsTheViewWhenASlotFails) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        RecordingSlot broken;
        broken.fails = true;
        RecordingSlot working;
        REQUIRE(viewports.Add(broken));
        viewports.Show(MakeView(allocator));
        CHECK(broken.shows == 1 && !viewports.IsShown());
        viewports.SetCurrent(broken);
        REQUIRE(viewports.Add(working));
        // 지금 자리는 아직 실패하는 자리다.
        CHECK(broken.shows == 3 && !viewports.IsShown());
        viewports.Remove(broken);
        CHECK(broken.hides == 0 && viewports.IsShownIn(working));
        viewports.Hide();
        CHECK(working.hides == 1);
        viewports.Remove(working);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 조종 놓기와 잡기다(54.5절): 자리는 그대로이고 화면만 맡는다. 잡으면 같은 화면이 돌아온다.
TEST(TryoutViewports_EjectsAndPossesses) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        RecordingSlot slot;
        // 보이는 화면이 없으면 놓을 것도 없다.
        CHECK(!viewports.CanEject() && viewports.Eject({}).Error() == ErrorCode::NotReady);
        REQUIRE(viewports.Add(slot));
        CHECK(!viewports.CanEject());
        const SharedPtr<ui::Element> view = MakeView(allocator);
        const SharedPtr<ui::Element> hint = MakeView(allocator);
        viewports.Show(view, hint);
        slot.ejects = false;
        CHECK(!viewports.CanEject());
        slot.ejects = true;
        REQUIRE(viewports.CanEject());

        const editor::TryoutViewPoint point{.location = Vec3d(1.0, 2.0, 3.0)};
        REQUIRE(viewports.Eject(point));
        CHECK(viewports.IsEjected() && viewports.IsShownIn(slot) && slot.ejected);
        CHECK(viewports.EjectedViewPoint().HasValue() &&
              viewports.EjectedViewPoint()->location == Vec3d(7.0, 8.0, 9.0));
        CHECK(slot.point.HasValue() && slot.point.Value().location == point.location);
        CHECK(viewports.Eject(point).Error() == ErrorCode::NotReady);
        // 놓은 동안 게임 view의 표시 값은 고치지 않는다.
        render::ViewDesc desc;
        viewports.AdjustView(desc);
        CHECK(slot.adjusts == 0);

        viewports.Possess();
        CHECK(!viewports.EjectedViewPoint().HasValue());
        CHECK(!viewports.IsEjected() && slot.shown == view && slot.hint == hint);
        CHECK(slot.hides == 0);
        viewports.Possess();
        CHECK(slot.shows == 2);

        // 놓은 채 끝나면 편집 화면으로 돌아가고 다음 화면은 잡은 채 시작한다.
        REQUIRE(viewports.Eject({}));
        CHECK(!slot.point.HasValue());
        viewports.Hide();
        CHECK(!viewports.IsEjected() && !viewports.IsShown() && slot.hides == 1 && !slot.ejected);
        viewports.Show(view);
        CHECK(slot.shown == view && !slot.ejected);
        viewports.Hide();
        viewports.Remove(slot);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 놓은 화면으로 시작할 자리다(54.6절): 화면을 보이기 전에는 지금 자리, 보인 뒤에는 그 자리의 편집
// 카메라다.
TEST(TryoutViewports_KnowsWhereAnEjectedStartLooks) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        CHECK(!viewports.StartingViewPoint().HasValue());
        RecordingSlot first;
        RecordingSlot second;
        second.viewed = Vec3d(1.0, 2.0, 3.0);
        REQUIRE(viewports.Add(first));
        REQUIRE(viewports.Add(second));
        REQUIRE(viewports.StartingViewPoint().HasValue());
        CHECK(viewports.StartingViewPoint()->location == first.viewed);
        viewports.SetCurrent(second);
        CHECK(viewports.StartingViewPoint()->location == second.viewed);
        viewports.Show(MakeView(allocator));
        viewports.SetCurrent(first);
        CHECK(viewports.StartingViewPoint()->location == second.viewed);
        CHECK(!viewports.EjectedViewPoint().HasValue());
        viewports.Hide();
        CHECK(viewports.StartingViewPoint()->location == first.viewed);
        viewports.Remove(first);
        viewports.Remove(second);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 놓은 화면의 자리가 닫히면 남은 자리가 놓은 화면을 잇는다. 놓을 수 없는 자리면 게임 화면을
// 보인다.
TEST(TryoutViewports_EjectedViewMovesWithItsSlot) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        RecordingSlot first;
        RecordingSlot second;
        RecordingSlot fixed;
        fixed.ejects = false;
        const SharedPtr<ui::Element> view = MakeView(allocator);
        REQUIRE(viewports.Add(first));
        REQUIRE(viewports.Add(second));
        viewports.Show(view);
        const editor::TryoutViewPoint point{.location = Vec3d(4.0, 5.0, 6.0)};
        REQUIRE(viewports.Eject(point));
        viewports.Remove(first);
        CHECK(first.hides == 1 && viewports.IsShownIn(second) && second.ejected);
        CHECK(second.point.HasValue() && second.point.Value().location == point.location);

        // 자리가 없는 동안에도 놓은 상태와 마지막에 보던 자리는 남는다.
        second.viewed = Vec3d(7.0, 8.0, 9.0);
        viewports.Remove(second);
        second.viewed = {};
        CHECK(!viewports.IsShown() && viewports.IsEjected());
        REQUIRE(viewports.EjectedViewPoint().HasValue());
        CHECK(viewports.EjectedViewPoint()->location == Vec3d(7.0, 8.0, 9.0));
        REQUIRE(viewports.Add(fixed));
        CHECK(fixed.shown == view && !viewports.IsEjected());
        CHECK(!viewports.EjectedViewPoint().HasValue());
        viewports.Remove(fixed);

        // 다시 붙이지 못하면 편집 화면으로 돌리고 다음 누름에 다시 해 본다.
        REQUIRE(viewports.Add(first));
        REQUIRE(viewports.Eject({}));
        first.fails = true;
        viewports.Possess();
        CHECK(!viewports.IsEjected() && !viewports.IsShown() && !first.ejected);
        first.fails = false;
        viewports.SetCurrent(first);
        CHECK(viewports.IsShownIn(first) && first.shown == view);
        viewports.Hide();
        viewports.Remove(first);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표시 값은 화면을 보이는 자리만 고치고, 안내는 화면과 함께 옮겨 간다.
TEST(TryoutViewports_AdjustsTheViewInItsSlot) {
    SystemAllocator allocator;
    {
        TryoutViewports viewports(allocator);
        RecordingSlot first;
        RecordingSlot second;
        render::ViewDesc view;
        viewports.AdjustView(view);
        CHECK(view.viewMode == render::RenderViewMode::Lit);
        REQUIRE(viewports.Add(first));
        REQUIRE(viewports.Add(second));
        const SharedPtr<ui::Element> hint = MakeView(allocator);
        viewports.Show(MakeView(allocator), hint);
        CHECK(first.hint.Get() == hint.Get());
        viewports.AdjustView(view);
        CHECK(view.viewMode == render::RenderViewMode::Unlit);
        CHECK(first.adjusts == 1);
        CHECK(second.adjusts == 0);

        viewports.Remove(first);
        CHECK(second.hint.Get() == hint.Get());
        viewports.AdjustView(view);
        CHECK(second.adjusts == 1);
        viewports.Hide();
        viewports.AdjustView(view);
        CHECK(second.adjusts == 1);
        viewports.Remove(second);
    }
}

} // namespace tryout_viewports_tests_file
