#pragma once

#include "AnimationGraphCallTestScene.h"

#include <AnimationGraph/AnimationLayerResult.h>

// 실행 중에 레이어를 바꾸는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 19.8절).
namespace animation_graph_play_test {

// 레이어의 이름이다.
inline constexpr StringView Upper = "Upper";

struct LayerScene : CallScene {
    // child의 x가 늘 같은 그래프다.
    uint32 TakeHold(float x) noexcept {
        CHECK(AddHold(x));
        return TakeClipGraph(LastClip());
    }

    // x가 0에서 8로 가는 1초 클립을 되풀이하는 그래프다.
    uint32 TakeSlider(const PlayOptions& options = {}) noexcept {
        CHECK(AddSlide(0.0f, SlideDistance));
        return TakeClipGraph(LastClip(), options);
    }

    // graph를 calls번(2 이상) 불러 고르게 섞는 그래프다.
    uint32 TakeFan(uint32 graph, uint32 calls) noexcept {
        constexpr uint32 MaxCalls = 6;
        static constexpr StringView Names[MaxCalls] = {"A", "B", "C", "D", "E", "F"};
        CHECK(calls >= 2 && calls <= MaxCalls);
        AddOutput();
        // 앞의 calls - 1개가 섞는 노드이고 그 뒤가 부르는 노드다.
        for (uint32 mix = 1; mix < calls; ++mix) {
            const uint32 rest = mix + 1 < calls ? mix + 1 : 2 * calls - 1;
            (void)Blend(calls + mix - 1, rest, t.Constant(0.5f));
        }

        for (uint32 call = 0; call < calls; ++call) {
            (void)CallGraph(graph, Names[call]);
        }

        return TakeGraph();
    }

    // 상태 하나가 저장한 pose를 거쳐 입력 Base를 내는 그래프다.
    uint32 TakeStatePassGraph() noexcept {
        AddOutput();
        const uint32 only = machine.State("Only");
        const uint32 inputs[] = {2};
        (void)machine.Add(only, inputs);
        (void)UsePose(3);
        (void)SavePose(4);
        (void)InputPose("Base");
        return TakeGraph();
    }

    void AddOutput() noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
    }

    // 출력 <- 레이어 하나다.
    bool StartLayer(uint32 graph, const LayerOptions& options = {}) noexcept {
        AddOutput();
        (void)Layer(graph, Upper, {}, {}, options);
        return Start();
    }

    // called의 graph를 연결한다.
    SharedPtr<const AnimationGraphBinding> BindCalled(uint32 graph) noexcept {
        auto made = BindData(calledData[graph], Memory());
        CHECK(made);
        return made ? Move(made.Value()) : SharedPtr<const AnimationGraphBinding>();
    }

    // 할당이 실패하면 시험도 실패한다.
    AnimationLayerResult Put(StringView path,
                             SharedPtr<const AnimationGraphBinding> layer) noexcept {
        auto set = graph->SetLayer(N(path), Move(layer));
        CHECK(set);
        return set ? set.Value() : AnimationLayerResult{AnimationLayerStatus::NotFound, Name()};
    }

    bool SetLayer(StringView path, uint32 called) noexcept {
        return Put(path, BindCalled(called)).IsAccepted();
    }

    // 노드의 기본 그래프로 되돌린다.
    bool ResetLayer(StringView path) noexcept {
        return Put(path, {}).IsAccepted();
    }

    AnimationLayerStatus Status(StringView path, uint32 called) noexcept {
        return Put(path, BindCalled(called)).status;
    }

    // 지금 도는 path의 그래프가 called의 graph인지다.
    bool Runs(StringView path, uint32 called) noexcept {
        const AnimationGraphBinding* const found = graph->FindGraph(N(path));
        return found != nullptr && &found->Data() == calledData[called].Get();
    }

    // 표의 파라미터다. TakeGraph 앞에서만 쓴다.
    AnimationValueRef Amount(StringView name = "Amount", float value = 0.0f) noexcept {
        return Float(name, value);
    }

    // 경로의 파라미터를 바꾼 결과다. 성공이면 None이다.
    ErrorCode SetFloat(StringView path, float value) noexcept {
        const auto set =
            graph->SetParameter(N(path), AnimationValueType::Float, Slot::FromFloat(value));
        return set ? ErrorCode::None : set.Error();
    }

    // 없으면 음수다.
    float GetFloat(StringView path) noexcept {
        const auto value = graph->Parameter(N(path), AnimationValueType::Float);
        return value ? value.Value().value.AsFloat() : -1.0f;
    }
};

} // namespace animation_graph_play_test
