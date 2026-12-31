#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Live/AnimationGraphPlaybackSlider.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewParameters.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewRows.h"
#include "../Private/Preview/AnimationPreviewSkeleton.h"
#include "AnimationGraphMenusTestBench.h"
#include "AnimationGraphTargetTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/ViewDesc.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Controls/Slider.h>

// 그래프 창의 Viewport와 툴바가 다른 캐릭터를 따라 하는 시험이다(Docs/Design/AnimationGraph 26.5,
// 26.6절): 모습, 꺼지는 조작, 파라미터의 값, 콤보의 줄, 옛 판의 알림, 멈춘 게임의 막대.
namespace animation_graph_follow_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Command = AnimationPreviewCommand;
using Kind = AnimationGraphLiveTargetKind;

namespace {

using FollowBench = GraphMenusBench<TargetBench>;

// 다른 메시로 갈아입은 캐릭터의 것이다.
constexpr uint64 OtherHeroMeshId = 0x9332;

// 캐릭터의 arm 자리다. 자세가 없으면 -1이다.
double ArmOf(const SkeletalMeshComponent& mesh) noexcept {
    const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
    return pose.Size() > ArmBone ? pose[ArmBone].translation.x : -1.0;
}

double HeroArm(FollowBench& bench, ObjectHandle hero) noexcept {
    double arm = -1.0;
    CHECK(bench.WithHero(hero, [&arm](SkeletalMeshComponent& mesh) noexcept {
        arm = ArmOf(mesh);
        return true;
    }));
    return arm;
}

double ShownArm(FollowBench& bench) noexcept {
    double arm = -1.0;
    CHECK(bench.WithShown([&arm](SkeletalMeshComponent& mesh) noexcept {
        arm = ArmOf(mesh);
        return true;
    }));
    return arm;
}

bool IsShown(FollowBench& bench) noexcept {
    return bench.WithShown([](SkeletalMeshComponent& mesh) noexcept { return mesh.IsVisible(); });
}

// 관련 에셋 줄에 넘기는 메시다(Docs/Design/AnimationBlend 10.11.7절).
AssetId RelatedMesh(FollowBench& bench) noexcept {
    return bench.Preview().Panel()->RelatedSubject().previewMesh;
}

} // namespace

// --- 모습 ---

TEST(EditorAnimation_GraphFollowShowsThePose) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    const ObjectHandle hero = bench.AddHero(0, "Hero", bench.inner);
    REQUIRE(!hero.IsNull() && bench.RunGames(2));
    const ObjectHandle own = bench.Shown().Character();
    const double stopped = bench.Arm();
    CHECK(bench.Shown().ShownCharacter() == own);
    const AssetId ownMesh = bench.Preview().Panel()->Meshes().Shown();
    CHECK(!ownMesh.IsNull() && RelatedMesh(bench) == ownMesh);

    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(10));
    REQUIRE(bench.Preview().IsFollowing() && !(bench.Shown().ShownCharacter() == own));
    // 메시를 로드할 때까지 아무것도 보이지 않는다.
    REQUIRE(bench.Step());
    CHECK(!IsShown(bench) &&
          !bench.With([](SkeletalMeshComponent& mesh) noexcept { return mesh.IsVisible(); }));
    REQUIRE(bench.LoadFollowed());
    CHECK(IsShown(bench) && IsNear(ShownArm(bench), HeroArm(bench, hero)));
    const double before = ShownArm(bench);
    REQUIRE(bench.RunGames(3) && bench.Step());
    CHECK(IsNear(ShownArm(bench), HeroArm(bench, hero)) && ShownArm(bench) > before);
    CHECK(RelatedMesh(bench) == FixedId(FollowBench::HeroMeshId));

    // 다른 메시로 바뀌면 그것을 로드할 때까지 감춘다.
    const auto other = bench.MakeLoadedMesh();
    SoftObjectRef<SkinnedAsset> mesh(bench.host.allocator);
    REQUIRE(other && mesh.TryAssign(FixedId(OtherHeroMeshId), {}));
    REQUIRE(bench.WithHero(hero, [&](SkeletalMeshComponent& changed) noexcept {
        return changed.SetSkinnedAsset(mesh) && changed.ApplyLoadedSkinnedMesh(mesh.asset, other);
    }));
    REQUIRE(bench.RunGames(1) && bench.Step());
    CHECK(!IsShown(bench) && bench.WithShown([](SkeletalMeshComponent& shown) noexcept {
        return shown.GetSkinnedAsset().asset == FixedId(OtherHeroMeshId);
    }));
    CHECK(RelatedMesh(bench) == FixedId(OtherHeroMeshId));
    REQUIRE(bench.LoadFollowed());
    CHECK(IsShown(bench) && IsNear(ShownArm(bench), HeroArm(bench, hero)));

    // 돌아오면 자기 캐릭터가 멈춘 데서 이어진다.
    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Step());
    CHECK(!bench.Preview().IsFollowing() && bench.Shown().ShownCharacter() == own &&
          IsShown(bench) && IsNear(bench.Arm(), stopped));
    CHECK(RelatedMesh(bench) == ownMesh);
    REQUIRE(bench.Run(Command::PlayPause));
    CHECK(IsNear(bench.Played(), PlayFrame));
}

// 받은 자세에는 대상이 그리는 LOD의 본만 있으므로 더 자세한 LOD는 그리지 않는다. 고른 LOD는 남는다.
TEST(EditorAnimation_GraphFollowLod) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    const ObjectHandle hero = bench.AddHero(0, "Hero", bench.inner);
    const auto forceHero = [&](int32 model) noexcept {
        return bench.WithHero(hero, [model](SkeletalMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(model).IsOk();
        });
    };
    const auto drawn = [&]() noexcept {
        int32 model = 0;
        CHECK(bench.WithShown([&model](SkeletalMeshComponent& mesh) noexcept {
            model = mesh.ForcedLodModel();
            return true;
        }));
        return model;
    };

    // 0은 자동, n + 1은 LOD n이다.
    REQUIRE(!hero.IsNull() && forceHero(2) && bench.Shown().SetLod(0) && bench.RunGames(1) &&
            bench.Choose("Hero / Body") && bench.RunGames(1) && bench.LoadFollowed());
    CHECK(drawn() == 2 && bench.Shown().Lod() == 0);
    REQUIRE(forceHero(1) && bench.RunGames(1) && bench.Step());
    CHECK(drawn() == 1);
    REQUIRE(bench.Shown().SetLod(1) && bench.Step());
    CHECK(drawn() == 2);

    // 대상의 메시에 그 LOD가 없어도 잊지 않는다.
    const auto single = bench.MakeLoadedMesh({}, 1);
    SoftObjectRef<SkinnedAsset> mesh(bench.host.allocator);
    REQUIRE(single && mesh.TryAssign(FixedId(OtherHeroMeshId), {}));
    REQUIRE(bench.WithHero(hero, [&](SkeletalMeshComponent& changed) noexcept {
        return changed.SetSkinnedAsset(mesh) && changed.ApplyLoadedSkinnedMesh(mesh.asset, single);
    }));
    REQUIRE(bench.RunGames(1) && bench.Step() &&
            bench.WithShown([&](SkeletalMeshComponent& shown) noexcept {
                return shown.ApplyLoadedSkinnedMesh(mesh.asset, single).IsOk();
            }) &&
            bench.Step() && bench.Step());
    CHECK(bench.Shown().LodCount() == 1 && bench.Shown().Lod() == 1);
    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Step());
    CHECK(bench.Shown().LodCount() == 2 && bench.Shown().Lod() == 1);
}

// 게임이 끝나면 보던 미리 보기로 돌아온다.
TEST(EditorAnimation_GraphFollowEndsWithTheGame) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.Choose("Hero / Body") && bench.RunGames(1) && bench.LoadFollowed());
    REQUIRE(bench.games.Stop() && bench.Frame() && bench.Step());
    CHECK(bench.Kind() == Kind::Preview && !bench.Preview().IsFollowing() && IsShown(bench));
    bench.Control().ChooseTarget(Kind::None);
    CHECK(!bench.Preview().IsFollowing());
}

// 뼈대도 따라 하는 캐릭터의 것이다. 그동안 메시의 본 크기는 고칠 수 없다.
TEST(EditorAnimation_GraphFollowDrawsItsSkeleton) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1));
    AnimationPreviewSkeleton& skeleton = *bench.Preview().Panel()->Skeleton();
    skeleton.SetBoneDrawMode(BoneDrawMode::All);
    SceneViewElements out(bench.screen.allocator);
    const auto draw = [&]() noexcept {
        out.Clear();
        return skeleton.DrawElements(render::ViewDesc{}, out).IsOk();
    };
    REQUIRE(draw());
    CHECK(skeleton.Pose().Key().HasValue());

    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(1) && bench.Step());
    CHECK(!skeleton.BoneSize().CanEdit());
    // 메시를 로드하기 전에는 보이는 캐릭터가 없다.
    REQUIRE(draw());
    CHECK(!skeleton.Pose().Key().HasValue());
    REQUIRE(bench.LoadFollowed() && draw());
    REQUIRE(skeleton.Pose().Transforms().Size() > ArmBone);
    CHECK(IsNear(skeleton.Pose().Transforms()[ArmBone].translation.x -
                     skeleton.Pose().Origin().translation.x,
                 ShownArm(bench)));

    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Step() && draw());
    CHECK(skeleton.Pose().Key().HasValue() && skeleton.BoneSize().CanEdit());
}

// --- 조작 ---

TEST(EditorAnimation_GraphFollowTurnsControlsOff) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.RegisterHost() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1));
    CHECK(bench.Preview().CanPlay() && bench.Preview().WhyStill().IsEmpty() &&
          bench.Preview().Panel()->CanChangeMesh());
    REQUIRE(bench.Choose("Hero / Body"));
    CHECK(!bench.Preview().CanPlay() && !bench.Preview().WhyStill().IsEmpty() &&
          !bench.Preview().Panel()->CanChangeMesh());
    CHECK(!bench.Run(Command::PlayPause));
    const SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* const mesh = ComboNamed(*bar, "Ant");
    REQUIRE(mesh != nullptr && mesh->canExecute.IsBound());
    CHECK(!mesh->canExecute.Execute());

    bench.Control().ChooseTarget(Kind::Preview);
    CHECK(bench.Preview().CanPlay() && mesh->canExecute.Execute() && bench.Run(Command::PlayPause));
}

// 파라미터의 칸은 꺼지고 대상의 값을 보인다. 이 창에서 준 값은 그대로 남는다.
TEST(EditorAnimation_GraphFollowShowsParameters) {
    using inspector_rows_test_support::Number;
    FollowBench bench;
    REQUIRE(bench.OpenPausedWithSpeed() && bench.games.Start());
    const ObjectHandle hero = bench.AddHero(0, "Hero", bench.inner);
    const Name heroSpeed = bench.meshes.Intern("Speed");
    REQUIRE(!hero.IsNull() && bench.WithHero(hero, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetAnimationParameter(heroSpeed, 0.25f).IsOk();
    }));
    REQUIRE(bench.Give("Speed", 0.5f) && bench.RunGames(1));

    const auto name = bench.assets.env.names.TryIntern("Speed");
    REQUIRE(name);
    AnimationGraphPreviewRows& rows = *bench.graphWindow->PreviewParameters()->Rows();
    const uint64 key = rows.ParameterKey(AnimationGraphPreviewValues::MainScope, name.Value(),
                                         AnimationValueType::Float);
    ui::PropertyGridItem item;
    REQUIRE(key != 0 && rows.Describe(key, item));
    CHECK(!item.readOnly && item.differsFromDefault && item.toolTipNote == nullptr);
    auto cell = rows.MakeValueElement(item, bench.screen.allocator);
    REQUIRE(cell);
    CHECK(Number(cell.Value().Get()) == Optional<double>(0.5));

    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(2));
    REQUIRE(rows.Describe(key, item));
    CHECK(item.readOnly && !item.differsFromDefault && item.toolTipNote != nullptr);
    cell = rows.MakeValueElement(item, bench.screen.allocator);
    REQUIRE(cell);
    CHECK(Number(cell.Value().Get()) == Optional<double>(0.25));
    rows.OnResetToDefault(key);
    CHECK(bench.HasGiven("Speed", 0.5f));

    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Frame() && rows.Describe(key, item));
    CHECK(!item.readOnly && bench.HasGiven("Speed", 0.5f));
}

// --- 콤보 ---

TEST(EditorAnimation_GraphDebugTargetMenu) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.RegisterHost() && bench.games.Start(2));
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() &&
            !bench.AddHero(1, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.OpenOuter());
    SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar && ComboNamed(*bar, "Preview") != nullptr);
    const ui::ToolBarBlock* combo = ComboNamed(*bar, "Preview");
    SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
    REQUIRE(menu);
    ui::MenuRow* const first = RowOf(menu, "Tryout 0 / Hero / Body");
    ui::MenuRow* const second = RowOf(menu, "Tryout 1 / Hero / Body");
    REQUIRE(first != nullptr && second != nullptr && RowOf(menu, "Outer / Upper") != nullptr);
    CHECK(RowOf(menu, "Preview")->IsChecked() && !first->IsChecked() && !second->IsChecked());
    second->Invoke();
    CHECK(second->IsChecked() && !first->IsChecked() && !RowOf(menu, "Preview")->IsChecked());
    CHECK(bench.Kind() == Kind::Tryout && bench.Control().Target().player == 1);
    REQUIRE(bench.RunGames(1));

    // 단추에는 고른 것의 이름이 있다. 게임을 볼 수 없으면 지금 대상과 안내만 있다.
    bar = bench.WindowBar();
    REQUIRE(bar);
    combo = ComboNamed(*bar, "Tryout 1 / Hero / Body");
    REQUIRE(combo != nullptr);
    bench.games.At(0).isBusy = true;
    menu = bench.MakeMenu(*combo->fill);
    REQUIRE(menu);
    ui::MenuRow* const busy = RowOf(menu, "The game is busy. Open this menu again.");
    ui::MenuRow* const now = RowOf(menu, "Tryout 1 / Hero / Body");
    REQUIRE(busy != nullptr && now != nullptr);
    CHECK(now->IsChecked() && RowOf(menu, "Tryout 0 / Hero / Body") == nullptr);
    busy->Invoke();
    CHECK(bench.Control().Target().player == 1);

    // 창을 놓은 뒤에 연 메뉴는 무동작이다.
    bench.CloseContent();
    now->Invoke();
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "Tryout 1 / Hero / Body") == nullptr);
}

// --- 옛 판 ---

TEST(EditorAnimation_GraphTargetOldVersion) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    const auto old = bench.MakeCompiled();
    REQUIRE(old);
    // 방금 만든 사본이라 아직 아무도 읽지 않는다.
    const_cast<AnimationGraphShared&>(*old).programHash = ContentHash{};
    const ObjectHandle hero = bench.AddHero(0, "Hero", old);
    REQUIRE(!hero.IsNull() && bench.RunGames(1));
    CHECK(bench.Canvas().NoticeBox() == nullptr);
    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(1));
    CHECK(bench.Control().IsTargetOlder() && bench.Canvas().NoticeBox() != nullptr &&
          !bench.IsRunning(bench.clip));

    // 다른 대상에는 없다.
    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Canvas().NoticeBox() == nullptr);

    // 새 판이 게임에 들어가면 저절로 맞는다.
    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(1) &&
            bench.Canvas().NoticeBox() != nullptr);
    REQUIRE(bench.WithHero(hero, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.ApplyLoadedAnimationGraph(old->asset, bench.inner).IsOk();
    }));
    REQUIRE(bench.RunGames(2));
    CHECK(bench.Canvas().NoticeBox() == nullptr && bench.IsRunning(bench.clip));
}

// --- 멈춘 게임 ---

TEST(EditorAnimation_GraphTargetPausedSlider) {
    FollowBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.Choose("Hero / Body") && bench.RunGames(1));
    CHECK(!bench.Control().IsTargetPaused());
    bench.games.At(0).isPaused = true;
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(bench.Control().IsTargetPaused());

    const SharedPtr<AnimationGraphPlaybackSlider> slider = bench.Slider(bench.clip);
    REQUIRE(slider && bench.ShowNode(bench.clip));
    const ui::Slider& bar = *slider->Bar();
    const float stopped = bar.GetValue();
    const ui::Geometry& area = bar.GetGeometry();
    const Vec2 at = area.render.Apply(Vec2(area.size.x * 0.75f, area.size.y * 0.5f));
    REQUIRE(bench.screen.Down(at));
    const float dragged = bar.GetValue();
    CHECK(dragged > 0.5f);
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(bar.GetValue() == dragged);
    REQUIRE(bench.screen.Up(at) && bench.Frame());
    CHECK(bar.GetValue() == stopped);

    // 게임이 다시 돌면 옮긴 자리다.
    bench.games.At(0).isPaused = false;
    REQUIRE(bench.RunGames(1));
    CHECK(!bench.Control().IsTargetPaused() &&
          math::Abs(bench.PositionOf(bench.clip) - dragged) <= 2.0 * PlayFrame);
}

} // namespace animation_graph_follow_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
