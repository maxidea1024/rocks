#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Watch/AnimationGraphPoseDrawing.h"
#include "../Private/Preview/AnimationPreviewPanel.h"
#include "../Private/Preview/AnimationPreviewSkeleton.h"
#include "AnimationGraphPoseWatchTestBench.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonWire.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 지켜보는 자세를 viewport에 그리기다(Docs/Design/AnimationGraph 28.6절).
namespace animation_graph_pose_drawing_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Kind = AnimationGraphLiveTargetKind;
using State = AnimationGraphPoseWatchState;

namespace {

// 부탁이 스스로 끝나는 평가의 수보다 길다.
constexpr int32 LongFrames = 90;
constexpr Vec2 MixSpot{-100, 300};
constexpr LinearColor Red{1.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor Green{0.0f, 1.0f, 0.0f, 1.0f};
constexpr uint32 RedLine = render::RenderSimpleColor(255, 0, 0);
constexpr uint32 GreenLine = render::RenderSimpleColor(0, 255, 0);

struct DrawingBench : PoseWatchBench {
    DrawingBench() noexcept : out(screen.allocator) {
    }

    AnimationPreviewSkeleton& Bones() const noexcept {
        return *graphWindow->Preview()->Panel()->Skeleton();
    }

    // 지켜보는 자세만 그린다.
    bool Draw() noexcept {
        Bones().SetBoneDrawMode(BoneDrawMode::None);
        out.Clear();
        return Bones().DrawElements(render::ViewDesc{}, out).IsOk();
    }

    Span<const render::RenderSimpleLine> Lines() const noexcept {
        return out.Lines(render::RenderDepthGroup::Foreground);
    }

    usize Count(uint32 color) const noexcept {
        usize count = 0;
        for (const render::RenderSimpleLine& line : Lines()) {
            count += line.color == color ? 1 : 0;
        }

        return count;
    }

    // node를 color로 지켜보고 자세를 얻는다.
    bool WatchIn(Guid node, LinearColor color) noexcept {
        if (!Toggle(node) || !Step()) {
            return false;
        }

        Watching().SetColor(node, color);
        return Frame();
    }

    SceneViewElements out;
};

// 본 둘인 메시의 선이다. 뿌리에는 뿔이 없다.
constexpr usize PoseLines = BoneSphereLines * 2 + BoneConeLines;

} // namespace

TEST(EditorAnimation_PoseDrawingShowsAWatch) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.Draw());
    CHECK(bench.Lines().IsEmpty());

    REQUIRE(bench.WatchIn(bench.clip, Red) && bench.Draw());
    REQUIRE(bench.Lines().Size() == PoseLines && bench.Count(RedLine) == PoseLines);
    // 고를 수 없다.
    for (const render::RenderSimpleLine& line : bench.Lines()) {
        CHECK(line.hitProxy == 0u);
    }

    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines().IsEmpty());
    bench.Watching().SetVisible(bench.clip, true);
    REQUIRE(bench.Draw() && bench.Lines().Size() == PoseLines);

    REQUIRE(bench.Toggle(bench.clip) && bench.Draw());
    CHECK(bench.Lines().IsEmpty());
}

// 옮기고 돌리고 키운 캐릭터의 자리에 그린다.
TEST(EditorAnimation_PoseDrawingFollowsTheCharacter) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.WatchIn(bench.clip, Red));
    const Transform place(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>),
                          Vec3d(50.0, 20.0, 0.0), Vec3d(2.0, 2.0, 2.0));
    REQUIRE(bench.With([&place](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetRelativeTransform(place).IsOk();
    }) && bench.Draw());
    REQUIRE(bench.Lines().Size() == PoseLines);
    const Transform3f& arm = bench.PoseOf(bench.clip)->component[ArmBone];
    const Vec3d expected = place.TransformPoint(arm.ToTransform().translation);
    // 팔 관절의 구는 뿌리의 구 다음이다. 모든 선이 관절에서 반지름 안에 있다. 캐릭터의 배율은 구의
    // 크기를 바꾸지 않는다.
    constexpr double Farthest = 1.01;
    for (usize index = BoneSphereLines; index < BoneSphereLines * 2; ++index) {
        CHECK((bench.Lines()[index].start - expected).Length() < Farthest);
    }
}

TEST(EditorAnimation_PoseDrawingSkipsIdleNodes) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.WatchIn(bench.clip, Red));
    const Guid idle = bench.AddClipNode(PoseWatchBench::SecondSpot);
    REQUIRE(idle != Guid{} && bench.Toggle(idle) && bench.Step() && bench.Draw());
    CHECK(bench.StateOf(idle) == State::NotEvaluated && bench.Lines().Size() == PoseLines);
}

// 뒤에 켠 것이 위에 있다. 선이 모자라면 뒤에 켠 것을 통째로 뺀다.
TEST(EditorAnimation_PoseDrawingKeepsTheOrder) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    const Guid second = bench.AddClipNode(PoseWatchBench::SecondSpot);
    const Guid mix = bench.Add("Blend Two Poses", MixSpot);
    REQUIRE(second != Guid{} && mix != Guid{} &&
            bench.Connect(mix, "Pose", bench.FindNode(AnimationOutputNodeKey), "Result") &&
            bench.Connect(bench.clip, "Pose", mix, "A") &&
            bench.Connect(second, "Pose", mix, "B") && bench.Play());
    REQUIRE(bench.WatchIn(mix, Red) && bench.WatchIn(bench.clip, Green) && bench.Draw());
    REQUIRE(bench.Lines().Size() == PoseLines * 2);
    CHECK(bench.Lines()[0].color == RedLine && bench.Lines()[PoseLines].color == GreenLine);

    AnimationGraphPoseDrawing& drawing = bench.graphWindow->PoseDrawing();
    const SkeletonPose& pose = bench.Bones().Pose();
    bench.out.Clear();
    REQUIRE(drawing.Draw(pose, PoseLines * 2 - 1, bench.out));
    CHECK(bench.Lines().Size() == PoseLines && bench.Count(GreenLine) == 0u);
    bench.out.Clear();
    REQUIRE(drawing.Draw(pose, PoseLines - 1, bench.out));
    CHECK(bench.Lines().IsEmpty());
}

// 멈춘 캐릭터는 색이나 보이기를 바꾼 프레임에만 다시 그린다.
TEST(EditorAnimation_PoseDrawingRedrawsChanges) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenPaused() && bench.WatchIn(bench.clip, Red));
    REQUIRE(bench.Step() && bench.Step() && bench.Step());
    const uint64 settled = bench.View().RedrawChanges();
    REQUIRE(bench.Run(LongFrames));
    CHECK(bench.View().RedrawChanges() == settled);

    bench.Watching().SetColor(bench.clip, Green);
    CHECK(bench.graphWindow->NeedsUpdate());
    REQUIRE(bench.Frame());
    CHECK(bench.View().RedrawChanges() > settled);
    REQUIRE(bench.Draw());
    CHECK(bench.Count(GreenLine) == PoseLines && bench.Count(RedLine) == 0u);

    const uint64 colored = bench.View().RedrawChanges();
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Frame());
    CHECK(bench.View().RedrawChanges() > colored);
}

// 볼 대상이 없거나 감춘 캐릭터면 그리지 않는다.
TEST(EditorAnimation_PoseDrawingNeedsTheCharacter) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.WatchIn(bench.clip, Red) && bench.Draw());
    REQUIRE(bench.Lines().Size() == PoseLines);
    REQUIRE(bench.With([](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetVisibility(false);
        return true;
    }) && bench.Draw());
    CHECK(bench.Lines().IsEmpty());
    REQUIRE(bench.With([](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetVisibility(true);
        return true;
    }) && bench.Draw() &&
            bench.Lines().Size() == PoseLines);

    bench.Control().ChooseTarget(Kind::None);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines().IsEmpty());
}

// 게임의 캐릭터를 따라 하는 동안에는 따라 하는 메시가 로드된 뒤에 그린다.
TEST(EditorAnimation_PoseDrawingOfAGame) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(2) &&
            bench.Choose("Hero / Body") && bench.Toggle(bench.clip) && bench.RunGames(2));
    REQUIRE(bench.StateOf(bench.clip) == State::Captured && bench.Draw());
    CHECK(bench.Lines().IsEmpty());
    REQUIRE(bench.LoadFollowed() && bench.Draw());
    CHECK(bench.Lines().Size() == PoseLines);
}

// 멈춘 게임은 새 자세를 내지 않는다. 숨겼다가 보이면 앞의 자세를 다시 그린다.
TEST(EditorAnimation_PoseDrawingOfAPausedGame) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(2) &&
            bench.Choose("Hero / Body") && bench.Toggle(bench.clip) && bench.RunGames(2) &&
            bench.LoadFollowed());
    REQUIRE(bench.Draw() && bench.Lines().Size() == PoseLines);
    // 게임을 진행하지 않는다.
    REQUIRE(bench.Step() && bench.Step());
    const uint64 settled = bench.View().RedrawChanges();
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Step() && bench.Draw());
    CHECK(bench.Lines().IsEmpty() && bench.View().RedrawChanges() > settled);
    const uint64 hidden = bench.View().RedrawChanges();
    bench.Watching().SetVisible(bench.clip, true);
    REQUIRE(bench.Step() && bench.Draw());
    CHECK(bench.Lines().Size() == PoseLines && bench.View().RedrawChanges() > hidden);
}

// 그리는 LOD가 쓰지 않는 본은 그리지 않는다.
TEST(EditorAnimation_PoseDrawingSkipsMissingBones) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.WatchIn(bench.clip, Red));
    // 마지막 LOD는 뿌리만 쓴다.
    REQUIRE(bench.meshes.AllowEveryLod());
    const auto loaded =
        bench.meshes.ReadWithLods(bench.host.allocator, 2, 0, FixedId(SkeletonId), true);
    REQUIRE(loaded);
    const_cast<SkinnedMeshShared&>(*loaded).meshMinLod = 0;
    REQUIRE(bench.With([&loaded](SkeletalMeshComponent& mesh) noexcept {
        return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, loaded).IsOk();
    }));
    REQUIRE(bench.Shown().SetLod(0) && bench.Step() && bench.Step() && bench.Draw());
    CHECK(bench.Lines().Size() == PoseLines);
    REQUIRE(bench.Shown().SetLod(1) && bench.Step() && bench.Step() && bench.Draw());
    CHECK(bench.Lines().Size() == BoneSphereLines);
}

// 앞 메시의 자세를 다른 메시에 얹지 않는다.
TEST(EditorAnimation_PoseDrawingWaitsForTheNewMesh) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.WatchIn(bench.clip, Red) && bench.Draw());
    REQUIRE(bench.Lines().Size() == PoseLines);
    // 에셋의 메시를 바꿔도 보던 메시가 남으므로 미리 보기에서 고른다.
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Frame() && bench.Draw());
    CHECK(bench.Lines().IsEmpty());
    REQUIRE(bench.Step() && bench.LoadMesh() && bench.Step() && bench.Step() && bench.Draw());
    CHECK(bench.Lines().Size() == PoseLines);
}

// 창을 닫은 뒤에는 그릴 것이 남지 않는다.
TEST(EditorAnimation_PoseDrawingStops) {
    DrawingBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.WatchIn(bench.clip, Red));
    const SharedPtr<AnimationGraphPreview> preview = bench.graphWindow->Preview();
    bench.graphWindow->Release();
    CHECK(preview->Panel()->Skeleton() == nullptr);
    CHECK(!bench.graphWindow->NeedsUpdate());
}

} // namespace animation_graph_pose_drawing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
