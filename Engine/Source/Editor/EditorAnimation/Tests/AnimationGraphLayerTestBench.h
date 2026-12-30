#pragma once

#include "../Private/Graph/Preview/AnimationGraphLayerPlace.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewParameters.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewRows.h"
#include "AnimationGraphMenusTestBench.h"
#include "AnimationGraphTargetTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <AnimationGraph/AnimationReference.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <ContentHashing/ContentHasher.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <WorldIntegration/Components/AnimationLayerState.h>

#include <Base/InitializerList.h>

// 미리 보기에서 Layer 노드의 그래프를 갈아 보는 시험의 장면이다(Docs/Design/AnimationGraph 27.4절).
// 그래프는 모두 창에서 만들어 컴파일한다. 미리 보기의 World에는 로더가 없으므로 고른 그래프의
// 로드가 끝난 것을 LoadLayer가 흉내 낸다.
namespace rocks::editor::animation_graph_editor_test_support {

struct LayerBench : GraphMenusBench<TargetBench> {
    static constexpr StringView IdlePath = "/Game/Idle";
    static constexpr StringView RiflePath = "/Game/Rifle";
    static constexpr StringView LayerName = "Upper";

    // 클립 하나를 재생하고 파라미터가 parameter인 그래프를 저장한다. 빈 글이면 파라미터가 없다.
    // 실패하면 null이다.
    AssetId MakeGraph(StringView path, StringView parameter) noexcept {
        if (!OpenMembers(path) ||
            (!parameter.IsEmpty() && AddParameter(parameter) == NoAnimationGraphMemberKey) ||
            AddClip(WalkId) == Guid{} || !Save() || !Settle()) {
            return {};
        }

        const AssetId made = graphAsset;
        CloseContent();
        return made;
    }

    // 기본 그래프가 graph인 Layer 노드를 보이는 그래프의 결과에 잇는다. 실패하면 빈 id다.
    Guid AddLayer(StringView name, AssetId graph) noexcept {
        const Guid node = Add("Layer", NodeSpot);
        return SetLayer(node, name, graph) &&
                       Connect(node, "/Pose", FindNode(AnimationOutputNodeKey), "Result")
                   ? node
                   : Guid{};
    }

    bool SetLayer(Guid node, StringView name, AssetId graph) noexcept {
        nodegraph::NodePropertyWriter writer(screen.allocator,
                                             GeneratedType<AnimationLayerProperties>::Schema());
        if (!writer.WriteText("name", name) || !writer.WriteGuid("graph", graph.value) ||
            !writer.WriteFloat("blendDuration", 0.0f)) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && SetProperties(node, bytes.Value());
    }

    // 파라미터 Speed인 Idle, 파라미터 Recoil인 Rifle과, Idle이 기본인 Layer "Upper" 하나인 그래프의
    // 창이다. 메시는 로드했고 그래프는 아직이다.
    bool OpenLayered() noexcept {
        if (!ready || !MakePreviewMeshes(assets)) {
            return false;
        }

        idle = MakeGraph(IdlePath, "Speed");
        rifle = MakeGraph(RiflePath, "Recoil");
        if (idle.IsNull() || rifle.IsNull() || !OpenMembers() || !Watch()) {
            return false;
        }

        layer = AddLayer(LayerName, idle);
        return !(layer == Guid{}) && Save() && Settle() && LoadMesh();
    }

    // 창을 닫고 asset의 창을 연다.
    bool Reopen(AssetId asset) noexcept {
        CloseContent();
        graphAsset = asset;
        return Open() && Attach() && Watch() && LoadMesh();
    }

    // OpenLayered의 그래프를 재생한다.
    bool PlayLayered() noexcept {
        return OpenLayered() && Checker().ErrorCount() == 0 && PlayDocument();
    }

    // 저장한 문서를 다시 로드한 것처럼 넣는다.
    bool PlayDocument() noexcept {
        return Save() && Settle() && Step(0.0) && Load(MakeData(graphAsset)) && Step();
    }

    // asset을 저장한 대로 컴파일한 자료다. 부르는 그래프도 든다. 실패하면 null이다.
    SharedPtr<const AnimationGraphShared> MakeData(AssetId asset) noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(host.allocator, host.allocator);
        Array<uint8> bytes(host.allocator);
        bool isCopied = false;
        const AssetId shown = graphAsset;
        graphAsset = asset;
        const bool isRead = ReadGraph([&](const AnimationGraph& graph) noexcept {
            isCopied = bytes.TryAppend(graph.program.View()).IsOk();
        });
        graphAsset = shown;
        const Array<uint8>& read = bytes;
        auto program =
            LoadAnimationProgram(read.View(), EngineAnimationNodes(), meshes.names, host.allocator);
        CHECK(made && isRead && isCopied && program);
        if (!made || !isRead || !isCopied || !program) {
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.asset = asset;
        graph.skeleton = FixedId(SkeletonId);
        graph.programHash = ContentHasher::Hash(read.View());
        graph.program = Move(program.Value());
        for (const AnimationReference& reference : graph.program->References()) {
            if (reference.kind == AnimationReferenceKind::Clip) {
                SharedAnimationClip walk = MakeWalk(false);
                if (!walk.data || !graph.clips.TryPushBack(Move(walk))) {
                    return {};
                }
            } else if (reference.kind == AnimationReferenceKind::Graph) {
                const auto called = MakeData(AssetId{reference.asset});
                if (!called || !graph.graphs.TryPushBack(
                                   SharedPtr<const AnimationGraphData>(called, called.Get()))) {
                    return {};
                }
            }
        }

        return SharedPtr<const AnimationGraphShared>(made.Value());
    }

    // 메시의 이름으로 바꾼 경로다. 후처리로 재생하면 그 앞에 붙는다.
    Name MeshPath(StringView path) noexcept {
        const Name outer =
            Preview().IsPostProcess() ? meshes.Intern(AnimationPostProcessPathName) : Name{};
        const auto full =
            JoinAnimationPath(meshes.names, host.allocator, outer, meshes.Intern(path));
        CHECK(full);
        return full ? full.Value() : Name{};
    }

    // 고른 그래프의 로드가 끝났다.
    bool LoadLayer(StringView path, const SharedPtr<const AnimationGraphShared>& data) noexcept {
        const Name full = MeshPath(path);
        return data && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedAnimationLayer(full, data->asset, data).IsOk();
               }) &&
               Step() && Step();
    }

    AnimationLayerState StateOf(StringView path) noexcept {
        const Name full = MeshPath(path);
        AnimationLayerState state;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            state = mesh.DebugAnimationLayer(full);
            return true;
        }));
        return state;
    }

    // 컴포넌트가 path에 고른 그래프다.
    AssetId Sent(StringView path) noexcept {
        const Name full = MeshPath(path);
        AssetId sent;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            sent = mesh.AnimationLayer(full);
            return true;
        }));
        return sent;
    }

    AnimationGraphLayerPlace Place() const noexcept {
        return {.outer = AnimationGraphPreviewValues::MainScope, .node = layer};
    }

    // 창의 그래프에 있는 그 Layer 노드의 묶음이다. 없으면 null이다.
    const AnimationGraphPreviewGroup* Group() const noexcept {
        const uint32 index = Preview().Tree().FindLayer(Place());
        return index != 0 ? &Preview().Tree().Groups()[index] : nullptr;
    }

    // 줄에서 고른 것처럼 하고 문서를 다시 읽을 때까지 보낸다.
    bool ChooseLayer(AssetId graph) noexcept {
        Preview().ChooseLayer(Place(), graph);
        return Settle() && Step(0.0) && Step(0.0) && Settle();
    }

    AnimationGraphPreviewRows& Lines() const noexcept {
        return *graphWindow->PreviewParameters()->Rows();
    }

    uint64 LayerKey() const noexcept {
        const AnimationGraphPreviewGroup* const group = Group();
        return group != nullptr ? AnimationGraphPreviewRows::LayerKey(
                                      Preview().Values().FirstScope(group->scope))
                                : 0;
    }

    uint64 GroupKey() const noexcept {
        const AnimationGraphPreviewGroup* const group = Group();
        return group != nullptr ? AnimationGraphPreviewRows::GroupKey(
                                      Preview().Values().FirstScope(group->scope))
                                : 0;
    }

    // 레이어 안의 Float 파라미터에 값을 준다.
    bool GiveInside(StringView parameter, float x) noexcept {
        const auto name = assets.env.names.TryIntern(parameter);
        AnimationGraphValue value;
        value.x = x;
        return name && Group() != nullptr &&
               Preview()
                   .Values()
                   .Set(name.Value(), AnimationValueType::Float, value, Group()->scope)
                   .IsOk() &&
               Step();
    }

    AssetId idle{};
    AssetId rifle{};
    Guid layer{};
};

} // namespace rocks::editor::animation_graph_editor_test_support
