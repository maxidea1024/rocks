#pragma once

#include "../../../Runtime/AnimationGraph/Tests/AnimationGraphTestScene.h"
#include "../Private/Graph/Preview/AnimationGraphPreview.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "AnimationGraphMachineTestBench.h"
#include "AnimationPreviewServicesTestSupport.h"

#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

#include <Base/InitializerList.h>

// 그래프 창의 미리 보기 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 23.10절). 미리 보기
// World에는 에셋을 읽는 것이 없다. 그래서 넣은 메시와 그래프는 바로 "로드 실패"이고, LoadMesh와
// LoadGraph가 로드가 끝난 것을 흉내 낸다.
namespace rocks::editor::animation_graph_editor_test_support {

using namespace animation_preview_services_test_support;

// 로드한 그래프의 모양이다. 파라미터 하나가 재생 빠르기다.
struct PlayedGraphSpec {
    // 참이면 클립 대신 입력 pose를 그대로 낸다(후처리 그래프).
    bool passesInput = false;
    // 클립에 step(0.3초)과 swing(0.5–0.7초) 이벤트가 있다.
    bool hasEvents = false;
    StringView parameter = "Speed";
    // 이 프로그램을 컴파일한 문서를 안다. 편집기 밖에서 만든 것이면 비어 있다.
    ContentHash programHash{};
};

struct GraphPreviewBench : PreviewServices, MachineWindowBench {
    GraphPreviewBench() noexcept {
        previewWorlds = &host;
        previewModule = &viewports;
        ready = ready && HasServices();
    }

    // 메시 셋이 있는 프로젝트에서 새 그래프의 창을 연다.
    bool OpenPreview() noexcept {
        return ready && MakePreviewMeshes(assets) && OpenMembers() && Watch();
    }

    // 클립 하나를 재생하는 그래프를 저장해 둔 창이다. 클립 노드를 clip에 적는다.
    bool OpenPlayable() noexcept {
        if (!OpenPreview()) {
            return false;
        }

        clip = AddClip(WalkId);
        return clip != Guid{} && Save() && Settle() && Step(0.0);
    }

    // OpenPlayable 뒤에 메시와 그래프의 로드까지 끝난 창이다.
    bool OpenPlaying(const PlayedGraphSpec& spec = {}) noexcept {
        return OpenPlayable() && LoadMesh() && LoadGraph(spec);
    }

    // 처음 값은 원격 접속이면 꺼짐이다.
    bool Watch() noexcept {
        if (!Shown().HasScene()) {
            return false;
        }

        View().SetRealtime(true);
        return Step(0.0);
    }

    // 장면의 프레임 하나와 그 뒤의 셸 프레임이다.
    bool Step(double seconds = PlayFrame) noexcept {
        RunScenes(seconds);
        return Frame();
    }

    AnimationGraphPreview& Preview() const noexcept {
        return *graphWindow->Preview();
    }

    AnimationPreview& Shown() const noexcept {
        return *Preview().Preview();
    }

    EditorPreviewViewport& Viewport() const noexcept {
        return *Shown().Viewport();
    }

    EditorViewportView& View() const noexcept {
        return Viewport().View();
    }

    template <class Body>
    bool With(Body&& body) noexcept {
        bool passed = false;
        const auto entered = Shown().Scene()->GetWorld().With<SkeletalMeshComponent>(
            Shown().Character(),
            [&](SkeletalMeshComponent& mesh) noexcept { passed = body(mesh); });
        return entered && passed;
    }

    // 지금 메시의 로드가 끝났다. postProcess는 메시에 적힌 후처리 그래프다.
    bool LoadMesh(AssetId postProcess = {}) noexcept {
        const auto shared = MakeLoadedMesh(postProcess);
        if (!shared) {
            return false;
        }

        return With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, shared).IsOk();
               }) &&
               Step(0.0);
    }

    // 재생하기로 한 그래프의 로드가 끝났다. 멈춘 채 한 프레임을 보낸다.
    bool LoadGraph(const PlayedGraphSpec& spec = {}) noexcept {
        return Load(MakePlayed(spec));
    }

    bool Load(const SharedPtr<const AnimationGraphShared>& shared) noexcept {
        const AssetId asset = Preview().PlayedAsset();
        const bool isPostProcess = Preview().IsPostProcess();
        return shared && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return isPostProcess ? mesh.ApplyLoadedPostProcessGraph(asset, shared).IsOk()
                                        : mesh.ApplyLoadedAnimationGraph(asset, shared).IsOk();
               }) &&
               Step(0.0);
    }

    SharedPtr<const AnimationGraphShared> MakePlayed(const PlayedGraphSpec& spec) noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(host.allocator, host.allocator);
        if (!made) {
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.skeleton = FixedId(SkeletonId);
        graph.programHash = spec.programHash;
        animation_graph_test::TableBuilder t(host.allocator);
        const AnimationValueRef rate = t.Parameter(meshes.Intern(spec.parameter), 1.0f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        if (spec.passesInput) {
            (void)t.Pose(AnimationInputPoseNodeKey, {});
            t.Properties<AnimationInputPoseProperties>(
                [](nodegraph::NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", "Pose").IsOk();
                });
        } else if (!AddWalk(graph, t, rate, spec.hasEvents)) {
            return {};
        }

        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), meshes.names, host.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph.program = Move(program.Value());
        return SharedPtr<const AnimationGraphShared>(made.Value());
    }

    // 캐릭터의 arm 자리다. 자세가 없으면 -1이다.
    double Arm() noexcept {
        double arm = -1.0;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
            arm = pose.Size() > ArmBone ? pose[ArmBone].translation.x : arm;
            return true;
        }));
        return arm;
    }

    // seconds를 보내는 동안 클립이 나아간 시간(초)이다.
    double Played(double seconds = PlayFrame) noexcept {
        const double before = Arm();
        CHECK(Step(seconds));
        return (Arm() - before) / ArmSpeed;
    }

    // 캐릭터가 쓰는 Float 파라미터의 값이다. 후처리로 재생하면 그 경로에서 읽는다.
    Optional<float> Used(StringView parameter) noexcept {
        NamePool& names = meshes.names;
        const Name outer =
            Preview().IsPostProcess() ? meshes.Intern(AnimationPostProcessPathName) : Name{};
        const auto path = JoinAnimationPath(names, host.allocator, outer, meshes.Intern(parameter));
        Optional<float> value;
        CHECK(path && With([&](SkeletalMeshComponent& mesh) noexcept {
                  value = mesh.AnimationParameterFloat(path.Value());
                  return true;
              }));
        return value;
    }

    // 문서의 이름으로 Float 값을 준다.
    bool Give(StringView parameter, float x) noexcept {
        const auto name = assets.env.names.TryIntern(parameter);
        AnimationGraphValue value;
        value.x = x;
        return name && Preview().Values().Set(name.Value(), AnimationValueType::Float, value);
    }

    // parameter에 Float x를 주었는지다.
    bool HasGiven(StringView parameter, float x) noexcept {
        const auto name = assets.env.names.TryIntern(parameter);
        const AnimationGraphValue* const value =
            name ? Preview().Values().Find(name.Value(), AnimationValueType::Float) : nullptr;
        return value != nullptr && value->x == x;
    }

    static constexpr Guid CommandId(AnimationPreviewCommand command) noexcept {
        return AnimationPreviewCommandId(AnimationGraphEditorCommandDomain, command);
    }

    bool Run(AnimationPreviewCommand command) noexcept {
        return content.commands->IsEnabled(CommandId(command)) &&
               content.commands->Execute(CommandId(command));
    }

    // 그래프 에셋의 필드 하나를 고친다. 실행 취소 한 단계다. fn(그래프, 객체)은 bool을 준다.
    template <class Fn>
    bool EditGraph(StringView field, Fn&& fn) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        AssetDocument* const document = editing.FindDocument(graphAsset);
        if (!object || document == nullptr) {
            return false;
        }

        const Guid fields[] = {
            detail::FindDeclaredFieldId(GeneratedType<AnimationGraph>::Schema(), field)};
        const ObjectHandle target = object.Value();
        CommandHeader header;
        header.document = document->Id();
        const CommandResult result = edits.EditFields(
            header, Span<const ObjectHandle>(&target, 1), fields,
            Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                [&](ObjectHandle edited, uint32) noexcept {
                    const bool changed = assets.Change<AnimationGraph>(
                        edited, [&](AnimationGraph& graph) noexcept { return fn(graph, edited); });
                    return changed ? Result<bool>::Success(true)
                                   : Result<bool>::Failure(ErrorCode::OutOfMemory);
                }),
            "Edit Graph");
        return result.IsSuccess() && Settle();
    }

    bool SetOwnMesh(uint64 mesh) noexcept {
        return EditGraph("previewMesh", [mesh](AnimationGraph& graph, ObjectHandle) noexcept {
            return graph.previewMesh.TryAssign(FixedId(mesh), {}).IsOk();
        });
    }

    AssetId OwnMesh() noexcept {
        AssetId own{};
        CHECK(ReadGraph(
            [&](const AnimationGraph& graph) noexcept { own = graph.previewMesh.asset; }));
        return own;
    }

    // 로드한 1초짜리 클립이다. 만들지 못하면 비었다.
    SharedAnimationClip MakeWalk(bool hasEvents) noexcept {
        const SharedPtr<const AnimationClipShared> walk = mesh_fixture::MakeAnimatedClip(
            host.allocator, meshes.skeleton, meshes.Intern("m0"),
            hasEvents ? meshes.Intern("step") : Name{}, meshes.Intern("swing"));
        if (!walk) {
            return {};
        }

        // 방금 만든 사본이라 아직 아무도 읽지 않는다.
        const_cast<AnimationClipShared&>(*walk).skeleton = FixedId(SkeletonId);
        return {.data = SharedPtr<const AnimationClipData>(walk, walk.Get())};
    }

    Guid clip{};

private:
    // 클립 노드와 그 클립이다. rate가 재생 빠르기다.
    bool AddWalk(AnimationGraphShared& graph, animation_graph_test::TableBuilder& t,
                 AnimationValueRef rate, bool hasEvents) noexcept {
        SharedAnimationClip walk = MakeWalk(hasEvents);
        if (!walk.data) {
            return false;
        }

        const Guid reference = FixedId(WalkId).value;
        (void)t.Pose(AnimationClipNodeKey, {}, {rate, t.Constant(0.0f)});
        t.Properties<AnimationClipNodeProperties>(
            [&](nodegraph::NodePropertyWriter& writer) noexcept {
                return writer.WriteGuid("clip", reference).IsOk();
            });
        return graph.clips.TryPushBack(Move(walk)) &&
               t.tables.references.TryPushBack(
                   AnimationReference{AnimationReferenceKind::Clip, reference});
    }
};

} // namespace rocks::editor::animation_graph_editor_test_support
