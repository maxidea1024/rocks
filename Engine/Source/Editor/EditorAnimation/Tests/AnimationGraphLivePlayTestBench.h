#pragma once

#include "../Private/Graph/Live/AnimationGraphBlendPicture.h"
#include "../Private/Graph/Live/AnimationGraphLive.h"
#include "../Private/Graph/Live/AnimationGraphLiveCanvas.h"
#include "../Private/Graph/Live/AnimationGraphLiveContent.h"
#include "../Private/Graph/Live/AnimationGraphLiveControl.h"
#include "../Private/Graph/Live/AnimationGraphPlaybackSlider.h"
#include "AnimationGraphPreviewTestBench.h"

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendSample.h>
#include <AnimationGraph/AnimationReference.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>

// 창에서 만든 문서를 그대로 재생하며 노드 안의 조작을 보는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationGraph 26.7절).
namespace rocks::editor::animation_graph_editor_test_support {

struct LivePlayBench : GraphPreviewBench {
    // 메시를 로드한 창이다. 그래프는 결과 노드뿐이다.
    bool OpenScene() noexcept {
        if (!OpenPreview()) {
            return false;
        }

        output = FindNode(AnimationOutputNodeKey);
        return LoadMesh();
    }

    // 클립 하나를 재생하는 창이다. 클립은 1초이고 30프레임이다.
    bool OpenClip() noexcept {
        if (!OpenScene()) {
            return false;
        }

        clip = AddClip(WalkId);
        return !(clip == Guid{}) && Play();
    }

    // 지금 문서를 저장하고 컴파일한 것을 재생한다. 클립은 모두 시험 클립이다. 다른 그래프를 부르는
    // 문서는 재생하지 못한다.
    bool Play() noexcept {
        // 재생할 에셋은 장면이 도는 프레임에 정해진다. 그 뒤에 자료를 넣는다.
        return Save() && Settle() && Checker().ErrorCount() == 0 && Step(0.0) &&
               Load(MakeCompiled()) && Step();
    }

    // 결과에 이어진 from을 새 입력 pose와 섞는다. 가중이 0이라 from이 그대로 나온다. 후처리
    // 그래프의 조건은 결과까지 이어진 입력 pose 하나다.
    bool MixInputPose(Guid from) noexcept {
        constexpr Vec2 MixSpot{-100, 300};
        if (AddInputPose("Base") == NoAnimationGraphMemberKey) {
            return false;
        }

        const Guid input = FindNode(AnimationInputPoseNodeKey);
        const Guid mix = Add("Blend Two Poses", MixSpot);
        return !(input == Guid{}) && !(mix == Guid{}) &&
               Connect(mix, "Pose", FindNode(AnimationOutputNodeKey), "Result") &&
               Connect(from, "Pose", mix, "A") && Connect(input, "Pose", mix, "B");
    }

    // frames 프레임을 진행하고 화면에 보인다.
    bool Run(int32 frames) noexcept {
        for (int32 frame = 0; frame < frames; ++frame) {
            if (!Step()) {
                return false;
            }
        }

        return Frame();
    }

    using GraphPreviewBench::Run;

    // node를 화면에 둔다. 끄는 자리에 떠 있는 것이 없게 고르기도 푼다.
    bool ShowNode(Guid node) noexcept {
        if (!Canvas().JumpToNode(node)) {
            return false;
        }

        Canvas().ClearSelection();
        return Frame() && Frame();
    }

    AnimationGraphLiveCanvas& LiveCanvas() noexcept {
        return *graphWindow->LiveCanvas(graphWindow->Tabs().ActiveTab());
    }

    AnimationGraphLiveControl& Control() noexcept {
        return *graphWindow->LiveControl();
    }

    SharedPtr<AnimationGraphPlaybackSlider> Slider(Guid node) noexcept {
        return LiveCanvas().Content()->FindSlider(node);
    }

    SharedPtr<AnimationGraphBlendPicture> Picture(Guid node) noexcept {
        return LiveCanvas().Content()->FindPicture(node);
    }

    // 화면의 자료에서 node가 재생하는 자리(초)다. 재생하지 않으면 -1이다.
    double PositionOf(Guid node) noexcept {
        const AnimationGraphLiveFrame::Playback* const found =
            graphWindow->Live().FindPlayback(node);
        return found != nullptr ? found->position : -1.0;
    }

    bool IsRunning(Guid node) noexcept {
        return Canvas().NodeActivity(node).kind == GraphNodeActivityKind::Running;
    }

    // 클립을 재생하는 노드를 더한다. 실패하면 빈 id다.
    Guid AddClipNode(Vec2 at) noexcept {
        const Guid node = Add("Play Clip", at);
        return SetClip(node, FixedId(WalkId)) ? node : Guid{};
    }

    Guid AddBlendNode(Vec2 at) noexcept {
        const Guid node = Add("Play Blend", at);
        nodegraph::NodePropertyWriter writer(screen.allocator,
                                             GeneratedType<AnimationBlendNodeProperties>::Schema());
        if (!writer.WriteGuid("blend", FixedId(BlendId).value)) {
            return {};
        }

        auto bytes = writer.Finish();
        return bytes && SetProperties(node, bytes.Value()) ? node : Guid{};
    }

    // Float 파라미터 name을 만들고 그것을 읽는 노드를 놓는다. 값의 핀은 "Value"다.
    Guid AddParameterNode(StringView name, Vec2 at) noexcept {
        const uint64 key = AddParameter(name);
        return key != NoAnimationGraphMemberKey && Drop(key, at)
                   ? FindNode("Animation.Parameter.Float")
                   : Guid{};
    }

    // 핀의 툴팁 끝에 있는 값의 줄이 expected인지다. 비었으면 처리기가 준 글이 없는지다.
    bool PinSays(Guid node, StringView pin, nodegraph::PinDirection direction,
                 StringView expected) noexcept {
        const auto name = assets.env.names.TryIntern(pin);
        if (!name) {
            return false;
        }

        const Text text = LiveCanvas().PinToolTip(
            GraphPinRef{.node = node, .pin = name.Value(), .direction = direction});
        if (text.IsEmpty() || expected.IsEmpty()) {
            return text.IsEmpty() && expected.IsEmpty();
        }

        const auto shown = ResolveText(text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View().EndsWith(expected);
    }

    // 저장한 문서를 컴파일한 자료다. 실패하면 null이다.
    SharedPtr<const AnimationGraphShared> MakeCompiled() noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(host.allocator, host.allocator);
        Array<uint8> bytes(host.allocator);
        bool copied = false;
        if (!made || !ReadGraph([&](const AnimationGraph& graph) noexcept {
                copied = bytes.TryAppend(graph.program.View()).IsOk();
            }) ||
            !copied) {
            return {};
        }

        auto program = LoadAnimationProgram(bytes.View(), EngineAnimationNodes(), meshes.names,
                                            host.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.asset = graphAsset;
        graph.skeleton = FixedId(SkeletonId);
        graph.programHash = Checker().Map().program;
        graph.program = Move(program.Value());
        for (const AnimationReference& reference : graph.program->References()) {
            if (!AddReference(graph, reference)) {
                return {};
            }
        }

        return SharedPtr<const AnimationGraphShared>(made.Value());
    }

    // 블렌드의 둘째 표본이 있는 자리다. 첫째는 0에 있다.
    float secondSample = 1.0f;
    Guid output{};

private:
    bool AddReference(AnimationGraphShared& graph, const AnimationReference& reference) noexcept {
        if (reference.kind == AnimationReferenceKind::Clip) {
            SharedAnimationClip walk = MakeWalk(false);
            return walk.data && graph.clips.TryPushBack(Move(walk));
        }

        if (reference.kind != AnimationReferenceKind::Blend) {
            return false;
        }

        const SharedPtr<AnimationBlendShared> blend = MakeBlend();
        return blend &&
               graph.blends.TryPushBack(SharedPtr<const AnimationBlendData>(blend, blend.Get()));
    }

    SharedPtr<AnimationBlendShared> MakeBlend() noexcept {
        auto made = SharedPtr<AnimationBlendShared>::TryMake(host.allocator, host.allocator);
        if (!made) {
            return {};
        }

        AnimationBlendShared& blend = *made.Value();
        blend.skeleton = FixedId(SkeletonId);
        AnimationBlendAxis axis;
        axis.max = 1.0f;
        AnimationBlendSample second;
        second.clip = 1;
        second.position = Vec2(secondSample, 0.0f);
        const bool filled =
            blend.axes.TryPushBack(axis) && blend.samples.TryPushBack(AnimationBlendSample{}) &&
            blend.samples.TryPushBack(second) && blend.clips.TryPushBack(MakeWalk(false)) &&
            blend.clips.TryPushBack(MakeWalk(false)) &&
            BuildAnimationBlendLayout(blend.axes.View(), blend.samples.View(), blend.usesGrid,
                                      blend.diagonal, blend.layout) &&
            BuildAnimationBlendMarkers(blend.samples.View(), blend.clips.View(), blend.markers);
        return filled ? made.Value() : SharedPtr<AnimationBlendShared>();
    }
};

} // namespace rocks::editor::animation_graph_editor_test_support
