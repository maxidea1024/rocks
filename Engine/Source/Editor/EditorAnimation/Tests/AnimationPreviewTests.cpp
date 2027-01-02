#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../Runtime/WorldIntegration/Tests/SkinnedMeshTestSupport.h"
#include "../../EditorViewport/Tests/PreviewTestConfig.h"
#include "../../EditorViewport/Tests/PreviewTestHost.h"
#include "../../GraphView/Tests/GraphViewTestLogs.h"
#include "../Private/Preview/AnimationPreview.h"
#include "../Private/Preview/AnimationPreviewClock.h"

#include <Animation/RootMotionMode.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Object/SoftObjectRef.h>
#include <RenderData/ViewDesc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 애니메이션 편집기의 캐릭터 미리 보기다(Docs/Design/AnimationGraph 23.5절): 재생과 멈춤, 프레임의
// 순서, 바닥, 다시 그리는 때, 수명.
namespace animation_preview_tests_file {

using namespace rocks;
using editor::AnimationPreview;
using editor::AnimationPreviewClock;
using editor::AnimationPreviewRootMotion;
using editor_viewport_test::PreviewConfig;
using editor_viewport_test::PreviewHost;
namespace mesh_fixture = rocks::test::skinned_mesh_component_tests_file;

namespace {

constexpr double Frame = 1.0 / 32.0;
constexpr double Step = AnimationPreviewClock::StepSeconds;
constexpr uint32 LodCount = 2;
constexpr usize ArmBone = 1;
// 시험 클립의 arm은 10에서 1초에 30을 가고, root는 +X로 1초에 RootSpeed를 간다(cm).
constexpr double ArmStart = 10.0;
constexpr double ArmSpeed = 30.0;
constexpr double RootSpeed = 60.0;
constexpr Vec2 ViewSize{320, 240};

bool Near(double value, double expected) noexcept {
    constexpr double Tolerance = 1.0e-2;
    return math::Abs(value - expected) <= Tolerance;
}

struct PreviewBench {
    explicit PreviewBench(RootMotionMode moving = RootMotionMode::Everything) noexcept
        : config(host.allocator, host.types), assets(host), app(host.allocator),
          preview(host.allocator) {
        ready = host.registered && config.ready && assets.ready && Build(moving) && HasCharacter();
    }

    ~PreviewBench() noexcept {
        preview.Release();
        app.SetRoot({});
    }

    // 창의 Viewport 탭처럼 화면에 단다. Realtime이고 메시는 없다.
    bool Build(RootMotionMode moving) noexcept {
        auto overlay = SharedPtr<ui::Overlay>::TryMake(host.allocator, host.allocator);
        auto shaper =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(host.allocator, host.allocator);
        if (!overlay || !shaper) {
            return false;
        }

        editor::AssetEditorArgs args;
        args.details.shaper = SharedPtr<ui::TextShaper>(shaper.Value());
        args.preview.worlds = &host;
        if (!preview.Build(args, "Preview", nullptr, moving)) {
            return false;
        }

        root = overlay.Value();
        app.SetRoot(root);
        // 처음 값은 원격 접속이면 꺼짐이다.
        View().SetRealtime(true);
        return Show(true);
    }

    bool HasCharacter() noexcept {
        return preview.HasScene() && !preview.Character().IsNull();
    }

    // 탭을 앞으로 꺼내거나 가린다.
    bool Show(bool isShown) noexcept {
        if (isShown) {
            return root->TryAddChild(preview.Viewport()) && Paint();
        }

        return root->RemoveChild(*preview.Viewport()) && Paint();
    }

    bool Paint() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(ViewSize, {}), 1));
    }

    editor::EditorViewportView& View() noexcept {
        return preview.Viewport()->View();
    }

    World& GetWorld() noexcept {
        return preview.Scene()->GetWorld();
    }

    void Run(double seconds = Frame) noexcept {
        for (editor::PreviewWorldFrameClient* const client : host.clients) {
            client->UpdateFrame(seconds);
        }
    }

    template <class Body>
    bool With(Body&& body) noexcept {
        bool passed = false;
        const auto entered = GetWorld().With<SkeletalMeshComponent>(
            preview.Character(),
            [&](SkeletalMeshComponent& mesh) noexcept { passed = body(mesh); });
        return entered && passed;
    }

    // 메시가 로드된 것과 같다. offset은 경계를 아래로 옮기는 거리(cm)다.
    bool Load(double offset = 0.0) noexcept {
        const auto shared =
            assets.ReadWithLods(host.allocator, LodCount, 0, mesh_fixture::SkeletonAsset);
        if (!shared) {
            return false;
        }

        // 방금 만든 사본이라 아직 아무도 읽지 않는다. 시험 메시의 최소 LOD는 1이다.
        SkinnedMeshShared& data = const_cast<SkinnedMeshShared&>(*shared);
        data.meshMinLod = 0;
        data.bounds.origin.z -= offset;
        bottom = shared->bounds.origin.z - shared->bounds.boxExtent.z;
        return With([&](SkeletalMeshComponent& mesh) noexcept {
            return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, shared).IsOk();
        });
    }

    // 화면에 보이는 캐릭터의 메시가 로드된 것과 같다. 재생하는 캐릭터와 다를 때만 쓴다.
    bool LoadShown() noexcept {
        const auto shared =
            assets.ReadWithLods(host.allocator, LodCount, 0, mesh_fixture::SkeletonAsset);
        bool isLoaded = false;
        const auto entered = GetWorld().With<SkeletalMeshComponent>(
            preview.ShownCharacter(), [&](SkeletalMeshComponent& mesh) noexcept {
                isLoaded = shared &&
                           mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, shared).IsOk();
            });
        return entered && isLoaded;
    }

    // 화면에 보이는 캐릭터의 본 자리다.
    Vec3 ShownBone(usize bone) noexcept {
        Vec3 at(-1.0f, -1.0f, -1.0f);
        (void)GetWorld().With<SkeletalMeshComponent>(
            preview.ShownCharacter(), [&](SkeletalMeshComponent& mesh) noexcept {
                const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
                at = pose.Size() > bone ? pose[bone].translation : at;
            });
        return at;
    }

    bool ShowHero() noexcept {
        return preview.ShowMesh(mesh_fixture::HeroAsset) && Load();
    }

    // root도 움직이는 1초짜리 클립을 반복 재생한다.
    bool PlayWalk() noexcept {
        const auto clip =
            mesh_fixture::MakeAnimatedClip(host.allocator, assets.skeleton, assets.Intern("m0"));
        SoftObjectRef<AnimationAsset> reference(host.allocator);
        if (!clip || !reference.TryAssign(mesh_fixture::ClipAsset, {})) {
            return false;
        }

        AnimationClipShared& data = const_cast<AnimationClipShared&>(*clip);
        data.rootMotion.enable = true;
        Array<Vec3>& keys = data.playback.tracks[0].translation;
        keys.Clear();
        const uint32 last = data.playback.sampleCount - 1;
        for (uint32 key = 0; key <= last; ++key) {
            const double moved = RootSpeed * key / last;
            if (!keys.TryPushBack(Vec3(static_cast<float>(moved), 0.0f, 0.0f))) {
                return false;
            }
        }

        return With([&](SkeletalMeshComponent& mesh) noexcept {
            return mesh.PlayAnimation(reference, true) &&
                   mesh.ApplyLoadedClip(mesh_fixture::ClipAsset, clip);
        });
    }

    // 그래프 창처럼 시계로 진행한다.
    void DriveByClock() noexcept {
        preview.SetDrive(AnimationPreview::Drive::CreateLambda(
            [this](SkeletalMeshComponent& mesh, double seconds) noexcept {
                ++drives;
                return mesh.AdvanceInEditor(clock.Take(seconds, View().IsRealtime()));
            }));
    }

    // 프레임마다 캐릭터를 move만큼 옮긴다.
    void DriveBy(Vec3d move) noexcept {
        step = move;
        preview.SetDrive(AnimationPreview::Drive::CreateLambda(
            [this](SkeletalMeshComponent& mesh, double) noexcept {
                ++drives;
                return mesh.SetWorldLocationAndRotation(mesh.WorldLocation() + step,
                                                        mesh.WorldQuaternion());
            }));
    }

    double Arm() noexcept {
        double arm = -1.0;
        (void)With([&](SkeletalMeshComponent& mesh) noexcept {
            const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
            arm = pose.Size() > ArmBone ? pose[ArmBone].translation.x : arm;
            return true;
        });
        return arm;
    }

    Vec3d Location() noexcept {
        Vec3d location;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            location = mesh.WorldLocation();
            return true;
        }));
        return location;
    }

    bool IsAt(double x, double y, double z = 0.0) noexcept {
        const Vec3d at = Location();
        return Near(at.x, x) && Near(at.y, y) && Near(at.z, z);
    }

    bool Place(const Vec3d& at, const Quatd& rotation = Quatd::Identity()) noexcept {
        return With([&](SkeletalMeshComponent& mesh) noexcept {
            return mesh.SetWorldLocationAndRotation(at, rotation).IsOk();
        });
    }

    // 재생을 시작한 뒤 seconds가 지난 모습인지다.
    bool IsWalkAt(double seconds) noexcept {
        return Near(Arm(), ArmStart + ArmSpeed * seconds) && IsAt(RootSpeed * seconds, 0.0);
    }

    // 프레임 하나가 화면을 다시 그리게 하는지다.
    bool Redraws(double seconds = Frame) noexcept {
        const uint64 before = View().RedrawChanges();
        Run(seconds);
        return View().RedrawChanges() != before;
    }

    // 장면 프레임이 view를 채울 때처럼 카메라를 맞춘다.
    bool TakesFrame() noexcept {
        render::ViewDesc view;
        (void)preview.Viewport()->FillSceneView(view, {});
        return !preview.Viewport()->IsFramePending();
    }

    bool IsFloorUnderMesh() noexcept {
        constexpr double Gap = 0.1;
        return Near(preview.Scene()->FloorTop(), bottom - Gap);
    }

    PreviewHost host;
    PreviewConfig config;
    mesh_fixture::SkinnedAssets assets;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    AnimationPreviewClock clock;
    AnimationPreview preview;
    Vec3d step{};
    // 로드한 메시의 경계 아래쪽이다.
    double bottom = 0.0;
    uint32 drives = 0;
    bool ready = false;
};

} // namespace

TEST(EditorAnimation_PreviewPlaysPausesAndSteps) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.PlayWalk());
    bench.DriveByClock();
    bench.Run();
    CHECK(bench.IsWalkAt(0.0));

    bench.clock.SetPlaying(true);
    bench.Run();
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 2.0));

    bench.clock.SetPlaying(false);
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 2.0));

    bench.clock.Step();
    bench.clock.Step();
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 2.0 + Step * 2.0));

    // Ignore면 제자리에서 재생하고 원점으로 돌아간다.
    REQUIRE(bench.preview.SetRootMotion(AnimationPreviewRootMotion::Ignore));
    CHECK(bench.IsAt(0.0, 0.0));
    bench.clock.Step();
    bench.Run();
    CHECK(bench.IsAt(0.0, 0.0) &&
          Near(bench.Arm(), ArmStart + ArmSpeed * (Frame * 2.0 + Step * 3.0)));
    CHECK(bench.preview.Failure() == ErrorCode::None);
}

// 장면이 먼저 World의 프레임을 올리고, LOD, 진행, 바닥, 읽기의 차례다.
TEST(EditorAnimation_PreviewFrameOrder) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.preview.SetLod(1));
    const double radius = bench.preview.Scene()->FloorRadius();
    uint64 frame = bench.GetWorld().LastStep().frameIndex;
    int32 order = 0;
    bench.preview.SetDrive(AnimationPreview::Drive::CreateLambda([&](SkeletalMeshComponent& mesh,
                                                                     double seconds) noexcept {
        CHECK(++order == 1 && seconds == Frame);
        CHECK(bench.GetWorld().LastStep().frameIndex == frame + 1);
        CHECK(mesh.ForcedLodModel() == 2);
        return mesh.SetWorldLocationAndRotation(Vec3d(radius + 10.0, 0.0, 0.0), Quatd::Identity());
    }));
    bench.preview.SetAfterDrive(
        AnimationPreview::AfterDrive::CreateLambda([&](SkeletalMeshComponent& mesh) noexcept {
            CHECK(++order == 2 && Near(mesh.WorldLocation().x, 10.0 - radius));
        }));
    bench.Run();
    CHECK(order == 2);
    bench.preview.SetDrive({});
    bench.preview.SetAfterDrive({});
}

// 진행하는 쪽이 없어도 메시와 LOD는 보인다.
TEST(EditorAnimation_PreviewWithoutDrive) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero());
    const auto drawsLod = [&](int32 lod) noexcept {
        return bench.With([&](SkeletalMeshComponent& mesh) noexcept {
            return mesh.HasSkinningFrame() && mesh.SkinningLod() == lod;
        });
    };
    bench.Run();
    CHECK(bench.preview.Mesh().isLoaded && Near(bench.Arm(), ArmStart));
    REQUIRE(bench.preview.SetLod(0));
    bench.Run();
    CHECK(drawsLod(0));
    REQUIRE(bench.preview.SetLod(1));
    bench.Run();
    CHECK(drawsLod(1));

    CHECK(bench.preview.SetLod(AnimationPreview::AutoLod - 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.preview.Lod() == 1);
}

// 멈춰 있어도 늦게 로드한 메시와 자동 LOD가 보인다.
TEST(EditorAnimation_PreviewFollowsWhilePaused) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.preview.ShowMesh(mesh_fixture::HeroAsset));
    bench.DriveByClock();
    bench.Run();
    CHECK(bench.drives == 1 && !bench.preview.Mesh().isLoaded);
    REQUIRE(bench.Load());
    bench.Run();
    CHECK(bench.preview.Mesh().isLoaded && Near(bench.Arm(), ArmStart));
    CHECK(bench.IsFloorUnderMesh());

    for (const int32 lod : {1, 0}) {
        REQUIRE(bench.With([&](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetDesiredLodFromRender(lod);
            return true;
        }));
        bench.Run();
        CHECK(bench.preview.Mesh().lod == lod);
    }
}

// 고친 자세는 재생한 프레임에 바로 보이고, 재생하는 캐릭터의 자세는 그대로다.
TEST(EditorAnimation_PreviewShowsTheEditedPose) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.PlayWalk());
    bench.DriveByClock();
    bench.clock.SetPlaying(true);
    int32 edits = 0;
    ErrorCode problem = ErrorCode::None;
    REQUIRE(bench.preview.SetPoseEdit(AnimationPreview::PoseEdit::CreateLambda(
        [&](const SkeletalMeshComponent&, Span<Transform3f> local) noexcept {
            ++edits;
            local[ArmBone].translation.z += 5.0f;
            return problem == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(problem);
        })));
    CHECK(bench.preview.IsEditingPose());
    CHECK(bench.preview.ShownCharacter() != bench.preview.Character());
    CHECK(bench.preview.SetFollowing(true).Error() == ErrorCode::Unsupported);

    // 보일 캐릭터는 첫 프레임에 메시를 받는다.
    bench.Run(0.0);
    CHECK(edits == 1);
    REQUIRE(bench.LoadShown());
    bench.Run();
    CHECK(edits == 2 && bench.preview.Mesh().isLoaded && bench.IsWalkAt(Frame));
    Vec3 played(-1.0f, -1.0f, -1.0f);
    REQUIRE(bench.With([&](SkeletalMeshComponent& mesh) noexcept {
        played = mesh.ComponentSpaceTransforms()[ArmBone].translation;
        return !mesh.IsVisible();
    }));
    const Vec3 shown = bench.ShownBone(ArmBone);
    CHECK(Near(shown.x, played.x) && Near(shown.y, played.y));
    CHECK(Near(shown.z, played.z + 5.0f));

    // 보이는 캐릭터도 root motion을 따른다.
    Vec3d place(-1.0, -1.0, -1.0);
    REQUIRE(bench.GetWorld().With<SkeletalMeshComponent>(
        bench.preview.ShownCharacter(),
        [&](SkeletalMeshComponent& mesh) noexcept { place = mesh.WorldLocation(); }));
    CHECK(Near(place.x, RootSpeed * Frame));

    // 고치지 못하면 재생한 자세를 보이고 까닭을 알린다.
    problem = ErrorCode::NotFound;
    bench.Run(0.0);
    CHECK(bench.preview.Failure() == ErrorCode::NotFound);
    CHECK(Near(bench.ShownBone(ArmBone).z, played.z));

    // 그만두면 재생하던 캐릭터를 이어서 보인다.
    REQUIRE(bench.preview.SetPoseEdit({}));
    CHECK(!bench.preview.IsEditingPose());
    CHECK(bench.preview.ShownCharacter() == bench.preview.Character());
    bench.Run();
    CHECK(bench.preview.Failure() == ErrorCode::None && bench.IsWalkAt(2.0 * Frame));
    CHECK(bench.With([](SkeletalMeshComponent& mesh) noexcept { return mesh.IsVisible(); }));
}

// 낮은 LOD를 골라도 고칠 자세에는 모든 본이 있다.
TEST(EditorAnimation_PreviewEditsTheFullPoseOfALowLod) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.PlayWalk());
    bench.DriveByClock();
    REQUIRE(bench.preview.SetPoseEdit(AnimationPreview::PoseEdit::CreateLambda(
        [](const SkeletalMeshComponent&, Span<Transform3f>) noexcept {
            return Result<void>::Success();
        })));
    REQUIRE(bench.preview.SetLod(1));
    bench.Run();
    REQUIRE(bench.LoadShown());
    bench.Run();
    CHECK(bench.preview.Mesh().lod == 1);
    CHECK(bench.With([](SkeletalMeshComponent& mesh) noexcept { return mesh.RenderLod() == 0; }));
}

// 카메라는 첫 메시에만 맞추고, 바닥은 메시마다 맞춘다. 자리는 남는다.
TEST(EditorAnimation_PreviewKeepsTheCameraForTheNextMesh) {
    PreviewBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.TakesFrame());
    REQUIRE(bench.ShowHero());
    bench.Run();
    CHECK(bench.TakesFrame() && bench.IsFloorUnderMesh());

    constexpr double Lower = 50.0;
    REQUIRE(bench.Place(Vec3d(30.0, 0.0, 0.0)));
    const ObjectHandle character = bench.preview.Character();
    REQUIRE(bench.preview.ShowMesh(mesh_fixture::VillainAsset) && bench.Load(Lower));
    bench.Run();
    CHECK(!bench.preview.Viewport()->IsFramePending() && bench.IsFloorUnderMesh());
    CHECK(bench.preview.Character() == character && bench.IsAt(30.0, 0.0));

    // 움직인 뒤 F로 맞춰도 바닥은 원점의 기준 자세를 따른다.
    const double radius = bench.preview.Scene()->FloorRadius();
    REQUIRE(bench.Place(Vec3d(radius * 0.5, 0.0, 0.0)));
    bench.preview.Viewport()->RequestFrame();
    CHECK(bench.TakesFrame() && bench.preview.Scene()->FloorRadius() == radius);
}

TEST(EditorAnimation_PreviewWalksOnTheFloor) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero());
    bench.Run();
    const double radius = bench.preview.Scene()->FloorRadius();
    const double edge = radius - 5.0;
    const double back = 5.0 - radius;
    struct Walk {
        Vec3d from;
        Vec3d move;
        Vec3d to;
    };

    // 3:4:5인 대각선이다.
    const Walk walks[] = {
        {Vec3d(edge, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0), Vec3d(back, 0.0, 0.0)},
        {Vec3d(-edge, 0.0, 0.0), Vec3d(-10.0, 0.0, 0.0), Vec3d(-back, 0.0, 0.0)},
        {Vec3d(0.0, edge, 0.0), Vec3d(0.0, 10.0, 0.0), Vec3d(0.0, back, 0.0)},
        {Vec3d(0.0, -edge, 0.0), Vec3d(0.0, -10.0, 0.0), Vec3d(0.0, -back, 0.0)},
        {Vec3d(edge * 0.6, edge * 0.8, 0.0), Vec3d(6.0, 8.0, 0.0),
         Vec3d(back * 0.6, back * 0.8, 0.0)},
        {Vec3d::Zero(), Vec3d(radius * 5.0 + 5.0, 0.0, 0.0), Vec3d(back, 0.0, 0.0)},
        {Vec3d::Zero(), Vec3d(10.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0)},
    };
    for (const Walk& walk : walks) {
        REQUIRE(bench.Place(walk.from));
        bench.DriveBy(walk.move);
        bench.Run();
        CHECK(bench.IsAt(walk.to.x, walk.to.y));
    }

    // Loop and Reset도 바닥에서는 Loop와 같다. 언제 돌아갈지는 재생하는 쪽이 정한다.
    REQUIRE(bench.preview.SetRootMotion(AnimationPreviewRootMotion::LoopAndReset));
    CHECK(bench.IsAt(walks[6].to.x, walks[6].to.y));
    REQUIRE(bench.Place(walks[0].from));
    bench.DriveBy(walks[0].move);
    bench.Run();
    CHECK(bench.IsAt(walks[0].to.x, walks[0].to.y));

    // 회전과 높이는 그대로다.
    const Quatd turned(0.0, 0.0, 1.0, 0.0);
    REQUIRE(bench.Place(Vec3d(edge, 0.0, 20.0), turned));
    bench.DriveBy(Vec3d(10.0, 0.0, 3.0));
    bench.Run();
    CHECK(bench.IsAt(back, 0.0, 23.0));
    CHECK(bench.With([&](SkeletalMeshComponent& mesh) noexcept {
        return math::Abs(mesh.WorldQuaternion().z) > 0.999;
    }));

    REQUIRE(bench.preview.ResetCharacter());
    CHECK(bench.IsAt(0.0, 0.0));
    CHECK(bench.With([](SkeletalMeshComponent& mesh) noexcept {
        return mesh.WorldQuaternion() == Quatd::Identity();
    }));
}

// 자리를 계산하는 재생은 바닥 밖의 자리를 접어서 놓는다. 한 프레임의 바닥 처리가 그것을 다시 옮기지
// 않는다.
TEST(EditorAnimation_PreviewPlacesTheCharacter) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero());
    const double radius = bench.preview.Scene()->FloorRadius();
    const Quatd turned(0.0, 0.0, 1.0, 0.0);
    Vec3d moved(10.0, 20.0, 5.0);
    bench.preview.SetDrive(
        AnimationPreview::Drive::CreateLambda([&](SkeletalMeshComponent& mesh, double) noexcept {
            return bench.preview.PlaceCharacter(mesh, Transform(turned, moved, Vec3d::One()), true);
        }));
    bench.Run();
    CHECK(bench.IsAt(10.0, 20.0, 5.0));
    moved = Vec3d(radius * 3.0, 0.0, 5.0) - Vec3d(5.0, 0.0, 0.0);
    bench.Run();
    CHECK(bench.IsAt(radius - 5.0, 0.0, 5.0));
    moved = moved + Vec3d(10.0, 0.0, 0.0);
    bench.Run();
    CHECK(bench.IsAt(5.0 - radius, 0.0, 5.0));
    CHECK(bench.With([&](SkeletalMeshComponent& mesh) noexcept {
        return math::Abs(mesh.WorldQuaternion().z) > 0.999;
    }));
    bench.preview.SetDrive({});
}

// 움직이는 방식은 지을 때 정한다. 화면에 보이지 않는 슬롯의 움직임도 쓰는 창이 있다.
TEST(EditorAnimation_PreviewMovesTheWayItWasBuilt) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero());
    const auto mode = [](PreviewBench& of) noexcept {
        RootMotionMode found = RootMotionMode::None;
        CHECK(of.With([&](SkeletalMeshComponent& mesh) noexcept {
            found = mesh.RootMotionMode();
            return true;
        }));
        return found;
    };
    CHECK(mode(bench) == RootMotionMode::Everything);

    PreviewBench only(RootMotionMode::AnimationCompositionsOnly);
    REQUIRE(only.ready && only.ShowHero());
    CHECK(mode(only) == RootMotionMode::AnimationCompositionsOnly);
    REQUIRE(only.preview.SetRootMotion(AnimationPreviewRootMotion::Ignore));
    CHECK(mode(only) == RootMotionMode::Discard);
    REQUIRE(only.preview.SetRootMotion(AnimationPreviewRootMotion::Loop));
    CHECK(mode(only) == RootMotionMode::AnimationCompositionsOnly);
}

// 다른 창이 보는 동안에는 가려지거나 다른 캐릭터를 따라 해도 진행한다. 부른 다음 프레임만이다.
TEST(EditorAnimation_PreviewKeepsPlayingForOthers) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.PlayWalk());
    bench.DriveByClock();
    bench.clock.SetPlaying(true);
    bench.Run();
    REQUIRE(bench.IsWalkAt(Frame) && bench.Show(false));
    bench.Run();
    CHECK(bench.IsWalkAt(Frame));
    bench.preview.KeepPlaying();
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 2.0));
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 2.0));

    REQUIRE(bench.Show(true) && bench.preview.SetFollowing(true));
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 2.0));
    bench.preview.KeepPlaying();
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 3.0));
    // 보이는 것은 따라 하는 캐릭터다.
    CHECK(bench.With([](SkeletalMeshComponent& mesh) noexcept { return !mesh.IsVisible(); }));
    REQUIRE(bench.preview.SetFollowing(false));
    bench.Run();
    CHECK(bench.IsWalkAt(Frame * 4.0) && bench.preview.Failure() == ErrorCode::None);
}

// Realtime을 끄면 모습이 바뀐 프레임만 다시 그린다.
TEST(EditorAnimation_PreviewRedrawsOnlyChanges) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.PlayWalk());
    bench.DriveByClock();
    bench.clock.SetPlaying(true);
    bench.Run();
    bench.View().SetRealtime(false);
    // 끄기 전에 그린 모습은 모른다.
    CHECK(bench.Redraws());
    CHECK(!bench.Redraws() && !bench.Redraws());
    CHECK(bench.clock.IsPlaying() && bench.IsWalkAt(Frame));

    bench.clock.Step();
    CHECK(bench.Redraws() && bench.IsWalkAt(Frame + Step));
    CHECK(!bench.Redraws());
    REQUIRE(bench.preview.SetLod(1));
    CHECK(bench.Redraws() && !bench.Redraws());
    REQUIRE(bench.preview.ResetCharacter());
    CHECK(bench.Redraws() && !bench.Redraws());
    REQUIRE(bench.Load());
    CHECK(bench.Redraws() && !bench.Redraws());
}

// 가린 동안에는 진행하지 않고 그 시간도 버린다.
TEST(EditorAnimation_PreviewSkipsHiddenFrames) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero() && bench.PlayWalk());
    bench.DriveByClock();
    bench.clock.SetPlaying(true);
    bench.Run();
    REQUIRE(bench.Show(false));
    bench.Run();
    bench.Run();
    CHECK(bench.drives == 1);
    REQUIRE(bench.Show(true));
    bench.Run();
    CHECK(bench.drives == 2 && bench.IsWalkAt(Frame * 2.0));
}

TEST(EditorAnimation_PreviewReportsFailures) {
    constexpr StringView Template = "{Name} could not be updated ({Error})";
    editor::test::GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero());
    ErrorCode error = ErrorCode::OutOfMemory;
    uint32 reads = 0;
    bench.preview.SetDrive(AnimationPreview::Drive::CreateLambda([&](SkeletalMeshComponent& mesh,
                                                                     double) noexcept {
        return error == ErrorCode::None ? mesh.AdvanceInEditor(0.0) : Result<void>::Failure(error);
    }));
    bench.preview.SetAfterDrive(AnimationPreview::AfterDrive::CreateLambda(
        [&](SkeletalMeshComponent&) noexcept { ++reads; }));
    bench.Run();
    bench.Run();
    CHECK(bench.preview.Failure() == ErrorCode::OutOfMemory && reads == 2);
    CHECK(logs.Count(LogLevel::Error, Template) == 1);

    error = ErrorCode::None;
    bench.Run();
    CHECK(bench.preview.Failure() == ErrorCode::None && reads == 3);
    // 나았다가 다시 실패하면 다시 남긴다.
    error = ErrorCode::OutOfMemory;
    bench.Run();
    CHECK(logs.Count(LogLevel::Error, Template) == 2);
    bench.preview.SetDrive({});
    bench.preview.SetAfterDrive({});
}

// 장면이 없어도 창은 선다.
TEST(EditorAnimation_PreviewWithoutScene) {
    PreviewHost host;
    REQUIRE(host.registered);
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(host.allocator, host.allocator);
    REQUIRE(shaper);
    for (const bool refuses : {false, true}) {
        host.ready = refuses;
        host.refuseClient = refuses;
        editor::AssetEditorArgs args;
        args.details.shaper = SharedPtr<ui::TextShaper>(shaper.Value());
        args.preview.worlds = &host;
        AnimationPreview preview(host.allocator);
        REQUIRE(preview.Build(args, "Preview"));
        CHECK(preview.Viewport() && !preview.HasScene() && preview.Character().IsNull());
        CHECK(preview.Build(args, "Preview").Error() == ErrorCode::AlreadyExists);
        CHECK(preview.ShowMesh(mesh_fixture::HeroAsset).Error() == ErrorCode::NotReady);
        CHECK(preview.SetRootMotion(AnimationPreviewRootMotion::Ignore) &&
              preview.RootMotion() == AnimationPreviewRootMotion::Ignore);
        CHECK(preview.SetLod(1) && preview.ResetCharacter());
        CHECK(!preview.Mesh().isLoaded && host.clients.IsEmpty());
    }
}

TEST(EditorAnimation_PreviewReleases) {
    PreviewBench bench;
    REQUIRE(bench.ready && bench.ShowHero());
    bench.DriveByClock();
    // 장면 다음에 등록한다.
    CHECK(bench.host.clients.Size() == 2 &&
          bench.host.clients[0] ==
              static_cast<editor::PreviewWorldFrameClient*>(bench.preview.Scene()));
    bench.preview.Release();
    CHECK(bench.host.clients.IsEmpty() && !bench.preview.HasScene());
    CHECK(bench.preview.Viewport() && bench.preview.Viewport()->Scene() == nullptr);
    CHECK(bench.preview.Character().IsNull() && !bench.preview.Mesh().isLoaded);
    bench.preview.Release();
    bench.Run();
    CHECK(bench.drives == 0);
}

} // namespace animation_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
