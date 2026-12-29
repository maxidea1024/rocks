#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewSkeleton.h"
#include "../Private/Preview/AnimationSkeletonCommands.h"
#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "AnimationBlendPreviewTestBench.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>
#include <SkeletonView/SkeletonViewCommands.h>
#include <SkeletonView/SkeletonViewOverlay.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

#include <Base/InitializerList.h>

// 애니메이션 미리 보기의 뼈대, 소켓, 본 크기, 명령이다(Docs/Design/AnimationGraph 23.8.1절). 그리는
// 규칙은 메시 편집기의 시험(SkeletalMeshViewToolTests.cpp)이 본다. 따라 하는 캐릭터는
// AnimationGraphFollowTests.cpp다.
namespace animation_preview_skeleton_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_preview_test_support;

namespace {

constexpr StringView BoneNames[] = {"root", "arm"};

// 메시와 스켈레톤 에셋에도 로드한 메시와 같은 본이 있는 장면이다.
struct SkeletonBench : BlendPreviewBench {
    SkeletonBench() noexcept : out(screen.allocator) {
        ready =
            ready &&
            assets.Change<rocks::Skeleton>(
                assets.Asset(SkeletonId),
                [this](rocks::Skeleton& value) noexcept { return AddBones(value.bones); }) &&
            assets.Change<SkeletalMesh>(assets.Asset(AntId), [this](SkeletalMesh& value) noexcept {
                return AddBones(value.bones);
            });
    }

    bool AddBones(BoneHierarchy& bones) noexcept {
        for (usize index = 0; index < 2; ++index) {
            BoneInfo bone(assets.Packages().Registry().ObjectAllocator());
            bone.name = Intern(BoneNames[index]);
            bone.parentIndex = index == 0 ? NoParentBone : 0;
            if (!bone.exportName.TryAssign(BoneNames[index]) ||
                !bones.bones.TryPushBack(Move(bone)) ||
                !bones.referencePose.TryPushBack(Transform())) {
                return false;
            }
        }

        return true;
    }

    Name Intern(StringView text) noexcept {
        const auto name = assets.env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // 저장하지 않고 소켓을 더한다.
    template <class Asset>
    bool AddSocket(uint64 id, StringView name) noexcept {
        BoneSocket socket;
        socket.name = Intern(name);
        socket.boneName = Intern("arm");
        return assets.Change<Asset>(assets.Asset(id), [&socket](Asset& value) noexcept {
            return value.sockets.TryPushBack(socket).IsOk();
        });
    }

    AnimationPreviewSkeleton& Skeleton() noexcept {
        return *Preview().Panel()->Skeleton();
    }

    bool HasItem(SkeletonItemKind kind, StringView name) noexcept {
        return Skeleton().Model().Find({.kind = kind, .name = Intern(name)}) != NoSkeletonItem;
    }

    bool Draw() noexcept {
        out.Clear();
        return Skeleton().DrawElements(render::ViewDesc{}, out).IsOk();
    }

    usize Lines() const noexcept {
        return out.Lines(render::RenderDepthGroup::Foreground).Size();
    }

    static constexpr Guid SkeletonCommand(SkeletonViewCommand command) noexcept {
        return SkeletonViewCommandRange{.domain = AnimationBlendEditorCommandDomain,
                                        .first = AnimationSkeletonFirstCommand}
            .Id(command);
    }

    bool RunSkeleton(SkeletonViewCommand command) noexcept {
        const ui::CommandList& commands = *content.commands;
        return commands.IsEnabled(SkeletonCommand(command)) &&
               commands.Execute(SkeletonCommand(command));
    }

    bool IsSkeletonChecked(SkeletonViewCommand command) const noexcept {
        return content.commands->IsChecked(SkeletonCommand(command));
    }

    // 에셋에 적힌 본 크기다.
    float SavedSize(uint64 mesh) noexcept {
        float size = 0.0f;
        CHECK(
            assets.Change<SkeletalMesh>(assets.Asset(mesh), [&size](SkeletalMesh& value) noexcept {
                size = value.boneDrawSize;
                return true;
            }));
        return size;
    }

    SceneViewElements out;
};

bool AreNear(const Vec3d& left, const Vec3d& right) noexcept {
    constexpr double Tolerance = 0.01;
    return math::Abs(left.x - right.x) < Tolerance && math::Abs(left.y - right.y) < Tolerance &&
           math::Abs(left.z - right.z) < Tolerance;
}

} // namespace

// --- 뼈대 ---

// 옮기고 돌리고 키운 캐릭터의 뼈대는 캐릭터가 있는 자리에 있다.
TEST(EditorAnimation_PreviewSkeletonFollowsTheCharacter) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.Open());
    bench.Skeleton().SetBoneDrawMode(BoneDrawMode::All);
    // 로드하기 전에는 그릴 뼈대가 없다.
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() == 0u && !bench.Skeleton().Pose().Key().HasValue());

    REQUIRE(bench.LoadMesh() && bench.LoadBlend());
    const Transform place(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> / 2.0),
                          Vec3d(50.0, 20.0, 0.0), Vec3d(2.0, 2.0, 2.0));
    REQUIRE(bench.With([&place](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetRelativeTransform(place).IsOk();
    }) && bench.Draw());
    CHECK(bench.Lines() > 0u);
    const SkeletonPose& pose = bench.Skeleton().Pose();
    REQUIRE(pose.Transforms().Size() > ArmBone);
    CHECK(AreNear(pose.Origin().translation, place.translation));
    CHECK(AreNear(pose.Transforms()[ArmBone].translation,
                  place.TransformPoint(Vec3d(bench.Arm(), 0.0, 0.0))));
}

TEST(EditorAnimation_PreviewSkeletonNeedsAShownCharacter) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    bench.Skeleton().SetBoneDrawMode(BoneDrawMode::All);
    bench.Skeleton().SetBoneNamesShown(true);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() > 0u && !bench.Skeleton().Overlay()->Names().IsEmpty());
    const auto show = [&bench](bool isShown) noexcept {
        return bench.With([isShown](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetVisibility(isShown);
            return true;
        });
    };
    REQUIRE(show(false) && bench.Draw());
    CHECK(bench.Lines() == 0u && bench.Skeleton().Overlay()->Names().IsEmpty());
    REQUIRE(show(true) && bench.Draw());
    CHECK(bench.Lines() > 0u);
}

// 처음 값은 고른 본만 그리는 것이다. 고르면 그 본과 이름이 보인다.
TEST(EditorAnimation_PreviewSkeletonDrawsThePickedBone) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying() && bench.Draw());
    CHECK(bench.Skeleton().Options().boneDrawMode == BoneDrawMode::Selected && bench.Lines() == 0u);
    const Name arm = bench.Intern("arm");
    REQUIRE(bench.Skeleton().Selection().SelectOne({.kind = SkeletonItemKind::Bone, .name = arm}) &&
            bench.Draw());
    const Span<const ViewportNameLabel> names = bench.Skeleton().Overlay()->Names();
    CHECK(bench.Lines() > 0u && names.Size() == 1u && names[0].name == arm);
}

// 더 그리는 함수는 뼈대가 쓰고 남은 선의 수를 받는다. 그릴 캐릭터가 없으면 부르지 않는다.
TEST(EditorAnimation_PreviewSkeletonDrawsTheExtra) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.Open());
    uint32 calls = 0;
    usize left = 0;
    bench.Skeleton().SetExtra(AnimationPreviewSkeleton::Extra::CreateLambda(
        [&](const SkeletonPose& pose, usize lines, SceneViewElements&) noexcept {
            CHECK(pose.Key().HasValue());
            ++calls;
            left = lines;
            return Result<void>::Success();
        }));
    CHECK(bench.Draw() && calls == 0u);
    REQUIRE(bench.LoadMesh() && bench.LoadBlend());
    calls = 0;
    REQUIRE(bench.Draw());
    CHECK(calls == 1u && left == SkeletonViewMaxLines);
    bench.Skeleton().SetBoneDrawMode(BoneDrawMode::All);
    REQUIRE(bench.Draw());
    CHECK(calls == 2u && left + bench.Lines() == SkeletonViewMaxLines);

    bench.Skeleton().SetExtra(AnimationPreviewSkeleton::Extra::CreateLambda(
        [](const SkeletonPose&, usize, SceneViewElements&) noexcept {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }));
    CHECK(!bench.Draw());
    bench.Skeleton().SetExtra({});
    CHECK(bench.Draw());
}

// --- 소켓 ---

// 소켓은 저장하지 않은 편집까지 연 에셋에서 온다.
TEST(EditorAnimation_PreviewSkeletonReadsUnsavedSockets) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    CHECK(bench.HasItem(SkeletonItemKind::Bone, "arm") &&
          !bench.HasItem(SkeletonItemKind::SkeletonSocket, "Grip"));
    REQUIRE(bench.AddSocket<Skeleton>(SkeletonId, "Grip") && bench.Settle());
    CHECK(bench.HasItem(SkeletonItemKind::SkeletonSocket, "Grip"));
    REQUIRE(bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.Settle());
    CHECK(bench.HasItem(SkeletonItemKind::MeshSocket, "Hat"));

    REQUIRE(bench.Draw());
    CHECK(bench.Lines() == 0u);
    bench.Skeleton().SetSocketsShown(true);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() > 0u);
}

// 메시를 바꾸면 그 메시의 것이다. 없어진 본은 고른 것에서도 빠진다.
TEST(EditorAnimation_PreviewSkeletonReadsTheNextMesh) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.OpenPlaying());
    const SkeletonItemRef hat{.kind = SkeletonItemKind::MeshSocket, .name = bench.Intern("Hat")};
    REQUIRE(bench.Skeleton().Selection().SelectOne(hat));
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(!bench.HasItem(SkeletonItemKind::MeshSocket, "Hat") &&
          bench.Skeleton().Selection().Items().IsEmpty());
    bench.Preview().Panel()->ChooseMesh(FixedId(AntId));
    REQUIRE(bench.Settle());
    CHECK(bench.HasItem(SkeletonItemKind::MeshSocket, "Hat"));
}

// --- 설정 ---

// 설정은 다른 창에도 보이고, 소켓과 이름은 창마다 다르다.
TEST(EditorAnimation_PreviewSkeletonSharesOptions) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    AnimationPreviewSkeleton& skeleton = bench.Skeleton();
    CHECK(skeleton.CanEditOptions() && !skeleton.AreSocketsShown() &&
          !skeleton.AreBoneNamesShown());
    skeleton.SetLocalAxesMode(LocalAxesMode::None);
    skeleton.ToggleMultiColorBones();
    CHECK(bench.skeletons.Options().localAxesMode == LocalAxesMode::None &&
          bench.skeletons.Options().multiColorBones);

    // 다른 창이 바꾼 것이다.
    REQUIRE(bench.Settle());
    CHECK(!skeleton.NeedsUpdate());
    REQUIRE(bench.skeletons.SetBoneDrawMode(BoneDrawMode::All));
    CHECK(skeleton.NeedsUpdate() && skeleton.Options().boneDrawMode == BoneDrawMode::All);
    REQUIRE(bench.Settle());
    CHECK(!skeleton.NeedsUpdate() && bench.Draw() && bench.Lines() > 0u);
}

// 끄는 동안에는 화면에만 있고, 확정하면 메시에 실행 취소 한 단계로 쓴다.
TEST(EditorAnimation_PreviewSkeletonBoneSize) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    AnimationBoneDrawSize& size = bench.Skeleton().BoneSize();
    TransactionHistory& history = bench.assets.History();
    const usize records = history.UndoCount();
    CHECK(size.CanEdit() && size.Value() == 1.0);
    size.Preview(3.0);
    CHECK(size.Value() == 3.0 && bench.SavedSize(AntId) == 1.0f);
    size.CancelPreview();
    CHECK(size.Value() == 1.0);
    size.Preview(0.0);
    CHECK(size.Value() == MinBoneDrawSize);

    size.Commit(2.5);
    CHECK(size.Value() == 2.5 && bench.SavedSize(AntId) == 2.5f &&
          history.UndoCount() == records + 1);
    size.Commit(2.5);
    CHECK(history.UndoCount() == records + 1);
    REQUIRE(history.Undo() && bench.Settle());
    CHECK(size.Value() == 1.0 && bench.SavedSize(AntId) == 1.0f);

    // 끌던 값은 다음 메시로 가지 않는다.
    size.Preview(4.0);
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(size.Value() == 1.0 && size.CanEdit());

    REQUIRE(bench.assets.Packages().MarkReadOnly(FixedId(BearId)));
    CHECK(!size.CanEdit());
    size.Commit(5.0);
    CHECK(size.Value() == 1.0 && bench.SavedSize(BearId) == 1.0f);
}

// --- 명령 ---

TEST(EditorAnimation_PreviewSkeletonCommands) {
    using Id = SkeletonViewCommand;
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying());
    CHECK(bench.IsSkeletonChecked(Id::DrawSelectedBones) &&
          !bench.IsSkeletonChecked(Id::ShowSockets));
    REQUIRE(bench.RunSkeleton(Id::DrawAllBones) && bench.RunSkeleton(Id::ShowSockets) &&
            bench.RunSkeleton(Id::ShowBoneNames));
    CHECK(bench.IsSkeletonChecked(Id::DrawAllBones) && bench.IsSkeletonChecked(Id::ShowSockets));
    CHECK(bench.Skeleton().Options().boneDrawMode == BoneDrawMode::All &&
          bench.Skeleton().AreSocketsShown() && bench.Skeleton().AreBoneNamesShown());

    // 창이 내용을 놓은 뒤에도 목록은 살아 있을 수 있다.
    const SharedPtr<ui::CommandList> commands = bench.content.commands;
    const SharedPtr<AnimationPreviewPanel> panel = bench.Preview().Panel();
    bench.CloseContent();
    CHECK(panel->Skeleton() == nullptr);
    CHECK(!commands->IsEnabled(SkeletonBench::SkeletonCommand(Id::ShowSockets)) &&
          !commands->IsChecked(SkeletonBench::SkeletonCommand(Id::DrawAllBones)));
}

} // namespace animation_preview_skeleton_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
