#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionRegistration.h"
#include "../Private/Composition/AnimationCompositionWindow.h"
#include "../Private/SelfCheckAssets.h"
#include "AnimationCompositionEditorTestBench.h"
#include "AnimationPreviewMeshTestSupport.h"

#include <Animation/ClipSource.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <ToolElements/Docking/DockManager.h>

// 셸 self-test가 쓰는, 메시가 있는 컴포지션의 검사와 그 에셋의 시험이다
// (Docs/Design/AnimationComposition 13.13절). 재생은 장면이 있는 셸 self-test가 본다.
namespace animation_composition_play_check_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_editor_test_support;

namespace {

namespace mesh_support = rocks::editor::animation_preview_mesh_test_support;

constexpr StringView SamplePath = "/Game/Sample";
constexpr StringView BendPath = "/Game/Bend";
constexpr uint64 LostMeshId = 0x9299;

struct PlayCheckBench : CompositionEditorBench {
    PlayCheckBench() noexcept {
        ready = ready && registration.Register({.extensions = extensions,
                                                .kinds = kinds,
                                                .commands = shell.commands,
                                                .menus = menus,
                                                .notifications = notifications,
                                                .preferences = preferences,
                                                .skeletons = skeletons,
                                                .platform = BlendWindowBench::Clipboard()},
                                               {});
    }

    ~PlayCheckBench() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        // 화면 나무보다 먼저 창을 놓는다.
        if (content.docks) {
            (void)root->RemoveChild(*content.docks);
        }

        content = {};
    }

    Result<AssetId> MakeSample(uint64 mesh) noexcept {
        return extensions.MakeAssetEditorSample(
            ObjectTypeIdOf<AnimationComposition>(),
            {.path = SamplePath, .skeletalMesh = FixedId(mesh)});
    }

    bool AddBones() noexcept {
        return assets.Change<Skeleton>(assets.Asset(SkeletonId), [this](Skeleton& value) noexcept {
            return mesh_support::AddPreviewBones(assets, value.bones);
        });
    }

    // 시험의 컴포지션을 makeSample이 만든 것처럼 비우고 창을 연다.
    bool OpenEmpty(AssetId mesh) noexcept {
        const bool emptied = assets.Change<AnimationComposition>(
            assets.Asset(CompositionId), [&](AnimationComposition& composition) noexcept {
                composition.slotTracks.Clear();
                composition.sections.Clear();
                composition.events.Clear();
                composition.eventTracks.Clear();
                return assets.Packages()
                           .Registry()
                           .ClearReferences(assets.Packages().Access(), assets.Asset(CompositionId),
                                            composition.clips)
                           .IsOk() &&
                       InitializeAnimationComposition(composition, assets.env.names).IsOk() &&
                       composition.previewMesh.TryAssign(mesh, {}).IsOk();
            });
        if (!emptied) {
            return false;
        }

        auto made =
            extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationComposition>(), EditorArgs());
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        return root->TryAddChild(content.element) && screen.Paint();
    }

    bool SelfCheck(bool isNew) noexcept {
        return extensions.RunAssetEditorSelfCheck(
            ObjectTypeIdOf<AnimationComposition>(), *content.element,
            {.scratchProject = isNew,
             .capture =
                 PanelSelfCheckCapture::CreateLambda([](StringView) noexcept { return true; }),
             .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                 [this]() noexcept { return screen.Paint(); })});
    }

    AnimationCompositionRegistration registration{screen.allocator};
    AssetEditorContent content{};
};

float DegreesBetween(const Quat& a, const Quat& b) noexcept {
    return math::RadiansToDegrees(2.0f * math::Acos(math::Min(math::Abs(Dot(a, b)), 1.0f)));
}

} // namespace

// 만든 컴포지션은 메시의 스켈레톤을 쓰고, 그 메시로 미리 본다.
TEST(EditorAnimation_CompositionSampleUsesTheMesh) {
    PlayCheckBench bench;
    REQUIRE(bench.ready && mesh_support::MakePreviewMeshes(bench.assets));
    const auto made = bench.MakeSample(mesh_support::HorseId);
    REQUIRE(made);
    ObjectHandle skeleton;
    AssetId mesh;
    usize tracks = 0;
    usize sections = 0;
    EditorPackageSet& packages = bench.assets.Packages();
    const auto object = packages.Registry().FindChild(
        packages.Access(), packages.Open(made.Value()).Value(), StringView());
    REQUIRE(object);
    REQUIRE(ReadObject<AnimationComposition>(packages.Registry(), packages.Access(), object.Value(),
                                             [&](const AnimationComposition& composition) noexcept {
                                                 skeleton = composition.skeleton.Handle();
                                                 mesh = composition.previewMesh.asset;
                                                 tracks = composition.slotTracks.Size();
                                                 sections = composition.sections.Size();
                                                 return Result<void>::Success();
                                             }));
    CHECK(skeleton == bench.assets.Asset(OtherSkeletonId) &&
          mesh == FixedId(mesh_support::HorseId) && tracks == 1 && sections == 1);
    CHECK(!packages.Find(made.Value())->dirty);

    CHECK(bench.MakeSample(LostMeshId).Error() == ErrorCode::NotFound);
    bench.extensions.AttachAssetSession(nullptr);
    CHECK(bench.MakeSample(mesh_support::HorseId).Error() == ErrorCode::NotReady);
}

// 클립은 마지막 본만 고르게 숙이고, 자리와 크기는 기준 자세 그대로다.
TEST(EditorAnimation_SelfCheckTurnClipBendsTheLastBone) {
    PlayCheckBench bench;
    REQUIRE(bench.ready);
    EditorAssetSession& session = bench.assets.assets.session;
    const ObjectHandle skeleton = bench.assets.Asset(SkeletonId);
    constexpr SelfCheckTurn Turn{.from = 10.0f, .to = 70.0f};
    CHECK(MakeSelfCheckTurnClip(session, BendPath, skeleton, 24, Turn, bench.screen.allocator)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.AddBones());
    CHECK(MakeSelfCheckTurnClip(session, BendPath, skeleton, 0, Turn, bench.screen.allocator)
              .Error() == ErrorCode::InvalidArgument);
    const auto clip =
        MakeSelfCheckTurnClip(session, BendPath, skeleton, 24, Turn, bench.screen.allocator);
    REQUIRE(clip);

    EditorPackageSet& packages = bench.assets.Packages();
    ObjectRegistry& registry = packages.Registry();
    const auto package = registry.GetOutermost(packages.Access(), clip.Value());
    REQUIRE(package);
    const EditorPackageInfo* const info = packages.FindByPackage(package.Value());
    REQUIRE(info != nullptr && info->store != nullptr);
    CHECK(!info->dirty);
    ClipSource source(bench.screen.allocator);
    ObjectHandle used;
    REQUIRE(ReadObject<AnimationClip>(
        registry, packages.Access(), clip.Value(), [&](const AnimationClip& value) noexcept {
            used = value.skeleton.Handle();
            return LoadClipSource(value.source, *info->store, *registry.Names(), source);
        }));
    CHECK(used == skeleton && source.frameCount == 24);
    REQUIRE(source.tracks.Size() == 1);
    const ClipTrack& track = source.tracks[0];
    CHECK(track.bone == bench.assets.N(mesh_support::PreviewBoneNames[1]));
    CHECK(track.translation.Size() == 1 && track.scale.Size() == 1);
    REQUIRE(track.rotation.Size() == 25);
    CHECK(math::Abs(DegreesBetween(track.rotation[0], Quat::Identity()) - 10.0f) < 0.1f);
    CHECK(math::Abs(DegreesBetween(track.rotation[12], Quat::Identity()) - 40.0f) < 0.1f);
    CHECK(math::Abs(DegreesBetween(track.rotation[24], Quat::Identity()) - 70.0f) < 0.1f);
}

// 장면이 없는 셸에서도 컴포지션은 끝까지 채운다. 재생을 볼 수 없으므로 검사는 실패로 끝난다.
TEST(EditorAnimation_CompositionPlayCheckFillsTheComposition) {
    PlayCheckBench bench;
    REQUIRE(bench.ready && mesh_support::MakePreviewMeshes(bench.assets) && bench.AddBones());
    REQUIRE(bench.OpenEmpty(FixedId(mesh_support::AntId)));
    // 비어 있으면 저장해 둔 것이 아니다. 고치지도 않는다.
    CHECK(!bench.SelfCheck(/*isNew*/ false));
    usize clips = 1;
    REQUIRE(bench.assets.Change<AnimationComposition>(
        bench.assets.Asset(CompositionId), [&clips](AnimationComposition& composition) noexcept {
            clips = composition.clips.Size();
            return true;
        }));
    CHECK(clips == 0);

    CHECK(!bench.SelfCheck(/*isNew*/ true));
    const SharedPtr<AnimationCompositionWindow> window =
        bench.registration.FindWindow(bench.content.docks.Get());
    REQUIRE(window);
    AnimationCompositionEdits& edits = window->Edits();
    (void)edits.Revision();
    const AnimationCompositionDraft& stored = edits.Stored();
    CHECK(edits.Problems().IsEmpty());
    REQUIRE(stored.TrackCount() == 1 && stored.SegmentCount(0) == 2);
    REQUIRE(stored.Sections().Size() == 2);
    CHECK(stored.Sections()[0].nextSection == stored.Sections()[1].name);
    CHECK(stored.Sections()[1].nextSection == Name{});
    CHECK(stored.Events().Events().Size() == 1);
    CHECK(math::Abs(stored.Length() - 1.6) < 1.0e-6);
}

} // namespace animation_composition_play_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
