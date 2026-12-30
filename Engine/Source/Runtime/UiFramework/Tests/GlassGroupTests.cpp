#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Effects/GlassGroup.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiFramework/Layout/AnchorCanvas.h>

// GlassGroup 요소 시험이다(Docs/Design/UiToolkit 43.7절 5 — LQ3c): 멤버가 그룹 공간 사각형·그룹
// 스타일·키로 기록되어 명령 하나로 합쳐지고, 그룹 스타일·배치가 바뀌면 멤버를 다시 기록하며,
// 회전한 멤버는 혼자 그리고, 안쪽 그룹 멤버는 바깥 그룹과 따로다. 화소는 UiDemo VerifyGlassGroup이
// 본다.

namespace rocks::ui {

namespace {

constexpr Vec2 GroupViewportSize{240, 80};
constexpr Vec4 FirstMemberRect{10, 20, 60, 30};
constexpr Vec4 SecondMemberRect{80, 20, 40, 30};
constexpr Vec4 MemberRadius{8, 8, 8, 8};
constexpr float GroupTestMergeDistance = 20;

CanvasSlot GlassSlotAt(Vec4 rect) noexcept {
    return {.anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = rect, .alignment = {0, 0}};
}

Box2<float> RectBox(Vec4 rect) noexcept {
    return {{rect.x, rect.y}, {rect.x + rect.z, rect.y + rect.w}};
}

GlassStyle GroupStyle() noexcept {
    GlassStyle style;
    style.mergeDistance = GroupTestMergeDistance;
    style.tint = {0.3f, 0.6f, 1.0f, 0.2f};
    return style;
}

// 앱 뿌리에 그룹(안에 캔버스와 멤버 둘)을 두고 그린 batch를 읽는 틀이다.
struct GroupBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<GlassGroup> group;
    SharedPtr<AnchorCanvas> canvas;
    SharedPtr<GlassSurface> first;
    SharedPtr<GlassSurface> second;
    DrawBatch batch{allocator};

    bool Setup() noexcept {
        auto madeGroup = SharedPtr<GlassGroup>::TryMake(allocator, allocator);
        auto madeCanvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeFirst = SharedPtr<GlassSurface>::TryMake(allocator, allocator);
        auto madeSecond = SharedPtr<GlassSurface>::TryMake(allocator, allocator);
        if (!madeGroup || !madeCanvas || !madeFirst || !madeSecond) {
            return false;
        }

        group = madeGroup.Value();
        canvas = madeCanvas.Value();
        first = madeFirst.Value();
        second = madeSecond.Value();
        if (!first->SetCornerRadius(MemberRadius) || !second->SetCornerRadius(MemberRadius) ||
            !canvas->TryAddSlot(first, GlassSlotAt(FirstMemberRect)) ||
            !canvas->TryAddSlot(second, GlassSlotAt(SecondMemberRect)) ||
            !group->TryAddChild(canvas) || !group->SetStyle(GroupStyle())) {
            return false;
        }

        app.SetRoot(group);
        return true;
    }

    bool Paint(Vec2 offset = {}) noexcept {
        app.BeginFrame();
        auto frame = app.UpdatePaintCache(
            Geometry::Root(GroupViewportSize, {1, 0, 0, 1, offset.x, offset.y}), 1);
        return frame && batch.Update(*frame.Value());
    }

    ~GroupBench() {
        app.Shutdown();
    }
};

} // namespace

// 두 멤버는 그룹 공간 사각형·그룹 스타일로 기록되어 명령 하나가 된다. 멤버의 명시 스타일은 그룹
// 안에서 쓰지 않는다.
TEST(UiFramework_GlassGroupMembersMergeWithGroupStyle) {
    GroupBench bench;
    REQUIRE(bench.Setup());
    GlassStyle own;
    own.blurStrength = 0;
    REQUIRE(bench.first->SetStyle(own));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 1);
    const GlassDraw& draw = bench.batch.Glass()[0];
    REQUIRE(draw.shapeCount == 2);
    CHECK(draw.style == GroupStyle());
    CHECK(draw.shapes[0].rect == RectBox(FirstMemberRect));
    CHECK(draw.shapes[1].rect == RectBox(SecondMemberRect));
    CHECK(draw.shapes[0].cornerRadius == MemberRadius);
    CHECK(bench.group->GroupKey() != NoGlassGroup);
}

// 그룹 스타일이 바뀌면 멤버를 다시 기록한다. 그룹이 창에서 움직여도 그룹 공간 사각형은 그대로다.
TEST(UiFramework_GlassGroupRepaintsMembersOnStyleAndMove) {
    GroupBench bench;
    REQUIRE(bench.Setup());
    REQUIRE(bench.Paint());
    GlassStyle warmer = GroupStyle();
    warmer.tint = {1.0f, 0.5f, 0.2f, 0.3f};
    REQUIRE(bench.group->SetStyle(warmer));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 1);
    CHECK(bench.batch.Glass()[0].style == warmer);

    REQUIRE(bench.Paint({30, 5}));
    REQUIRE(bench.batch.Glass().Size() == 1);
    CHECK(bench.batch.Glass()[0].shapes[1].rect == RectBox(SecondMemberRect));
    // 정점은 창으로 옮긴 그룹 공간 영역이다(합친 영역 최소 = (10, 20) - 20 / 4 - AA 여유 1).
    const uint32 vertex = bench.batch.Indices()[bench.batch.Commands()[0].firstIndex];
    CHECK(bench.batch.Vertices()[vertex].position == Vec2(34, 19));
}

// 그룹에 대해 회전한 멤버는 혼자 그린다(다른 멤버는 그룹 명령에 남는다).
TEST(UiFramework_GlassGroupRotatedMemberDrawsAlone) {
    GroupBench bench;
    REQUIRE(bench.Setup());
    REQUIRE(bench.second->SetRenderTransform({0, -1, 1, 0, 0, 0}, {0.5f, 0.5f}));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 2);
    CHECK(bench.batch.Glass()[0].shapeCount == 1 && bench.batch.Glass()[1].shapeCount == 1);
    CHECK(bench.batch.Glass()[0].style == GroupStyle());
}

// 안쪽 그룹의 멤버는 바깥 그룹과 합치지 않는다(가장 가까운 그룹이 멤버를 갖는다).
TEST(UiFramework_GlassGroupNestedGroupOwnsItsMembers) {
    GroupBench bench;
    REQUIRE(bench.Setup());
    auto inner = SharedPtr<GlassGroup>::TryMake(bench.allocator, bench.allocator);
    auto third = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(inner && third);
    REQUIRE(inner.Value()->TryAddChild(third.Value()));
    REQUIRE(inner.Value()->SetStyle(GroupStyle()));
    REQUIRE(bench.canvas->TryAddSlot(inner.Value(), GlassSlotAt({140, 20, 40, 30})));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 2);
    CHECK(bench.batch.Glass()[0].shapeCount == 2);
    CHECK(bench.batch.Glass()[1].shapeCount == 1);
    CHECK(inner.Value()->GroupKey() != bench.group->GroupKey());
}

// 테마 그룹은 활성 "Glass"를 따르고(등록부 없으면 기본값), 잘못된 스타일은 거부한다.
TEST(UiFramework_GlassGroupThemeAndInvalidStyle) {
    SystemAllocator allocator;
    GlassGroup group(allocator);
    CHECK(group.IsThemeStyle() && group.GetStyle() == GlassStyle{});
    GlassStyle bad;
    bad.mergeDistance = -1;
    CHECK(group.SetStyle(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(group.IsThemeStyle());
    REQUIRE(group.SetStyle(GroupStyle()));
    CHECK(!group.IsThemeStyle());
    group.UseThemeStyle();
    CHECK(group.IsThemeStyle());
}

namespace {

constexpr VectorImageKey GroupFieldKey = VectorImageKey::FromPath("Test/GroupStar");
constexpr SlotHandle GroupFieldPage{5, 1};

// 거리장을 한 페이지로 푸는 시험 대역이다.
class GroupFieldResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        return Result<ResolvedVectorImage>::Success({});
    }

    Result<ResolvedDistanceField> ResolveDistanceField(VectorImageKey key, uint32 width,
                                                       uint32 height,
                                                       uint32 spreadPixels) noexcept override {
        if (key != GroupFieldKey) {
            return Result<ResolvedDistanceField>::Failure(ErrorCode::NotFound);
        }

        ResolvedDistanceField field;
        field.resource = GroupFieldPage;
        field.width = width;
        field.height = height;
        field.spreadPixels = spreadPixels;
        return Result<ResolvedDistanceField>::Success(field);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

} // namespace

// 모양 이미지가 있는 멤버는 반경 0의 거리장 모양으로 기록되고 같은 그룹 명령에 든다. 반경 값은
// 남아 지우면 다시 둥근 사각형이다. 빈 키는 거부한다(43.8절 8).
TEST(UiFramework_GlassSurfaceShapeImageRecordsFieldShape) {
    GroupFieldResolver resolver;
    GroupBench bench;
    REQUIRE(bench.Setup());
    bench.app.SetVectorImageResolver(&resolver);
    CHECK(bench.first->SetShapeImage({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.first->SetShapeImage(GroupFieldKey));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 1);
    const GlassDraw& draw = bench.batch.Glass()[0];
    REQUIRE(draw.shapeCount == 2);
    CHECK(draw.fieldResource == GroupFieldPage);
    CHECK(draw.shapes[0].fieldImage == GroupFieldKey);
    CHECK(draw.shapes[0].cornerRadius == Vec4{});
    CHECK(draw.shapes[0].field.resource == GroupFieldPage);
    CHECK(draw.shapes[0].rect == RectBox(FirstMemberRect));
    CHECK(draw.shapes[1].fieldImage.IsNull() && draw.shapes[1].cornerRadius == MemberRadius);
    CHECK(bench.first->GetCornerRadius() == MemberRadius);

    bench.first->ClearShapeImage();
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 1);
    CHECK(bench.batch.Glass()[0].shapes[0].fieldImage.IsNull());
    CHECK(bench.batch.Glass()[0].shapes[0].cornerRadius == MemberRadius);
    CHECK(bench.batch.Glass()[0].fieldResource.IsNull());
}

// 셋을 합친 명령은 접기 둘만큼(2 · k/4) 넓히고 AA 여유 1을 더한다(43.10절 3·4). 정점 지역 상자
// 칸은 넓힌 모서리 위치와 넓히기 전 크기다.
TEST(UiFramework_GlassGroupThreeMembersGrowTwice) {
    GroupBench bench;
    REQUIRE(bench.Setup());
    auto third = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(third);
    REQUIRE(bench.canvas->TryAddSlot(third.Value(), GlassSlotAt({130, 20, 40, 30})));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 1);
    REQUIRE(bench.batch.Glass()[0].shapeCount == 3);
    const uint32 vertex = bench.batch.Indices()[bench.batch.Commands()[0].firstIndex];
    const DrawVertex& corner = bench.batch.Vertices()[vertex];
    // 합집합 (10, 20)-(170, 50)을 10 넓히고 1을 더한다.
    CHECK(corner.position == Vec2(-1, 9));
    CHECK(corner.color == LinearColor(-1, 9, 180, 50));
}

// 유리 판 안의 유리는 바깥 그룹에 합치지 않고 혼자 그린다(43.10절 6).
TEST(UiFramework_GlassSurfaceInsideSurfaceDrawsAlone) {
    GroupBench bench;
    REQUIRE(bench.Setup());
    auto inner = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(inner);
    REQUIRE(bench.first->TryAddChild(inner.Value()));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 2);
    CHECK(bench.batch.Glass()[0].shapeCount == 2);
    CHECK(bench.batch.Glass()[1].shapeCount == 1);
    CHECK(bench.batch.Glass()[1].style == GlassStyle{});
}

// 풀 수 없는 모양 이미지(모르는 키)는 그 멤버만 그리지 않고 창 그리기는 성공한다(43.10절 11).
TEST(UiFramework_GlassSurfaceUnknownShapeImageSkipsOnlyItself) {
    GroupFieldResolver resolver;
    GroupBench bench;
    REQUIRE(bench.Setup());
    bench.app.SetVectorImageResolver(&resolver);
    REQUIRE(bench.first->SetShapeImage(VectorImageKey::FromPath("Test/Missing")));
    REQUIRE(bench.Paint());
    REQUIRE(bench.batch.Glass().Size() == 1);
    REQUIRE(bench.batch.Glass()[0].shapeCount == 1);
    CHECK(bench.batch.Glass()[0].shapes[0].rect == RectBox(SecondMemberRect));
}

} // namespace rocks::ui
