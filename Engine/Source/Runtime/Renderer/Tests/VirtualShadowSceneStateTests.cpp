#include "InstanceGroupBench.h"
#include "PolyteSceneBench.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 가상 그림자가 물체의 바뀜을 찾는 상태의 시험이다(Docs/Design/VirtualShadows 9.1절, 9.2절).
namespace rocks::virtual_shadow_scene_state_test {

using namespace rocks::render;
using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::PlainInstanceFlags;

// 상자가 [low, high]를 감싸는가다. 여유는 시험이 따로 구한 상자의 반올림이다.
bool Covers(const VirtualShadowChange& change, const Vec3d& low, const Vec3d& high) noexcept {
    constexpr double Slack = 1.0e-3;
    const Vec3d extent(static_cast<double>(change.extent.x), static_cast<double>(change.extent.y),
                       static_cast<double>(change.extent.z));
    const Vec3d from = change.center - extent;
    const Vec3d to = change.center + extent;
    return from.x <= low.x + Slack && from.y <= low.y + Slack && from.z <= low.z + Slack &&
           to.x >= high.x - Slack && to.y >= high.y - Slack && to.z >= high.z - Slack;
}

// 장면 하나와 그 상태다. Update는 렌더러처럼 그림자를 드리우는 행을 모아 넘긴다.
struct StateBench {
    explicit StateBench(uint32 growthRows = GpuSceneGrowthRows)
        : scene(growthRows), scheduler(scene.allocator), state(scene.allocator),
          rows(scene.allocator), screens(scene.allocator), readers(scene.allocator),
          idle(scene.allocator) {
    }

    // 원점에서 x로 떨어진 카메라를 가진 화면을 더한다.
    bool AddScreen(double x) noexcept {
        if (!screens.TryEmplaceBack(scene.allocator)) {
            return false;
        }

        screens.Last().view.projection = ViewProjection::Perspective;
        screens.Last().view.cameraLocation = Vec3d(x, 0.0, 0.0);
        return true;
    }

    Result<void> TryUpdate(VirtualShadowSceneState& target) noexcept {
        rows.Clear();
        for (uint32 row = 0; row < scene.scene.RowCount(); ++row) {
            if (scene.scene.IsRowAlive(row) &&
                (scene.scene.Flags(row) & RenderInstanceCastShadow) != 0 &&
                scene.scene.HasInstances(row) && !rows.TryPushBack(row)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        const PolyteRowSource polyte(scene.scene, scene.gpu, scene.meshes, scene.polyte);
        Array<VirtualShadowStateView> views(scene.allocator);
        for (const uint32 reader : readers) {
            if (!views.TryPushBack(
                    VirtualShadowStateView{KeyOf(reader), &screens[reader], shifts[reader]})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        VirtualShadowStateInputs inputs;
        inputs.scene = &scene.scene;
        inputs.polyte = &polyte;
        inputs.casterRows = rows.View();
        inputs.views = views.View();
        inputs.idleViews = idle.View();
        inputs.screens = screens.View();
        inputs.materials = &scene.materials.table;
        inputs.scheduler = &scheduler;
        return target.Update(inputs);
    }

    bool Update() noexcept {
        return TryUpdate(state).IsOk();
    }

    // 장면이 그대로인 갱신을 count번 한다. 마지막의 상자가 남는다.
    bool Rest(uint32 count) noexcept {
        for (uint32 step = 0; step < count; ++step) {
            if (!scene.Apply() || !Update()) {
                return false;
            }
        }

        return true;
    }

    static uint64 KeyOf(uint32 screen) noexcept {
        return 100 + screen;
    }

    bool Move(uint32 row, const Mat4d& localToWorld, uint32 generation = 1) noexcept {
        RenderInstanceTransform moved;
        moved.id = renderer_test::InstanceId(row, generation);
        moved.localToWorld = localToWorld;
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        return scene.Apply(changes);
    }

    bool SetFlags(uint32 row, uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{renderer_test::InstanceId(row), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return scene.Apply(changes);
    }

    // 상자가 count개이고 모두 정적 층에 닿는가(touchesStatic)가 같은가다.
    bool HasChanges(usize count, bool touchesStatic) const noexcept {
        for (const VirtualShadowChange& change : state.Changes()) {
            if (change.touchesStatic != touchesStatic) {
                return false;
            }
        }

        return state.Changes().Size() == count;
    }

    PolyteSceneBench scene;
    WorkerScheduler scheduler;
    VirtualShadowSceneState state;
    Array<uint32> rows;
    Array<RenderViewResult> screens;
    // 읽는 화면(screens의 번호)과 쉬는 화면의 key다.
    Array<uint32> readers;
    Array<uint64> idle;
    // 화면마다 WPO를 끄는 단계의 값이다.
    int32 shifts[4] = {VirtualShadowNoDirectionalShift, VirtualShadowNoDirectionalShift,
                       VirtualShadowNoDirectionalShift, VirtualShadowNoDirectionalShift};
};

// 멈춘 물체는 정적 층에서 시작하고, 움직이면 동적 층으로 갔다가 100번 쉰 뒤 돌아온다. 움직일 수
// 있는 물체는 처음부터 100번 쉬어야 한다.
TEST(VirtualShadowSceneState_MovingObjectsRestBeforeTheStaticLayer) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, DrawMaterialId, PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(bench.Update() && bench.state.Changes().Size() == 2);
    CHECK(bench.state.IsStatic(0) && !bench.state.IsStatic(1) && !bench.state.IsStatic(2));
    CHECK(bench.state.Changes()[0].touchesStatic && !bench.state.Changes()[1].touchesStatic);
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 옛 상자는 정적 층에서 지우고 새 상자는 두 층에 낸다. 정적이던 것이 남지 않는다.
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(0.0, 500.0)) && bench.Update());
    CHECK(bench.HasChanges(2, true) && !bench.state.IsStatic(0));
    // 이제 동적 층에만 있다.
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(0.0, 600.0)) && bench.Update());
    CHECK(bench.HasChanges(2, false) && !bench.state.IsStatic(0));

    // 1번은 첫 갱신에서 100번째에, 0번은 마지막으로 움직인 것에서 100번째에 돌아온다.
    REQUIRE(bench.Rest(VirtualShadowStillUpdates - 4));
    CHECK(bench.state.Changes().IsEmpty() && !bench.state.IsStatic(1));
    REQUIRE(bench.Rest(1));
    CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(1) && !bench.state.IsStatic(0));
    REQUIRE(bench.Rest(2) && !bench.state.IsStatic(0) && bench.state.Changes().IsEmpty());
    REQUIRE(bench.Rest(1));
    CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(0));
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
}

// 숨겼다가 곧 다시 보인 물체는 동적 층에서 시작한다. 같은 행에 다른 물체가 오면 새 물체다.
TEST(VirtualShadowSceneState_HidingAndReusingRows) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId) && bench.Update());
    REQUIRE(bench.SetFlags(0, RenderInstanceVisible) && bench.Update());
    CHECK(bench.HasChanges(1, true) && !bench.state.IsStatic(0));
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags) && bench.Update());
    CHECK(bench.HasChanges(1, false) && !bench.state.IsStatic(0));

    REQUIRE(bench.scene.Remove(0));
    REQUIRE(bench.scene.Add(0, DrawMaterialId, PlainInstanceFlags, 0, 2) && bench.Update());
    // 옛 물체는 동적 층에서 지우고, 새 물체는 정적이다.
    REQUIRE(bench.state.Changes().Size() == 2);
    CHECK(!bench.state.Changes()[0].touchesStatic && bench.state.Changes()[1].touchesStatic);
    CHECK(bench.state.IsStatic(0));
}

// 머티리얼의 값만 바뀌면 정적 층에 남고, 쉬지 않고 네 번째면 동적 층으로 간다.
TEST(VirtualShadowSceneState_MaterialValuesStayStatic) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, PolyteSceneBench::MaskedId));
    REQUIRE(bench.Update() && bench.state.IsStatic(0));
    PolyteSceneBench::Options options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.shaderSet = 0x70;
    renderer_test::TestMaterial first(bench.scene.allocator, options);
    options.shaderSet = 0x71;
    renderer_test::TestMaterial second(bench.scene.allocator, options);
    REQUIRE(first.ready && second.ready);
    const auto replace = [&](bool useFirst) noexcept {
        const uint64 revision = bench.scene.scene.MaterialRevision(0);
        const uint64 shape = bench.scene.scene.ShapeFrame(0);
        RenderMaterialTable& table = bench.scene.materials.table;
        if (!table.Replace(PolyteSceneBench::MaskedId, useFirst ? first.Desc() : second.Desc())) {
            return false;
        }

        // 렌더러처럼 장면에 옮긴 뒤 목록을 비운다.
        bench.scene.scene.ApplyMaterialChanges(table, false);
        table.ClearChanged();
        return bench.scene.Apply() && bench.scene.scene.MaterialRevision(0) != revision &&
               bench.scene.scene.ShapeFrame(0) == shape && bench.Update();
    };
    for (uint32 step = 1; step < VirtualShadowStaticChangeLimit; ++step) {
        REQUIRE(replace(step % 2 == 0));
        CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(0));
    }

    REQUIRE(replace(true));
    CHECK(bench.HasChanges(1, true) && !bench.state.IsStatic(0));
    REQUIRE(replace(false));
    CHECK(bench.HasChanges(1, false) && !bench.state.IsStatic(0));

    // 쉬면 돌아오고, 센 것도 처음부터다.
    REQUIRE(bench.Rest(VirtualShadowStillUpdates) && bench.state.IsStatic(0));
    REQUIRE(replace(true));
    CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(0));
    bench.scene.scene.Clear(bench.scene.meshes, bench.scene.materials);
}

// 묶음의 자리 몇 개만 바뀌면 그 자리의 상자만 나온다. 상자가 같은 제자리 회전도 나온다. 그림자를
// 바꾸지 않는 값은 나오지 않는다.
TEST(VirtualShadowSceneState_GroupSlotsGiveSmallBoxes) {
    constexpr uint32 Slots = 100;
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.AddGroup(0, DrawMaterialId, Slots, 500.0));
    REQUIRE(bench.scene.AddGroup(1, PolyteSceneBench::MaskedId, Slots, 500.0));
    REQUIRE(bench.scene.Apply() && bench.Update() && bench.state.IsStatic(0));
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    const auto isSmall = [&](usize index, double x) noexcept {
        const VirtualShadowChange& change = bench.state.Changes()[index];
        return math::Abs(change.center.x - x) < 1.0e-6 && change.extent.x < 51.0f &&
               change.extent.x >= 50.0f && change.touchesStatic;
    };

    renderer_test::GroupUpdate cut(bench.scene.allocator, renderer_test::GroupId(0),
                                   renderer_test::GroupValues(Slots));
    renderer_test::GroupUpdate::Push(cut.emptied, 7u);
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(cut.View())) && bench.Update());
    REQUIRE(bench.state.Changes().Size() == 1);
    CHECK(isSmall(0, 7.0 * 500.0) && bench.state.IsStatic(0));

    renderer_test::GroupUpdate move(bench.scene.allocator, renderer_test::GroupId(0),
                                    renderer_test::GroupValues(Slots));
    move.Place(9, renderer_test::GroupLocalAt(-900.0, 0.0, 0.0));
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(move.View())) && bench.Update());
    REQUIRE(bench.state.Changes().Size() == 2);
    CHECK(isSmall(0, 9.0 * 500.0) && isSmall(1, -900.0) && bench.state.IsStatic(0));
    // 멈춘 다음 프레임에는 속도만 바뀐다.
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    renderer_test::GroupUpdate turn(bench.scene.allocator, renderer_test::GroupId(0),
                                    renderer_test::GroupValues(Slots));
    turn.Place(20, renderer_test::GroupLocal(
                       MakeRotation(Rotator<double>(0.0, 180.0, 0.0).ToQuaternion()) *
                       Mat4d::Translation(Vec3d(20.0 * 500.0, 0.0, 0.0))));
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(turn.View())) && bench.Update());
    REQUIRE(bench.state.Changes().Size() == 2);
    CHECK(isSmall(0, 20.0 * 500.0) && isSmall(1, 20.0 * 500.0) && bench.state.IsStatic(0));

    // 불투명 묶음의 random은 그림자를 바꾸지 않는다. Masked 묶음은 바꾼다.
    const auto setRandom = [&](uint32 group) noexcept {
        renderer_test::GroupUpdate values(bench.scene.allocator, renderer_test::GroupId(group),
                                          renderer_test::GroupValues(Slots));
        renderer_test::GroupUpdate::Push(values.randomSlots, 30u);
        renderer_test::GroupUpdate::Push(values.randoms, 0.5f);
        return bench.scene.Apply(renderer_test::GroupChanges(values.View())) && bench.Update();
    };
    REQUIRE(setRandom(0));
    CHECK(bench.state.Changes().IsEmpty());
    REQUIRE(setRandom(1) && bench.state.Changes().Size() == 1);
    CHECK(isSmall(0, 200.0 + 30.0 * 500.0));

    // 쉬지 않고 네 번째 바뀐 묶음은 층을 옮긴다. 묶음 전체의 상자다.
    cut.emptied.Clear();
    renderer_test::GroupUpdate::Push(cut.emptied, 40u);
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(cut.View())) && bench.Update());
    REQUIRE(bench.HasChanges(1, true) && !bench.state.IsStatic(0));
    CHECK(bench.state.Changes()[0].extent.x > 20000.0f);
}

// 보지 못한 적용이 사이에 있으면 바뀐 자리를 모두 알 수 없다. 묶음 전체의 상자를 낸다.
TEST(VirtualShadowSceneState_SkippedAppliesUseTheWholeGroup) {
    constexpr uint32 Slots = 100;
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.AddGroup(0, DrawMaterialId, Slots, 500.0));
    REQUIRE(bench.scene.Apply() && bench.Update());
    renderer_test::GroupUpdate cut(bench.scene.allocator, renderer_test::GroupId(0),
                                   renderer_test::GroupValues(Slots));
    renderer_test::GroupUpdate::Push(cut.emptied, 7u);
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(cut.View())));
    REQUIRE(bench.scene.Apply() && bench.Update());
    REQUIRE(!bench.state.Changes().IsEmpty());
    CHECK(Covers(bench.state.Changes().Last(), Vec3d(-50.0, -50.0, -50.0),
                 Vec3d(500.0 * (Slots - 1) + 50.0, 50.0, 50.0)));
}

// 그리는 거리는 화면마다 기억한다. 쉬는 화면은 마지막에 본 답을 갖고 있다가 돌아온 때에 견준다.
// 지역 광원은 가상 그림자를 읽지 않는 화면까지 모두 본다.
TEST(VirtualShadowSceneState_DrawDistancePerView) {
    StateBench bench;
    REQUIRE(bench.scene.ready);
    const RenderMaterialId material = DrawMaterialId;
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, Mat4d::Identity());
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    add.desc.maxDrawDistance = 1000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.Apply(changes));
    // 0번은 멀고 1번은 가깝다. 2번은 읽지 않는 화면이다.
    REQUIRE(bench.AddScreen(5000.0) && bench.AddScreen(500.0) && bench.AddScreen(5000.0));
    REQUIRE(bench.readers.TryPushBack(0u) && bench.readers.TryPushBack(1u) && bench.Update());
    const uint32 first = bench.state.SlotOf(StateBench::KeyOf(0));
    const uint32 second = bench.state.SlotOf(StateBench::KeyOf(1));
    REQUIRE(first < VirtualShadowViewSlots && second < VirtualShadowViewSlots && first != second);
    CHECK(bench.state.SlotOf(StateBench::KeyOf(2)) == NoVirtualShadowViewSlot);
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 0번 화면이 쉬는 동안 1번이 앞 번호가 된다. 답이 섞이지 않는다.
    bench.readers.Clear();
    REQUIRE(bench.readers.TryPushBack(1u) && bench.idle.TryPushBack(StateBench::KeyOf(0)));
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    CHECK(bench.state.SlotOf(StateBench::KeyOf(0)) == first &&
          bench.state.SlotOf(StateBench::KeyOf(1)) == second);
    bench.screens[0].view.cameraLocation = Vec3d(400.0, 0.0, 0.0);
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.idle.Clear();
    REQUIRE(bench.readers.TryPushBack(0u) && bench.Rest(1));
    REQUIRE(bench.HasChanges(1, true));
    CHECK(bench.state.Changes()[0].views == 1u << first && !bench.state.Changes()[0].localLights);

    // 1번이 멀어져도 0번이 가까우니 지역 광원에서는 그대로다.
    bench.screens[1].view.cameraLocation = Vec3d(5000.0, 0.0, 0.0);
    REQUIRE(bench.Rest(1) && bench.HasChanges(1, true));
    CHECK(bench.state.Changes()[0].views == 1u << second && !bench.state.Changes()[0].localLights);
    bench.screens[0].view.cameraLocation = Vec3d(5000.0, 0.0, 0.0);
    REQUIRE(bench.Rest(1) && bench.HasChanges(1, true));
    CHECK(bench.state.Changes()[0].views == 1u << first && bench.state.Changes()[0].localLights);

    // 읽지 않는 화면만 가까워지면 지역 광원에서만 나타난다.
    bench.screens[2].view.cameraLocation = Vec3d(300.0, 0.0, 0.0);
    REQUIRE(bench.Rest(1) && bench.HasChanges(1, true));
    CHECK(bench.state.Changes()[0].views == 0 && bench.state.Changes()[0].localLights);

    // 새 화면의 방향광에는 그려 둔 것이 없다. 칸이 비면 다시 쓴다.
    REQUIRE(bench.readers.TryPushBack(2u) && bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.readers.Clear();
    REQUIRE(bench.Rest(1));
    CHECK(bench.state.SlotOf(StateBench::KeyOf(1)) == NoVirtualShadowViewSlot);

    // 칸보다 많은 화면은 받지 않는다.
    for (uint32 key = 0; key <= VirtualShadowViewSlots; ++key) {
        REQUIRE(bench.screens.Size() > key || bench.AddScreen(5000.0));
        REQUIRE(bench.readers.TryPushBack(key));
    }

    CHECK(bench.TryUpdate(bench.state).Error() == ErrorCode::InvalidArgument);
}

// 자란 묶음은 버퍼가 늘 때까지 GPU 행이 모자란다. 그동안 매번 두 층을 다시 그리게 하고 정적 층에
// 담지 않는다. 다 오면 100번을 기다리지 않고 정적이 된다.
TEST(VirtualShadowSceneState_WaitingRowsStayDirty) {
    StateBench bench(128);
    REQUIRE(bench.scene.ready && bench.scene.AddGroup(0, DrawMaterialId, 8, 20.0));
    REQUIRE(bench.scene.Apply() && bench.Update() && bench.state.IsStatic(0));
    renderer_test::GroupUpdate grow(bench.scene.allocator, renderer_test::GroupId(0),
                                    renderer_test::GroupValues(500));
    grow.Spawn(499, renderer_test::GroupLocalAt(9.0e5, 0.0, 0.0));
    REQUIRE(bench.scene.Apply(renderer_test::GroupChanges(grow.View())));
    bool wasWaiting = false;
    for (uint32 step = 0; step < 4; ++step) {
        const PolyteRowSource polyte(bench.scene.scene, bench.scene.gpu, bench.scene.meshes,
                                     bench.scene.polyte);
        const bool waits = !polyte.HasAllGpuRows(0);
        REQUIRE(bench.Update());
        CHECK(bench.state.IsStatic(0) == !waits);
        // 기다리던 것이 끝난 때에도 한 번 더 낸다.
        const usize count = step == 0 ? 2u : (waits || wasWaiting ? 1u : 0u);
        CHECK(bench.HasChanges(count, true));
        wasWaiting = waits;
        REQUIRE(step != 0 || waits);
        REQUIRE(bench.scene.Apply());
    }

    CHECK(!wasWaiting);
}

// 그리지 못한 물체는 다음 갱신에 상자를 한 번 낸다. 다시 적으면 또 나온다. 층은 그대로다.
TEST(VirtualShadowSceneState_UndrawnRowsAreDrawnAgain) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, DrawMaterialId, PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(bench.scene.Add(2, PolyteSceneBench::WorldOffsetId) && bench.Update());
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 정적인 것은 두 층, 동적인 것은 동적 층에 낸다.
    for (uint32 step = 0; step < VirtualShadowStaticChangeLimit + 2; ++step) {
        bench.state.ReportUndrawn(0);
        bench.state.ReportUndrawn(0);
        REQUIRE(bench.Rest(1));
        CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(0));
    }

    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.state.ReportUndrawn(1);
    REQUIRE(bench.Rest(1));
    CHECK(bench.HasChanges(1, false) && !bench.state.IsStatic(1));
    CHECK(Covers(bench.state.Changes()[0], Vec3d(150.0, -50.0, -50.0), Vec3d(250.0, 50.0, 50.0)));

    // 늘 변하는 물체와 모르는 행은 적지 않는다.
    bench.state.ReportUndrawn(2);
    bench.state.ReportUndrawn(3);
    bench.state.ReportUndrawn(NumericLimits<uint32>::Max());
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 사이에 갱신이 없던 프레임이 있어도 잊지 않는다.
    bench.state.ReportUndrawn(0);
    REQUIRE(bench.scene.Apply() && bench.scene.Apply() && bench.Rest(1));
    CHECK(bench.HasChanges(1, true));

    // 적은 뒤에 숨기면 지울 상자만 나오고, 다시 보일 때 표시가 남아 있지 않다.
    bench.state.ReportUndrawn(0);
    REQUIRE(bench.SetFlags(0, RenderInstanceVisible) && bench.Update());
    CHECK(bench.HasChanges(1, true));
    bench.state.ReportUndrawn(0);
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags) && bench.Update());
    CHECK(bench.state.Changes().Size() == 1);
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 그리지 못한 프레임은 쉰 것으로 센다. 물체가 움직인 것이 아니다.
    for (uint32 step = 0; step < VirtualShadowStillUpdates; ++step) {
        bench.state.ReportUndrawn(1);
        REQUIRE(bench.Rest(1) && !bench.state.Changes().IsEmpty());
    }

    CHECK(bench.state.IsStatic(1));
}

// bin으로 적으면 그 bin을 쓰는 Polyte 물체가 모두, 그것만 나온다.
TEST(VirtualShadowSceneState_UndrawnBinsFindTheirRows) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, PolyteSceneBench::MaskedId));
    REQUIRE(bench.scene.Add(1, PolyteSceneBench::TwoSidedId));
    REQUIRE(bench.scene.Add(2, PolyteSceneBench::MaskedId));
    // Polyte가 없는 메시다.
    REQUIRE(bench.scene.Add(3, PolyteSceneBench::MaskedId, PlainInstanceFlags, 1));
    REQUIRE(bench.Rest(2) && bench.state.Changes().IsEmpty());
    const PolyteRowSource polyte(bench.scene.scene, bench.scene.gpu, bench.scene.meshes,
                                 bench.scene.polyte);
    REQUIRE(polyte.IsActive() && polyte.Draws(0) && polyte.Draws(1) && polyte.Draws(2));
    CHECK(!polyte.Draws(3));
    const Span<const uint32> masked = polyte.BinsOf(0);
    const Span<const uint32> other = polyte.BinsOf(1);
    REQUIRE(masked.Size() == 1 && other.Size() == 1 && masked[0] != other[0]);

    bench.state.ReportUndrawnBins(polyte, {});
    const uint32 unused[] = {math::Max(masked[0], other[0]) + 1};
    bench.state.ReportUndrawnBins(polyte, unused);
    REQUIRE(bench.Update() && bench.state.Changes().IsEmpty());

    const uint32 twice[] = {masked[0], masked[0]};
    bench.state.ReportUndrawnBins(polyte, twice);
    REQUIRE(bench.Update() && bench.HasChanges(2, true));
    CHECK(math::Abs(bench.state.Changes()[0].center.x) < 1.0e-6);
    CHECK(math::Abs(bench.state.Changes()[1].center.x - 400.0) < 1.0e-6);

    const uint32 both[] = {math::Min(masked[0], other[0]), math::Max(masked[0], other[0])};
    bench.state.ReportUndrawnBins(polyte, both);
    REQUIRE(bench.Update());
    CHECK(bench.HasChanges(3, true));
}

// 제자리에서 늘 변하는 물체는 상자가 바뀔 때만, 동적 층으로만 알린다. WPO가 거리로 꺼지는 물체는
// 성긴 단계에서 정적이므로, 쉬고 있으면 모양이 바뀔 때 두 층으로 알린다.
TEST(VirtualShadowSceneState_DeformingObjects) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, PolyteSceneBench::WorldOffsetId));
    const RenderMaterialId material = PolyteSceneBench::WorldOffsetId;
    RenderInstanceAdd add = renderer_test::InstanceAddOf(1, renderer_test::TranslationOf(300.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    add.desc.worldPositionOffsetDisableDistance = 2000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.Apply(changes) && bench.Update() && bench.state.Changes().Size() == 2);
    CHECK(!bench.state.Changes()[0].touchesStatic && bench.state.Changes()[0].unbounded);
    CHECK(bench.state.Changes()[1].touchesStatic && bench.state.Changes()[1].unbounded);
    REQUIRE(bench.Rest(VirtualShadowStillUpdates + 2) && bench.state.Changes().IsEmpty());
    CHECK(!bench.state.IsStatic(0) && bench.state.IsStatic(1));
    CHECK(bench.state.Deforms(0) && bench.state.Deforms(1));
    CHECK(!bench.state.IsOffsetByDistance(0) && bench.state.IsOffsetByDistance(1));

    // 플래그가 바뀌면 ShapeFrame이 오르지만 상자는 그대로다.
    const uint32 flags = PlainInstanceFlags | RenderInstanceNoReflectionCapture;
    REQUIRE(bench.SetFlags(0, flags) && bench.Update());
    CHECK(bench.state.Changes().IsEmpty());
    REQUIRE(bench.SetFlags(1, flags) && bench.Update());
    CHECK(bench.HasChanges(1, true) && !bench.state.IsStatic(1));
    REQUIRE(bench.Move(0, renderer_test::TranslationOf(0.0, 300.0)) && bench.Update());
    CHECK(bench.HasChanges(2, false));
    // 자주 움직이는 동안에는 어느 단계에서도 정적 층에 없다.
    REQUIRE(bench.Move(1, renderer_test::TranslationOf(0.0, 900.0)) && bench.Update());
    CHECK(bench.HasChanges(2, false));
    REQUIRE(bench.Rest(VirtualShadowStillUpdates));
    CHECK(bench.HasChanges(1, true) && bench.state.IsStatic(1) && bench.state.Deforms(1));
    REQUIRE(bench.Move(1, renderer_test::TranslationOf(0.0, 950.0)) && bench.Update());
    CHECK(bench.HasChanges(2, true));

    // WPO가 없는 머티리얼로 바꾸면 100번 쉰 뒤에 정적이 된다.
    REQUIRE(bench.scene.Assign(0, DrawMaterialId) && bench.Update());
    CHECK(!bench.state.Changes().IsEmpty() && !bench.state.IsStatic(0));
    REQUIRE(bench.Rest(VirtualShadowStillUpdates));
    CHECK(bench.state.IsStatic(0) && bench.HasChanges(1, true));
}

// WPO를 끄는 단계가 바뀌면 거리로 꺼지는 물체의 상자만, 바뀐 화면의 방향광에만 낸다.
TEST(VirtualShadowSceneState_WorldOffsetShifts) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.AddScreen(0.0) && bench.AddScreen(500.0));
    REQUIRE(bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, PolyteSceneBench::WorldOffsetId));
    const RenderMaterialId material = PolyteSceneBench::WorldOffsetId;
    RenderInstanceAdd add = renderer_test::InstanceAddOf(2, renderer_test::TranslationOf(300.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    add.desc.worldPositionOffsetDisableDistance = 2000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.Apply(changes));
    REQUIRE(bench.readers.TryPushBack(0u) && bench.readers.TryPushBack(1u));
    bench.shifts[0] = -3;
    bench.shifts[1] = VirtualShadowOrthographicShift;
    REQUIRE(bench.Update() && bench.Rest(1) && bench.state.Changes().IsEmpty());
    const uint32 first = 1u << bench.state.SlotOf(StateBench::KeyOf(0));
    const uint32 second = 1u << bench.state.SlotOf(StateBench::KeyOf(1));
    const auto hasBox = [&bench](uint32 views, bool touchesStatic) noexcept {
        const Span<const VirtualShadowChange> boxes = bench.state.Changes();
        return boxes.Size() == 1 && boxes[0].views == views && !boxes[0].localLights &&
               boxes[0].touchesStatic == touchesStatic && boxes[0].unbounded &&
               Covers(boxes[0], Vec3d(250.0, -50.0, -50.0), Vec3d(350.0, 50.0, 50.0));
    };

    bench.shifts[0] = -4;
    REQUIRE(bench.Rest(1));
    CHECK(hasBox(first, true) && bench.state.IsStatic(2));
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    // 방향광을 읽지 않은 프레임은 그려 둔 페이지의 값을 잊지 않는다.
    bench.shifts[0] = VirtualShadowNoDirectionalShift;
    REQUIRE(bench.Rest(2) && bench.state.Changes().IsEmpty());
    bench.shifts[0] = -4;
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.shifts[0] = VirtualShadowNoDirectionalShift;
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.shifts[0] = -5;
    bench.shifts[1] = -5;
    REQUIRE(bench.Rest(1));
    CHECK(hasBox(first | second, true));

    // 쉬던 화면은 돌아왔을 때 견준다. 아주 사라졌던 화면에는 그려 둔 것이 없다.
    bench.readers.Clear();
    REQUIRE(bench.readers.TryPushBack(1u) && bench.idle.TryPushBack(StateBench::KeyOf(0)));
    bench.shifts[0] = -6;
    REQUIRE(bench.Rest(1) && bench.state.Changes().IsEmpty());
    bench.idle.Clear();
    REQUIRE(bench.readers.TryPushBack(0u) && bench.Rest(1));
    CHECK(hasBox(first, true));
    bench.readers.Clear();
    REQUIRE(bench.readers.TryPushBack(1u) && bench.Rest(1));
    bench.shifts[0] = -7;
    REQUIRE(bench.readers.TryPushBack(0u) && bench.Rest(1) && bench.state.Changes().IsEmpty());

    // 움직인 물체는 동적 층에만 있다.
    REQUIRE(bench.Move(2, renderer_test::TranslationOf(300.0, 10.0)) && bench.Update());
    bench.shifts[1] = -8;
    REQUIRE(bench.Rest(1));
    CHECK(bench.state.Changes().Size() == 1 && !bench.state.Changes()[0].touchesStatic);
    CHECK(bench.state.Changes()[0].views == second);
}

// "늘 평가" 머티리얼은 끄는 거리가 있어도 꺼지지 않는다. 어느 단계에서도 정적 층에 두지 않는다.
TEST(VirtualShadowSceneState_AlwaysEvaluatedOffsetsStayDynamic) {
    StateBench bench;
    const RenderMaterialId material = PolyteSceneBench::WorldOffsetId;
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(300.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    add.desc.worldPositionOffsetDisableDistance = 2000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.ready && bench.scene.Apply(changes) && bench.Update());
    CHECK(bench.state.IsStatic(0) && bench.state.IsOffsetByDistance(0));

    PolyteSceneBench::Options options;
    options.usesWpo = true;
    options.alwaysEvaluatesWpo = true;
    options.shaderSet = 0x72;
    renderer_test::TestMaterial always(bench.scene.allocator, options);
    RenderMaterialTable& table = bench.scene.materials.table;
    REQUIRE(always.ready && table.Replace(material, always.Desc()));
    bench.scene.scene.ApplyMaterialChanges(table, false);
    table.ClearChanged();
    REQUIRE(bench.scene.Apply() && bench.Update());
    CHECK(bench.HasChanges(1, true));
    CHECK(!bench.state.IsStatic(0) && !bench.state.IsOffsetByDistance(0) && bench.state.Deforms(0));
    REQUIRE(bench.Rest(VirtualShadowStillUpdates + 2));
    CHECK(!bench.state.IsStatic(0) && bench.state.Changes().IsEmpty());
    bench.scene.scene.Clear(bench.scene.meshes, bench.scene.materials);
}

// 화소의 모양이 달라지는 머티리얼은 정적 층에 두지 않는다. WPO가 거리로 꺼지는 물체도, 꺼진
// 단계에서 모양이 계속 달라지므로 어느 단계에서도 정적이 아니다.
TEST(VirtualShadowSceneState_AnimatedShapesStayDynamic) {
    StateBench bench;
    const RenderMaterialId material = PolyteSceneBench::WorldOffsetId;
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(300.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    add.desc.worldPositionOffsetDisableDistance = 2000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.ready && bench.scene.Apply(changes));
    REQUIRE(bench.scene.Add(1, PolyteSceneBench::MaskedId) && bench.Update());
    CHECK(bench.state.IsStatic(0) && bench.state.IsOffsetByDistance(0));
    CHECK(bench.state.IsStatic(1) && !bench.state.Deforms(1));

    PolyteSceneBench::Options options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.animatesPixelShape = true;
    options.shaderSet = 0x73;
    renderer_test::TestMaterial blinking(bench.scene.allocator, options);
    options.usesWpo = true;
    options.shaderSet = 0x74;
    renderer_test::TestMaterial blinkingOffset(bench.scene.allocator, options);
    options = {};
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.shaderSet = 0x75;
    renderer_test::TestMaterial steady(bench.scene.allocator, options);
    RenderMaterialTable& table = bench.scene.materials.table;
    REQUIRE(blinking.ready && blinkingOffset.ready && steady.ready);
    REQUIRE(table.Replace(material, blinkingOffset.Desc()) &&
            table.Replace(PolyteSceneBench::MaskedId, blinking.Desc()));
    bench.scene.scene.ApplyMaterialChanges(table, false);
    table.ClearChanged();
    REQUIRE(bench.scene.Apply() && bench.Update());
    // 정적 층에 그려 둔 것을 지운다.
    CHECK(bench.HasChanges(2, true));
    for (uint32 row = 0; row < 2; ++row) {
        CHECK(!bench.state.IsStatic(row) && bench.state.Deforms(row));
        CHECK(!bench.state.IsOffsetByDistance(row));
    }

    // 쉬어도 돌아오지 않는다.
    REQUIRE(bench.Rest(VirtualShadowStillUpdates + 2));
    CHECK(!bench.state.IsStatic(0) && !bench.state.IsStatic(1) && bench.state.Changes().IsEmpty());

    // 달라지지 않는 머티리얼로 바꾸면 쉰 뒤에 정적이 된다.
    REQUIRE(table.Replace(PolyteSceneBench::MaskedId, steady.Desc()));
    bench.scene.scene.ApplyMaterialChanges(table, false);
    table.ClearChanged();
    REQUIRE(bench.scene.Apply() && bench.Update());
    CHECK(!bench.state.Deforms(1) && !bench.state.IsStatic(1));
    REQUIRE(bench.Rest(VirtualShadowStillUpdates));
    CHECK(bench.state.IsStatic(1) && !bench.state.IsStatic(0));
    bench.scene.scene.Clear(bench.scene.meshes, bench.scene.materials);
}

// 할당이 실패하면 오류를 돌려주고, 다시 부르면 이어서 쓸 수 있다.
TEST(VirtualShadowSceneState_SurvivesAllocationFailures) {
    StateBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.AddGroup(1, DrawMaterialId, 100, 500.0) && bench.scene.Apply());
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        test::NFailAllocator failing(bench.scene.allocator);
        VirtualShadowSceneState state(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> updated = bench.TryUpdate(state);
        failing.DisableFailure();
        if (updated) {
            break;
        }

        ++failures;
        CHECK(updated.Error() == ErrorCode::OutOfMemory);
        REQUIRE(bench.TryUpdate(state));
        CHECK(state.IsStatic(0) && state.IsStatic(1));
        REQUIRE(attempt < 100);
    }

    CHECK(failures >= 3);
}

// 임의의 사건을 이어 넣으며, 그려진 것을 인스턴스마다 따로 세어 견준다. 달라진 인스턴스의 옛 자리와
// 새 자리는 그것이 든 층까지 상자가 덮어야 하고, 달라진 것이 없으면 상자도 없어야 한다.
constexpr uint32 SingleRows = 6;
constexpr uint32 GroupRows = 2;
constexpr uint32 RowCount = SingleRows + GroupRows;
constexpr uint32 SlotCount = 70;
constexpr uint32 ScreenCount = 3;
constexpr uint32 ReaderCount = 2;

// 자리 하나에 그려진 것이다.
struct DrawnInstance {
    bool present = false;
    bool isStatic = false;
    // 모양이 바뀔 때마다 하나씩 오른다.
    uint32 version = 0;
    Vec3d low;
    Vec3d high;
    // 그리는 거리 안인 화면의 bit와, 지역 광원에서 안인가다.
    uint32 views = 0;
    // views가 그려 둔 것과 맞는 화면이다. 쉬는 동안 바뀐 물체의 페이지는 이미 버려졌으므로 그
    // 화면이 돌아왔을 때 견줄 것이 없다.
    uint32 known = 0;
    bool local = false;
};

struct Model {
    explicit Model(Allocator& allocator) noexcept : drawn(allocator), slots(allocator) {
        ready = drawn.TryResize(usize{RowCount} * SlotCount).IsOk() &&
                slots.TryResize(usize{GroupRows} * SlotCount).IsOk();
    }

    struct Object {
        bool alive = false;
        bool casts = true;
        uint32 generation = 0;
        uint32 version = 0;
        Mat4d world = Mat4d::Identity();
        double farthest = 0.0;
        RenderMaterialId material;
    };

    struct Slot {
        bool occupied = false;
        uint32 version = 0;
        Mat4d local = Mat4d::Identity();
    };

    Slot& SlotOf(uint32 row, uint32 slot) noexcept {
        return slots[usize{row - SingleRows} * SlotCount + slot];
    }

    Object objects[RowCount];
    // 앞의 Update에서 본 것이다.
    Array<DrawnInstance> drawn;
    Array<Slot> slots;
    bool ready = false;
};

struct RandomBench {
    explicit RandomBench(uint64 seed) noexcept : model(bench.scene.allocator), random(seed) {
    }

    Mat4d RandomPlace() noexcept {
        return Mat4d::Translation(Vec3d(random.NextDouble01() * 4000.0 - 2000.0,
                                        random.NextDouble01() * 4000.0 - 2000.0, 0.0));
    }

    RenderMaterialId RandomMaterial() noexcept {
        return random.NextBool() ? DrawMaterialId : PolyteSceneBench::MaskedId;
    }

    bool AddObject(uint32 row) noexcept {
        Model::Object& object = model.objects[row];
        object.alive = true;
        object.casts = true;
        ++object.generation;
        ++object.version;
        object.world = RandomPlace();
        object.material = RandomMaterial();
        const bool isGroup = row >= SingleRows;
        // 절반은 그리는 거리가 있다.
        object.farthest = !isGroup && row % 2 == 0 ? 1500.0 : 0.0;
        RenderInstanceAdd add =
            isGroup
                ? renderer_test::GroupAddOf(row, object.world, PlainInstanceFlags,
                                            object.generation)
                : renderer_test::InstanceAddOf(row, object.world,
                                               row == 1 ? PlainInstanceFlags | RenderInstanceMovable
                                                        : PlainInstanceFlags,
                                               renderer_test::BoxMeshId(row % 2));
        add.id = renderer_test::InstanceId(row, object.generation);
        add.desc.maxDrawDistance = object.farthest;
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&object.material, 1);
        if (!isGroup) {
            SceneChangeList changes;
            changes.adds = Span<const RenderInstanceAdd>(&add, 1);
            return bench.scene.Apply(changes);
        }

        for (uint32 slot = 0; slot < SlotCount; ++slot) {
            model.SlotOf(row, slot) =
                Model::Slot{true, 0, Mat4d::Translation(Vec3d(200.0 * slot, 0.0, 0.0))};
        }

        const RenderInstanceGroupUpdate update = renderer_test::AllSlots(
            renderer_test::InstanceId(row, object.generation),
            renderer_test::GroupValues(SlotCount),
            renderer_test::MakeLinePayload(bench.scene.allocator, SlotCount, 200.0));
        return bench.scene.Apply(renderer_test::GroupChanges(update, &add));
    }

    // 자리 몇 개를 바꾸고, 가끔 같은 적용에서 묶음도 옮긴다.
    bool ChangeSlots(uint32 row) noexcept {
        Model::Object& object = model.objects[row];
        renderer_test::GroupUpdate update(bench.scene.allocator,
                                          renderer_test::InstanceId(row, object.generation),
                                          renderer_test::GroupValues(SlotCount));
        const uint32 count = 1 + random.NextUInt32Below(3);
        const uint32 first = random.NextUInt32Below(SlotCount - 8);
        for (uint32 index = 0; index < count; ++index) {
            const uint32 number = first + index * 2;
            Model::Slot& slot = model.SlotOf(row, number);
            const uint32 kind = random.NextUInt32Below(4);
            if (kind == 0 && slot.occupied) {
                slot.occupied = false;
                renderer_test::GroupUpdate::Push(update.emptied, number);
                continue;
            }

            if (kind == 1 && slot.occupied) {
                // 상자는 그대로이고 모양만 다르다.
                slot.local =
                    MakeRotation(Rotator<double>(0.0, 180.0, 0.0).ToQuaternion()) * slot.local;
            } else {
                slot.local = RandomPlace();
            }

            ++slot.version;
            if (slot.occupied) {
                update.Place(number, renderer_test::GroupLocal(slot.local));
            } else {
                slot.occupied = true;
                update.Spawn(number, renderer_test::GroupLocal(slot.local));
            }
        }

        SceneChangeList changes = renderer_test::GroupChanges(update.View());
        RenderInstanceTransform moved;
        if (random.NextUInt32Below(4) == 0) {
            object.world = RandomPlace();
            moved.id = renderer_test::InstanceId(row, object.generation);
            moved.localToWorld = object.world;
            changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        }

        RenderMaterialAssignment assigned;
        if (random.NextUInt32Below(4) == 0) {
            object.material = object.material == RenderMaterialId(DrawMaterialId)
                                  ? PolyteSceneBench::MaskedId
                                  : DrawMaterialId;
            ++object.version;
            assigned.instance = renderer_test::InstanceId(row, object.generation);
            assigned.material = object.material;
            changes.materialAssignments = Span<const RenderMaterialAssignment>(&assigned, 1);
        }

        return bench.scene.Apply(changes);
    }

    bool Event() noexcept {
        const uint32 row = random.NextUInt32Below(RowCount);
        Model::Object& object = model.objects[row];
        if (!object.alive) {
            return AddObject(row);
        }

        const RenderInstanceId id = renderer_test::InstanceId(row, object.generation);
        SceneChangeList changes;
        switch (random.NextUInt32Below(6)) {
        case 0: {
            RenderInstanceTransform moved;
            object.world = RandomPlace();
            moved.id = id;
            moved.localToWorld = object.world;
            changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
            return bench.scene.Apply(changes);
        }

        case 1: {
            object.casts = !object.casts;
            const uint32 flags = RenderInstanceVisible |
                                 (object.casts ? uint32{RenderInstanceCastShadow} : 0u) |
                                 (row == 1 ? uint32{RenderInstanceMovable} : 0u);
            const RenderInstanceFlagsUpdate update{id, flags};
            changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
            return bench.scene.Apply(changes);
        }

        case 2: {
            object.alive = false;
            changes.removes = Span<const RenderInstanceId>(&id, 1);
            // 바로 다음 적용에서 같은 행에 새 물체가 올 때가 있다.
            return bench.scene.Apply(changes) && (random.NextBool() || AddObject(row));
        }

        case 3: {
            RenderMaterialAssignment assigned;
            object.material = object.material == RenderMaterialId(DrawMaterialId)
                                  ? PolyteSceneBench::MaskedId
                                  : DrawMaterialId;
            ++object.version;
            assigned.instance = id;
            assigned.material = object.material;
            changes.materialAssignments = Span<const RenderMaterialAssignment>(&assigned, 1);
            return bench.scene.Apply(changes);
        }

        default:
            return row < SingleRows || ChangeSlots(row);
        }
    }

    // 화면 가운데 하나를 옮기거나, 읽는 화면을 쉬게 하거나 되돌린다.
    bool ChangeScreens() noexcept {
        const uint32 screen = random.NextUInt32Below(ScreenCount);
        bench.screens[screen].view.cameraLocation =
            Vec3d(random.NextDouble01() * 4000.0 - 2000.0, 0.0, 0.0);
        reading = random.NextUInt32Below(4);
        bench.readers.Clear();
        bench.idle.Clear();
        bool listed = true;
        for (uint32 reader = 0; reader < ReaderCount; ++reader) {
            listed = listed && ((reading >> reader & 1u) != 0
                                    ? bench.readers.TryPushBack(reader).IsOk()
                                    : bench.idle.TryPushBack(StateBench::KeyOf(reader)).IsOk());
        }

        return listed;
    }

    // 지금 그려질 것이다. 쉬는 화면의 답은 앞의 것이다.
    DrawnInstance Now(uint32 row, uint32 slot, const DrawnInstance& before) noexcept {
        DrawnInstance now;
        const Model::Object& object = model.objects[row];
        const bool isGroup = row >= SingleRows;
        Mat4d world = object.world;
        now.present = object.alive && object.casts && (isGroup || slot == 0);
        now.version = object.version * 4096;
        if (isGroup) {
            const Model::Slot& entry = model.SlotOf(row, slot);
            now.present = now.present && entry.occupied;
            now.version += entry.version;
            world = entry.local * object.world;
        }

        const Vec3d center = world.GetTranslation();
        now.low = center - Vec3d::Splat(50.0);
        now.high = center + Vec3d::Splat(50.0);
        now.isStatic = now.present && bench.state.IsStatic(row);
        const auto isNear = [&](uint32 screen) noexcept {
            return object.farthest <= 0.0 ||
                   (center - bench.screens[screen].view.cameraLocation).Length() <= object.farthest;
        };
        for (uint32 reader = 0; reader < ReaderCount; ++reader) {
            const uint32 bit = 1u << reader;
            const bool isRead = (reading & bit) != 0;
            const bool isSame = before.present && now.present && before.version == now.version &&
                                before.isStatic == now.isStatic && before.low == now.low;
            const bool isKnown = isRead || (isSame && (before.known & bit) != 0);
            const bool inside = isRead ? isNear(reader) : (before.views & bit) != 0;
            now.known |= isKnown ? bit : 0u;
            now.views |= inside && isKnown ? bit : 0u;
        }

        for (uint32 screen = 0; screen < ScreenCount; ++screen) {
            now.local = now.local || isNear(screen);
        }

        return now;
    }

    // box가 층과 광원까지 맞는 상자 하나에 덮이는가다. views는 화면의 bit다.
    bool IsCovered(const DrawnInstance& box, bool touchesStatic, uint32 views,
                   bool local) const noexcept {
        const auto covered = [&](uint32 slot) noexcept {
            for (const VirtualShadowChange& change : bench.state.Changes()) {
                const bool reaches = slot == NoVirtualShadowViewSlot
                                         ? change.localLights
                                         : (change.views >> slot & 1u) != 0;
                if (reaches && (!touchesStatic || change.touchesStatic) &&
                    Covers(change, box.low, box.high)) {
                    return true;
                }
            }

            return false;
        };
        bool all = !local || covered(NoVirtualShadowViewSlot);
        for (uint32 reader = 0; reader < ReaderCount; ++reader) {
            if ((views >> reader & 1u) != 0) {
                all = all && covered(bench.state.SlotOf(StateBench::KeyOf(reader)));
            }
        }

        return all;
    }

    // Update 뒤에 부른다. 덮이지 않은 것의 수를 missing에 더하고 달라진 인스턴스의 수를 돌려준다.
    uint32 Compare(uint32& missing) noexcept {
        uint32 changed = 0;
        unknown = 0;
        for (uint32 row = 0; row < RowCount; ++row) {
            for (uint32 slot = 0; slot < SlotCount; ++slot) {
                DrawnInstance& before = model.drawn[usize{row} * SlotCount + slot];
                const DrawnInstance now = Now(row, slot, before);
                const bool same =
                    before.present == now.present &&
                    (!now.present || (before.version == now.version &&
                                      before.isStatic == now.isStatic && before.low == now.low));
                if (!same) {
                    ++changed;
                    missing += before.present && !IsCovered(before, before.isStatic, before.views,
                                                            before.local)
                                   ? 1u
                                   : 0u;
                    missing += now.present && !IsCovered(now, now.isStatic, now.views, now.local)
                                   ? 1u
                                   : 0u;
                } else if (now.present) {
                    const uint32 views = (before.views ^ now.views) & before.known & now.known;
                    unknown += (now.known & ~before.known) != 0 ? 1u : 0u;
                    const bool local = before.local != now.local;
                    changed += views != 0 || local ? 1u : 0u;
                    missing += IsCovered(now, now.isStatic, views, local) ? 0u : 1u;
                }

                before = now;
            }
        }

        return changed;
    }

    StateBench bench;
    Model model;
    RandomStream random;
    // 마지막 Compare에서, 쉬다 돌아와 견줄 것이 없던 화면을 가진 인스턴스의 수다. 상자가 더 나올 수
    // 있다.
    uint32 unknown = 0;
    // 읽는 화면의 bit다.
    uint32 reading = (1u << ReaderCount) - 1;
};

TEST(VirtualShadowSceneState_CoversRandomChanges) {
    uint32 quiet = 0;
    uint32 busy = 0;
    uint32 becameStatic = 0;
    for (uint64 seed = 1; seed <= 6; ++seed) {
        RandomBench bench(seed);
        REQUIRE(bench.bench.scene.ready && bench.model.ready);
        for (uint32 screen = 0; screen < ScreenCount; ++screen) {
            REQUIRE(bench.bench.AddScreen(1000.0 * screen));
        }

        for (uint32 reader = 0; reader < ReaderCount; ++reader) {
            REQUIRE(bench.bench.readers.TryPushBack(reader));
        }

        for (uint32 row = 0; row < RowCount; ++row) {
            REQUIRE(bench.AddObject(row));
        }

        uint32 missing = 0;
        uint32 noisy = 0;
        for (uint32 frame = 0; frame < 200; ++frame) {
            const uint32 events = bench.random.NextUInt32Below(3);
            for (uint32 event = 0; event < events; ++event) {
                REQUIRE(bench.Event());
            }

            // 사건이 없는 적용이 끼는 때도 있다.
            REQUIRE(bench.random.NextUInt32Below(4) != 0 || bench.bench.scene.Apply());
            REQUIRE(bench.random.NextUInt32Below(4) != 0 || bench.ChangeScreens());
            // 100번 쉬어 정적으로 돌아가는 물체도 만든다.
            const uint32 updates = frame % 40 == 39 ? VirtualShadowStillUpdates + 1 : 1;
            for (uint32 update = 0; update < updates; ++update) {
                REQUIRE(bench.bench.Update());
                const uint32 changed = bench.Compare(missing);
                // 두 사건이 서로를 되돌리면 상자가 나와도 달라진 것이 없다.
                noisy += events <= 1 && changed == 0 && bench.unknown == 0 &&
                                 !bench.bench.state.Changes().IsEmpty()
                             ? 1u
                             : 0u;
                quiet += changed == 0 ? 1u : 0u;
                busy += changed != 0 ? 1u : 0u;
                becameStatic += bench.bench.state.IsStatic(1) ? 1u : 0u;
            }
        }

        CHECK(missing == 0);
        CHECK(noisy == 0);
    }

    // 시험이 두 갈래를 모두 지났다.
    CHECK(quiet > 1000 && busy > 500 && becameStatic > 0);
}

} // namespace rocks::virtual_shadow_scene_state_test
