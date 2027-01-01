// 붓을 끄는 도구의 시험이다(Docs/Design/Foliage 11.7절, 11.8절, 11.14절 FL3a4): 누름 하나가
// 되돌리기 하나, 멈춰 있어도 찍음, 읽는 중인 타입, Shift와 I와 Ctrl, 차례로 놓기, 까닭.
#include "FoliageToolTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::foliage_tool_paint_tests_file {

namespace {

using namespace rocks::test::foliage_tools_support;

constexpr FoliageToolInput Shift{.isShift = true};
constexpr FoliageToolInput Control{.isControl = true};
constexpr FoliageToolInput PlaceKey{.placesOne = true};

usize CountType(StrokeBench& bench, uint64 type) noexcept {
    SoftObjectRef<FoliageType> wanted(FoliageAllocator());
    Array<FoliageFoundInstance> found(FoliageAllocator());
    CHECK(wanted.TryAssign(asset_test::FixedId(type), StringView()) &&
          bench.search.Focus(wanted, Vec3d::Zero(), 100000.0) &&
          bench.search.Collect(Vec3d::Zero(), 100000.0, found));
    return found.Size();
}

// 아직 읽지 않은 타입 하나를 켠 도구다. StrokeBench는 풀을 미리 읽으므로 나무를 쓴다.
struct LateRig {
    explicit LateRig(StrokeBench& bench) noexcept : rig(bench, false) {
        rig.types.Add(TreeType, &FillGrass);
        REQUIRE(type.TryAssign(asset_test::FixedId(TreeType), StringView()) &&
                rig.editor.AddToPalette(type));
    }

    ToolRig rig;
    SoftObjectRef<FoliageType> type{FoliageAllocator()};
};

} // namespace

// 누름 하나에 여러 번 찍어도 되돌리기는 하나다. 끌면 다음 Tick에 새 자리를 찍는다.
TEST(FoliageEditor_PaintPressIsOneUndo) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 1000.0);
    ToolRig rig(bench);
    rig.Load();
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}));
    CHECK(rig.Count() == BrushCount && rig.session->NeedsTick());
    rig.session->Drag(RayAt(300.0, 0.0), {});
    CHECK(rig.Count() == BrushCount); // 찍는 것은 Tick이다
    rig.Tick();
    CHECK(rig.Count() > BrushCount && rig.editor.History().IsOpen());
    // 팔레트의 수는 떼기 전에도 맞다. 수가 그대로면 화면을 다시 만들지 않는다.
    const FoliageToolTypes& types = rig.session->Types();
    const usize stamped = rig.Count();
    CHECK(types.At(0).placed == stamped);
    const uint64 revision = types.Revision();
    rig.Tick();
    const usize painted = rig.Count();
    CHECK(types.At(0).placed == painted);
    CHECK((types.Revision() == revision) == (painted == stamped));
    rig.session->EndPress();
    CHECK(!rig.editor.History().IsOpen() && !rig.session->IsPressed());
    CHECK(rig.editor.Undo() && rig.Count() == 0);
    CHECK(rig.editor.Redo() && rig.Count() == painted);
    CHECK(rig.notices.IsEmpty());

    // 면이 없는 곳은 받지 않고 되돌리기도 남지 않는다.
    CHECK(!rig.session->Press(RayAt(5000.0, 0.0), {}) && !rig.session->IsPressed());
    CHECK(!rig.editor.History().IsOpen());
}

// 누를 때 타입을 아직 읽는 중이면 기다리고, 붓이 멈춰 있어도 준비된 Tick에 칠한다.
TEST(FoliageEditor_HeldBrushStampsWhenTheTypeIsReady) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    LateRig late(bench);
    ToolRig& rig = late.rig;
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}));
    CHECK(rig.session->Types().IsWaiting() && rig.Count() == 0);
    rig.Load();
    CHECK(rig.session->IsPressed() && CountType(bench, TreeType) == BrushCount);
    rig.session->EndPress();
    CHECK(rig.notices.IsEmpty());
}

// 준비되기 전에 떼면 놓지 않고 까닭을 알린다. 빈 되돌리기는 남지 않는다.
TEST(FoliageEditor_PaintTellsWhyNothingWasPlaced) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    LateRig late(bench);
    ToolRig& rig = late.rig;
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}));
    rig.session->EndPress();
    REQUIRE(rig.Count() == 0 && rig.Heard(FoliageEditNoticeKind::TypesNotReady) == 1);
    CHECK(!rig.editor.History().CanUndo().allowed);

    rig.Load();
    rig.canEditLevel = false;
    CHECK(rig.Click(0.0, 0.0) && rig.Count() == 0);
    REQUIRE(rig.Heard(FoliageEditNoticeKind::ReadOnlyLevel) == 1 && rig.notices.Size() == 2);
    CHECK(rig.notices[1].count > 0);
    rig.canEditLevel = true;

    CHECK(rig.session->Types().SetEnabled(late.type.asset, false));
    CHECK(rig.Click(0.0, 0.0) && rig.Count() == 0);
    CHECK(rig.Heard(FoliageEditNoticeKind::NoTypes) == 1);

    // 편집하는 판이 없는 타입이다.
    SoftObjectRef<FoliageType> missing(FoliageAllocator());
    REQUIRE(missing.TryAssign(asset_test::FixedId(MissingType), StringView()));
    CHECK(rig.editor.AddToPalette(missing));
    CHECK(rig.Click(0.0, 0.0) && rig.Heard(FoliageEditNoticeKind::TypesBroken) == 1);

    // 붓이 지나친, 충돌이 없는 메시를 누르면 까닭을 알린다. 충돌 상자는 필터가 받지 않는다.
    const ObjectHandle box = bench.surface.AddBox(Vec3d(500.0, 0.0, 0.0), Vec3d(5.0, 5.0, 5.0));
    rig.session->Pick(box, -1, {});
    CHECK(rig.Heard(FoliageEditNoticeKind::NoCollision) == 0);
    const ObjectHandle plate = bench.surface.AddPlate(0.0, 900.0);
    rig.session->Pick(plate, -1, {});
    CHECK(rig.Heard(FoliageEditNoticeKind::NoCollision) == 0);
    CHECK(rig.Current().With<ProceduralMeshComponent>(
        plate, [](ProceduralMeshComponent& value) noexcept {
            return value.SetCollisionEnabled(CollisionEnabled::NoCollision);
        }));
    rig.session->Pick(plate, -1, {});
    CHECK(rig.Heard(FoliageEditNoticeKind::NoCollision) == 1);
}

// Esc는 찍은 것을 되돌리고, 버튼을 뗄 때까지 다시 칠하지 않는다. 도구가 사라져도 되돌린다.
TEST(FoliageEditor_PaintCancels) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    CHECK(!rig.session->Cancel());
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}) && rig.Count() == BrushCount);
    CHECK(rig.session->Cancel() && rig.Count() == 0 && rig.session->IsPressed());
    CHECK(!rig.editor.History().IsOpen() && !rig.editor.History().CanUndo().allowed);
    rig.session->Drag(RayAt(50.0, 0.0), {});
    rig.Tick();
    CHECK(rig.Count() == 0 && !rig.session->Press(RayAt(0.0, 0.0), {}));
    rig.session->EndPress();
    CHECK(rig.Click(0.0, 0.0) && rig.Count() == BrushCount);

    REQUIRE(rig.session->Press(RayAt(100.0, 0.0), {}));
    rig.Tick();
    CHECK(rig.Count() > BrushCount);
    rig.session.Reset();
    CHECK(rig.Count() == BrushCount && !rig.editor.History().IsOpen());
}

// 도구를 바꾸면 버튼을 뗀 것과 같다.
TEST(FoliageEditor_ChangingTheToolEndsThePress) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}));
    rig.session->SetTool(FoliageToolKind::Erase);
    CHECK(!rig.session->IsPressed() && !rig.editor.History().IsOpen());
    CHECK(rig.Count() == BrushCount && rig.Click(0.0, 0.0) && rig.Count() == 0);
}

// Shift는 지우고, I는 누를 때 하나를 놓는다. 획 도중에 누르면 다음에 찍을 때부터다.
TEST(FoliageEditor_PaintFollowsTheHeldKeys) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}) && rig.Count() == BrushCount);
    rig.Tick(Shift);
    CHECK(rig.Count() == 0);
    rig.session->EndPress();

    rig.session->SetHeld(PlaceKey);
    CHECK(rig.session->IsPlacingOne() && rig.session->ShownBrushRadius() < BrushRadius);
    rig.session->SetHeld({});
    CHECK(!rig.session->IsPlacingOne() && rig.session->ShownBrushRadius() == BrushRadius);
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), PlaceKey));
    rig.Tick(PlaceKey);
    rig.session->Drag(RayAt(100.0, 0.0), PlaceKey);
    rig.Tick(PlaceKey);
    rig.session->EndPress();
    CHECK(rig.Count() == 1);

    rig.session->SetTool(FoliageToolKind::Single);
    CHECK(rig.session->IsPlacingOne() && rig.Click(100.0, 100.0) && rig.Count() == 2);
    CHECK(rig.Click(100.0, 100.0, Shift) && rig.Count() == 1);
}

// 하나를 놓는지 지우는지는 누른 때에 정한다. 버튼보다 키를 먼저 떼거나 도중에 눌러도 그대로다.
TEST(FoliageEditor_PlacingOneIsDecidedAtThePress) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    FoliageToolSession& session = *rig.session;
    REQUIRE(session.Press(RayAt(0.0, 0.0), PlaceKey) && rig.Count() == 1);
    rig.Tick({});
    CHECK(session.IsPlacingOne() && rig.Count() == 1);
    rig.Tick(Shift);
    CHECK(session.IsPlacingOne() && rig.Count() == 1);
    session.EndPress();

    // 칠하는 도중의 I는 듣지 않는다.
    REQUIRE(session.Press(RayAt(0.0, 0.0), {}));
    const usize painted = rig.Count();
    CHECK(painted > 1);
    rig.Tick(PlaceKey);
    CHECK(!session.IsPlacingOne());
    session.EndPress();

    // Shift로 지운 뒤 Shift를 먼저 떼어도 그 자리에 심지 않는다. 지우는 붓이 보인다.
    session.SetTool(FoliageToolKind::Single);
    session.SetHeld(Shift);
    CHECK(!session.IsPlacingOne() && session.ShownBrushRadius() == BrushRadius);
    REQUIRE(session.Press(RayAt(0.0, 0.0), Shift) && rig.Count() == 0);
    rig.Tick({});
    session.EndPress();
    CHECK(rig.Count() == 0);
}

// 붓의 압력은 한 번에 채우는 몫을 줄인다. 머물면 남은 몫을 같은 압력으로 조금씩 채운다(UE).
// 압력이 없는 Tick의 입력은 앞의 압력을 바꾸지 않는다.
TEST(FoliageEditor_PaintFollowsThePressure) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {.pressure = 0.5f}));
    const usize light = rig.Count();
    CHECK(light > 0 && light < BrushCount);
    rig.Tick();
    CHECK(rig.Count() > light && rig.Count() < BrushCount);
    rig.session->Drag(RayAt(0.0, 0.0), {});
    rig.Tick();
    CHECK(rig.Count() == BrushCount);
    rig.session->EndPress();
}

// Ctrl의 규칙 셋이다. 눌러야 하는 설정이면 Ctrl을 뗀 Tick에 획이 끝나고 다시 눌러도 잇지 않는다.
TEST(FoliageEditor_PaintFollowsTheControlRule) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    FoliageToolSession& session = *rig.session;
    const auto takes = [&](const FoliageToolInput& input) noexcept {
        const bool isTaken = session.Press(RayAt(0.0, 0.0), input);
        session.EndPress();
        return isTaken;
    };
    CHECK(takes({}) && takes(Control));
    session.SetControlType(FoliageEditorControlType::RequireNoCtrl);
    CHECK(takes({}) && !takes(Control));
    session.SetControlType(FoliageEditorControlType::RequireCtrl);
    CHECK(!takes({}) && takes(Control));

    const usize before = rig.Count();
    REQUIRE(session.Press(RayAt(150.0, 0.0), Control));
    rig.Tick(Control);
    const usize painted = rig.Count();
    CHECK(painted > before);
    session.Drag(RayAt(-150.0, 0.0), {});
    rig.Tick({});
    CHECK(!rig.editor.History().IsOpen() && session.IsPressed());
    rig.Tick(Control);
    CHECK(rig.Count() == painted);
    session.EndPress();
    CHECK(rig.editor.Undo() && rig.Count() == before);
}

// 필터가 식생을 받아도, 누른 동안 자기가 놓은 나무를 타고 오르지 않는다. 뗀 뒤에는 면이다.
TEST(FoliageEditor_BrushIgnoresItsOwnPlants) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench, false);
    rig.types.Add(TreeType, [](FoliageTypeStaticMesh& type) noexcept {
        CHECK(type.collisionProfileName.TryAssign(TreeProfile));
    });
    SoftObjectRef<FoliageType> tree(FoliageAllocator());
    REQUIRE(tree.TryAssign(asset_test::FixedId(TreeType), StringView()) &&
            rig.editor.AddToPalette(tree));
    rig.Load();
    FoliageToolValues values = rig.session->Values();
    values.filter.foliage = true;
    rig.session->SetValues(values);
    rig.session->SetTool(FoliageToolKind::Single);

    const auto height = [&]() noexcept {
        const Optional<FoliageSurfaceHit> hit = rig.session->FindBrush(RayAt(0.0, 0.0));
        CHECK(hit);
        return hit ? hit->position.z : -1.0;
    };
    REQUIRE(rig.session->Press(RayAt(0.0, 0.0), {}));
    CHECK(CountType(bench, TreeType) == 1 && bench.surface.rig.Settle());
    rig.Tick();
    CHECK(IsNear(height(), 0.0));
    rig.session->EndPress();
    CHECK(bench.surface.rig.Settle() && IsNear(height(), 20.0));
}

// 차례로 놓기는 놓은 때만 넘어간다. 규칙에 막히면 같은 타입에서 기다린다.
TEST(FoliageEditor_CycleAdvancesOnlyAfterPlacing) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.types.Add(TreeType, [](FoliageTypeStaticMesh&) noexcept {});
    SoftObjectRef<FoliageType> tree(FoliageAllocator());
    REQUIRE(tree.TryAssign(asset_test::FixedId(TreeType), StringView()) &&
            rig.editor.AddToPalette(tree));
    rig.Load();
    FoliageToolValues values = rig.session->Values();
    values.cyclesTypes = true;
    rig.session->SetValues(values);
    rig.session->SetTool(FoliageToolKind::Single);

    CHECK(rig.Click(-150.0, 0.0) && CountType(bench, GrassType) == 1);
    CHECK(CountType(bench, TreeType) == 0);
    CHECK(rig.Click(0.0, 0.0) && CountType(bench, TreeType) == 1);

    // 풀은 이 높이에 놓을 수 없다. 획을 시작할 때 고친 값을 다시 읽는다.
    rig.types.Edit(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        type.height = Interval<float>(500.0f, 600.0f);
    });
    CHECK(rig.Click(100.0, 0.0) && rig.Click(100.0, 100.0));
    CHECK(CountType(bench, GrassType) == 1 && CountType(bench, TreeType) == 1);
    rig.types.Edit(GrassType, &FillGrass);
    rig.types.Edit(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        type.height = Interval<float>(-600.0f, 600.0f);
    });
    CHECK(rig.Click(100.0, 0.0) && CountType(bench, GrassType) == 2);

    // 차례를 끄면 한 번에 모두 놓는다.
    values.cyclesTypes = false;
    rig.session->SetValues(values);
    CHECK(rig.Click(-100.0, -100.0));
    CHECK(CountType(bench, GrassType) == 3 && CountType(bench, TreeType) == 2);
}

// 값은 범위 안에 남고, 유한하지 않은 수는 기본값이 된다.
TEST(FoliageEditor_ToolValuesStayInRange) {
    FoliageToolValues values;
    values.brushSize = 1.0e9f;
    values.paintDensity = 3.0f;
    values.eraseDensity = -1.0f;
    const FoliageToolValues high = values.Clamped();
    CHECK(high.brushSize == FoliageToolValues::MaxBrushSize && high.paintDensity == 1.0f);
    CHECK(high.eraseDensity == 0.0f);
    values.brushSize = 0.0f;
    CHECK(values.Clamped().brushSize == FoliageToolValues::MinBrushSize);
    values.brushSize = platform::BitCast<float>(0x7fc00000u);
    values.paintDensity = platform::BitCast<float>(0x7f800000u);
    values.eraseDensity = platform::BitCast<float>(0x7fc00000u);
    CHECK(values.Clamped() == FoliageToolValues());
}

} // namespace rocks::test::foliage_tool_paint_tests_file
#endif
