#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Collision/CollisionWorker.h"
#include "../Private/Collision/ConvexDecompositionPanel.h"
#include "../Private/Collision/ConvexDecompositionTab.h"
#include "MeshCollisionTestSupport.h"

#include <Core/Function.h>
#include <Core/Move.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/TestGate.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>

// Convex Decomposition 탭 시험이다(Docs/Design/MeshEditor 16.4절 12): 값의 범위와 Defaults,
// Apply에서 결과까지, Cancel과 닫기, 만들 것이 없는 메시.
namespace convex_decomposition_tab_tests_file {

using namespace rocks;
using namespace mesh_collision_test;
using editor::CollisionWorker;
using editor::ConvexDecompositionPanel;
using editor::ConvexDecompositionTab;

namespace {

// 가장 낮은 정밀도로 빨리 돈다.
constexpr ConvexDecompositionSettings QuickSettings{
    .hullCount = 4, .maxHullVertices = 16, .hullPrecision = MinConvexHullPrecision};
constexpr double FrameTime = 0.016;

// 칸에 text를 쳐서 초점을 잃으며 확정한다.
bool TypeValue(ui::SpinBox& spin, StringView text) noexcept {
    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = input::Key::Enter;
    (void)spin.OnKeyEvent({.user = SectionTestUser, .input = event});
    if (spin.Editor() == nullptr) {
        return false;
    }

    spin.Editor()->OnFocusReceived(SectionTestUser);
    const bool typed = spin.Editor()->SetText(text).IsOk();
    spin.Editor()->OnFocusLost(SectionTestUser);
    return typed;
}

// 화면에 붙은 탭이다.
struct TabBench {
    TabBench() noexcept : worker(collision.scene.allocator), app(collision.scene.allocator) {
        Scene& scene = collision.scene;
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        auto madeTab = SharedPtr<ConvexDecompositionTab>::TryMake(scene.allocator, scene.allocator);
        if (!collision.ready || !madeRoot || !madeTab) {
            return;
        }

        app.SetClock(clock.Function());
        tab = madeTab.Value();
        root = madeRoot.Value();
        ready =
            tab->Start({.editing = &collision.editing, .worker = &worker, .shaper = scene.shaper})
                .IsOk();
        auto content = tab->Content();
        ready = ready && content.IsOk() && root->TryAddChild(content.Value()).IsOk();
        if (ready) {
            app.SetRoot(root);
            tab->SetElement(root);
            Frame();
        }
    }

    ~TabBench() noexcept {
        if (tab) {
            tab->Release();
        }

        // 도중에 끝난 시험이 worker를 붙잡아 두지 않게 한다.
        gate.Open();
        worker.Stop();
        app.SetRoot({});
        app.Shutdown();
    }

    void Frame() noexcept {
        clock.Advance(FrameTime);
        app.BeginFrame();
        CHECK(app.PrepareLayout(ui::Geometry::Root(SectionTestView, {}), SectionTestDpi));
    }

    // 나누기가 끝날 때까지 프레임을 돈다.
    void Finish() noexcept {
        while (tab->IsRunning()) {
            Frame();
            platform::YieldThread();
        }
    }

    // worker를 gate가 열릴 때까지 붙잡는다. 뒤에 넣은 일은 그동안 시작하지 않는다.
    bool Block() noexcept {
        auto scheduler = worker.Start();
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            collision.scene.allocator, [this](WorkerTaskContext&) noexcept { gate.Wait(); });
        return scheduler && body && scheduler.Value()->Submit(Move(body.Value())).IsOk();
    }

    ConvexDecompositionPanel& Panel() noexcept {
        return *tab->Panel();
    }

    CollisionBench collision;
    test::TestGate gate;
    CollisionWorker worker;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ConvexDecompositionTab> tab;
    bool ready = false;
};

} // namespace

// 값의 범위와 기본값, 정수로 읽기다.
TEST(ConvexDecompositionTab_Settings) {
    TabBench bench;
    REQUIRE(bench.ready);
    ConvexDecompositionPanel& panel = bench.Panel();
    CHECK(panel.Settings() == ConvexDecompositionSettings{});
    struct Limit {
        ui::SpinBox* box;
        double low;
        double high;
    };

    const Limit limits[] = {{panel.HullCount(), 1.0, 64.0},
                            {panel.MaxHullVertices(), 6.0, 32.0},
                            {panel.HullPrecision(), 10000.0, 1000000.0}};
    for (const Limit& limit : limits) {
        REQUIRE(TypeValue(*limit.box, "0"));
        CHECK(limit.box->Value() == limit.low);
        REQUIRE(TypeValue(*limit.box, "9999999"));
        CHECK(limit.box->Value() == limit.high);
    }

    REQUIRE(panel.HullCount()->SetValue(9.0));
    REQUIRE(panel.MaxHullVertices()->SetValue(8.0));
    REQUIRE(panel.HullPrecision()->SetValue(20000.0));
    const ConvexDecompositionSettings expected{
        .hullCount = 9, .maxHullVertices = 8, .hullPrecision = 20000};
    CHECK(panel.Settings() == expected);
    Press(*panel.DefaultsButton());
    CHECK(panel.Settings() == ConvexDecompositionSettings{});

    CHECK(ConvexDecompositionPanel::Make(bench.collision.scene.allocator, {}).Error() ==
          ErrorCode::InvalidArgument);
}

// Apply는 고른 것을 비우고 보기를 켠다. 끝나면 있던 형상 대신 convex가 들어가고 기록은 하나다.
TEST(ConvexDecompositionTab_ApplyReplacesCollision) {
    TabBench bench;
    REQUIRE(bench.ready);
    CollisionBench& collision = bench.collision;
    REQUIRE(collision.editing.AddShape(SimpleCollisionShapeKind::Box));
    collision.MarkRecords();
    REQUIRE(bench.Block());
    REQUIRE(bench.Panel().HullPrecision()->SetValue(QuickSettings.hullPrecision));
    Press(*bench.Panel().ApplyButton());
    CHECK(bench.tab->IsRunning() && bench.Panel().IsRunning());
    CHECK(collision.Selected({}) && collision.editing.State().IsShown());
    CHECK(bench.tab->Apply(QuickSettings).Error() == ErrorCode::Busy);
    bench.Frame();
    CHECK(collision.Counts(0, 1, 0, 0) && collision.Unchanged());
    CHECK(bench.Panel().Progress()->GetVisibility() == ui::Visibility::Visible &&
          bench.Panel().CancelButton()->GetVisibility() == ui::Visibility::Visible &&
          bench.Panel().ApplyButton()->GetVisibility() == ui::Visibility::Collapsed);

    bench.gate.Open();
    bench.Finish();
    CHECK(!bench.Panel().IsRunning() &&
          bench.Panel().ApplyButton()->GetVisibility() == ui::Visibility::Visible &&
          bench.Panel().CancelButton()->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(collision.Recorded("Create Convex Collision"));
    // 떨어진 상자 둘이다.
    CHECK(collision.Counts(0, 0, 0, 2) && collision.Selected({}));
    CHECK(collision.window.notices == 0u);
    REQUIRE(collision.Undo());
    CHECK(collision.Counts(0, 1, 0, 0));
}

// 충돌을 켠 섹션만 나눈다.
TEST(ConvexDecompositionTab_UsesCollidingSections) {
    TabBench bench;
    REQUIRE(bench.ready);
    REQUIRE(PutBoxes(bench.collision.scene, false));
    REQUIRE(bench.tab->Apply(QuickSettings));
    bench.Finish();
    CHECK(bench.collision.Counts(0, 0, 0, 1));

    const StringView fields[] = {"sectionInfo"};
    REQUIRE(bench.collision.scene.EditBox(fields, [](StaticMesh& mesh) noexcept {
        for (MeshSectionInfoEntry& entry : mesh.sectionInfo) {
            entry.info.enableCollision = false;
        }
    }));
    // 시작하지 못하면 고른 것도 그대로다.
    editor::CollisionViewState& state = bench.collision.editing.State();
    const CollisionShapeRef convex{.kind = SimpleCollisionShapeKind::Convex, .index = 0};
    REQUIRE(state.Add(convex));
    bench.collision.MarkRecords();
    CHECK(bench.tab->Apply(QuickSettings).Error() == ErrorCode::NotFound);
    CHECK(state.IsSelected(convex));
    CHECK(!bench.tab->IsRunning() && bench.collision.Unchanged() &&
          bench.collision.window.notices == 1u &&
          bench.collision.window.notice.View() == "Could not create geometry.");
}

// Cancel을 누르거나 탭을 놓으면 메시는 그대로다. 취소한 뒤 다시 할 수 있다.
TEST(ConvexDecompositionTab_CancelAndRelease) {
    TabBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Block());
    REQUIRE(bench.tab->Apply(QuickSettings));
    Press(*bench.Panel().CancelButton());
    CHECK(!bench.tab->IsRunning() && !bench.Panel().IsRunning());
    bench.gate.Open();
    bench.Frame();
    CHECK(bench.collision.Counts(0, 0, 0, 0) && bench.collision.Unchanged());

    REQUIRE(bench.tab->Apply(QuickSettings));
    bench.Finish();
    CHECK(bench.collision.Counts(0, 0, 0, 2));
    bench.collision.MarkRecords();

    REQUIRE(bench.tab->Apply(QuickSettings));
    bench.tab->Release();
    bench.worker.Stop();
    bench.Frame();
    CHECK(!bench.tab->IsRunning() && bench.collision.Unchanged());
    CHECK(bench.tab->Apply(QuickSettings).Error() == ErrorCode::NotReady);
    CHECK(bench.tab->Content().Error() == ErrorCode::NotReady);
}

// 내용이 화면에서 빠져도 계속 돌고 끝나면 넣는다(탭을 닫은 것과 같다).
TEST(ConvexDecompositionTab_RunsWhileClosed) {
    TabBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Block());
    REQUIRE(bench.tab->Apply(QuickSettings));
    REQUIRE(bench.root->RemoveChild(bench.Panel()));
    bench.Frame();
    CHECK(bench.tab->IsRunning());
    bench.gate.Open();
    bench.Finish();
    CHECK(bench.collision.Counts(0, 0, 0, 2));
}

// 도는 동안 문서가 읽기 전용이 되면 알리고 넣지 않는다. 처음부터 읽기 전용이면 시작하지 않는다.
TEST(ConvexDecompositionTab_ReadOnly) {
    TabBench bench;
    REQUIRE(bench.ready);
    CollisionBench& collision = bench.collision;
    REQUIRE(bench.Block());
    REQUIRE(bench.tab->Apply(QuickSettings));
    collision.scene.boxDoc->SetReadOnly(true);
    bench.gate.Open();
    bench.Finish();
    CHECK(collision.Counts(0, 0, 0, 0) && collision.window.notices == 1u);
    CHECK(bench.tab->Apply(QuickSettings).Error() == ErrorCode::PermissionDenied);
    CHECK(!bench.Panel().ApplyButton()->IsEnabled());
    collision.scene.boxDoc->SetReadOnly(false);
    bench.Frame();
    CHECK(bench.Panel().ApplyButton()->IsEnabled());
}

} // namespace convex_decomposition_tab_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
