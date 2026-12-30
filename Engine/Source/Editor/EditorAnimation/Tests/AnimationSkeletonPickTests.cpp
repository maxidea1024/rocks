#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewSkeletonTestBench.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <SkeletonView/SkeletonDraw.h>

// 애니메이션 viewport에서 본과 소켓 고르기와 F다(Docs/Design/AnimationGraph 23.8.2절). 답을 읽는
// 규칙은 메시 편집기의 시험(SkeletalMeshViewToolTests.cpp)이 함께 본다.
namespace animation_skeleton_pick_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_preview_skeleton_test_support;

namespace {

constexpr uint32 RootElement = SkeletonJointElement(0);
constexpr uint32 ArmElement = SkeletonJointElement(ArmBone);

// 출력 픽셀 둘을 모서리로 하는 사각형이다.
EditorViewportMarquee MarqueeAround(Vec2d pixel, int32 margin) noexcept {
    const IntVec2 at(static_cast<int32>(pixel.x), static_cast<int32>(pixel.y));
    return {.start = at - IntVec2(margin, margin), .end = at + IntVec2(margin, margin)};
}

} // namespace

// --- 클릭 ---

// 클릭은 하나만 고른다. Ctrl은 더하고 빼며, 빈 곳에서는 아무것도 하지 않는다.
TEST(EditorAnimation_SkeletonPickClicks) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying());
    const SkeletonItemRef root = bench.Bone("root");
    const SkeletonItemRef arm = bench.Bone("arm");
    REQUIRE(bench.Pick(ArmElement));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&arm, 1)));
    REQUIRE(bench.Pick(RootElement, true));
    const SkeletonItemRef both[] = {arm, root};
    CHECK(bench.Picked(both));
    REQUIRE(bench.Pick(ArmElement, true));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&root, 1)));
    REQUIRE(bench.Pick(0, true));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&root, 1)));
    REQUIRE(bench.Pick(0));
    CHECK(bench.Picked({}));
}

// 소켓은 지금 모델의 번호로 고른다.
TEST(EditorAnimation_SkeletonPickSockets) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.OpenPlaying());
    const SkeletonItemRef hat = bench.Ref(SkeletonItemKind::MeshSocket, "Hat");
    const uint32 item = bench.Skeleton().Model().Find(hat);
    REQUIRE(item != NoSkeletonItem);
    bench.Skeleton().SetSocketsShown(true);
    REQUIRE(bench.Pick(FirstSkeletonSocketElement + item));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&hat, 1)));
}

// 누른 뒤 소켓을 더하면 번호가 다른 것을 가리킬 수 있어 답을 버린다.
TEST(EditorAnimation_SkeletonPickDropsAnswersOfAnOldModel) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying());
    const SkeletonItemRef root = bench.Bone("root");
    REQUIRE(bench.Skeleton().Selection().SelectOne(root));
    REQUIRE(bench.Draw() && bench.ClickView());
    REQUIRE(bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.Settle());
    CHECK(bench.HasItem(SkeletonItemKind::MeshSocket, "Hat"));
    REQUIRE(bench.Answer(ArmElement));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&root, 1)));
    // 다음 클릭은 다시 고른다.
    REQUIRE(bench.Pick(ArmElement));
    CHECK(bench.Skeleton().Selection().IsSelected(bench.Bone("arm")));
}

// 답을 기다리는 동안 다른 메시로 바꾸면 없던 일이다.
TEST(EditorAnimation_SkeletonPickDropsAnswersOfAnOldMesh) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Draw() && bench.ClickView());
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle() && bench.LoadMesh() && bench.Draw());
    REQUIRE(bench.Answer(ArmElement));
    CHECK(bench.Picked({}));
}

// --- 사각형 ---

// 닿은 본을 고르고, 닿은 것이 없으면 그대로 둔다. 본을 그리지 않는 보기에서는 고르지 않는다.
TEST(EditorAnimation_SkeletonPickMarquee) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Draw());
    AnimationPreviewSkeleton& skeleton = bench.Skeleton();
    REQUIRE(skeleton.Pose().Transforms().Size() > ArmBone);
    const Vec2d tip = bench.PixelOf(skeleton.Pose().Transforms()[ArmBone].translation);
    skeleton.OnMarquee(MarqueeAround(tip, 4));
    // root에서 arm까지의 선도 사각형을 지난다.
    const SkeletonItemRef both[] = {bench.Bone("root"), bench.Bone("arm")};
    CHECK(bench.Picked(both));

    REQUIRE(tip.x > 40.0 && tip.y > 40.0);
    skeleton.OnMarquee(MarqueeAround(Vec2d(4.0, 4.0), 2));
    CHECK(bench.Picked(both));

    REQUIRE(skeleton.Selection().SelectOne(both[0]));
    skeleton.SetBoneDrawMode(BoneDrawMode::None);
    REQUIRE(bench.Settle() && bench.Draw());
    skeleton.OnMarquee(MarqueeAround(tip, 4));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(both, 1)));
}

// --- 보기 ---

// 멈춘 미리 보기도 고르면 다시 그린다.
TEST(EditorAnimation_SkeletonPickRedraws) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Run(AnimationPreviewCommand::PlayPause) && bench.Settle());
    const uint64 settled = bench.View().RedrawChanges();
    REQUIRE(bench.Skeleton().Selection().SelectOne(bench.Bone("arm")));
    CHECK(bench.View().RedrawChanges() > settled);
}

// 소켓 거르기는 viewport도 따른다.
TEST(EditorAnimation_SkeletonPickFollowsTheSocketFilter) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.OpenPlaying());
    bench.Skeleton().SetSocketsShown(true);
    REQUIRE(bench.Draw());
    const usize shown = bench.Lines();
    CHECK(shown > 0u);
    const uint64 items = bench.Skeleton().ItemsRevision();
    bench.Skeleton().SetSocketFilter(SkeletonSocketFilter::Skeleton);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() == 0u && bench.Skeleton().ItemsRevision() > items);
    bench.Skeleton().SetSocketFilter(SkeletonSocketFilter::Mesh);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() == shown);
}

// 고른 본을 화면의 가운데에 맞춘다. 고른 것이 없으면 캐릭터를 맞춘다.
TEST(EditorAnimation_SkeletonPickFrames) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Run(AnimationPreviewCommand::PlayPause) &&
            bench.Settle() && bench.Draw());
    // 장면의 첫 프레임이 메시에 맞춘 뒤라야 고른 것에 맞춘 카메라가 남는다.
    render::ViewDesc view;
    (void)bench.Shown().Viewport()->FillSceneView(view, {});
    REQUIRE(bench.Skeleton().Selection().SelectOne(bench.Bone("arm")));
    bench.Skeleton().FrameSelected();
    const auto isCentered = [&bench]() noexcept {
        const Vec2d pixel =
            bench.PixelOf(bench.Skeleton().Pose().Transforms()[ArmBone].translation);
        const IntVec2 size = bench.View().PixelSize();
        return math::Abs(pixel.x - size.x * 0.5) < 2.0 && math::Abs(pixel.y - size.y * 0.5) < 2.0;
    };
    CHECK(isCentered());
    const Vec3d framed = bench.View().Navigation().Camera().perspective.location;

    bench.Skeleton().Selection().Clear();
    bench.Skeleton().FrameSelected();
    REQUIRE(bench.Settle());
    // 캐릭터 전체는 장면의 다음 프레임에 맞춘다.
    (void)bench.Shown().Viewport()->FillSceneView(view, {});
    const Vec3d whole = bench.View().Navigation().Camera().perspective.location;
    CHECK(math::Abs(whole.x - framed.x) + math::Abs(whole.y - framed.y) +
              math::Abs(whole.z - framed.z) >
          1.0);
}

// 창을 놓은 뒤에는 고르기도 맞추기도 없다.
TEST(EditorAnimation_SkeletonPickAfterRelease) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying());
    AnimationPreviewSkeleton& skeleton = bench.Skeleton();
    REQUIRE(skeleton.Selection().SelectOne(bench.Bone("arm")));
    const SharedPtr<AnimationPreviewPanel> panel = bench.Preview().Panel();
    bench.CloseContent();
    CHECK(skeleton.Selection().Items().IsEmpty() && skeleton.Model().Items().IsEmpty());
    CHECK(skeleton.Status() == AnimationSkeletonStatus::NoMesh);
    skeleton.FrameSelected();
    skeleton.SetSocketFilter(SkeletonSocketFilter::All);
    CHECK(skeleton.SocketFilter() == SkeletonSocketFilter::Active && !skeleton.NeedsUpdate());
}

} // namespace animation_skeleton_pick_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
