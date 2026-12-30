#pragma once

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/Nodes/AnimationNodeEasing.h>
#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <Core/Result.h>

namespace rocks {

class AnimationUpdateContext;

} // namespace rocks

// 섞는 가중의 입력이다(Docs/Design/AnimationGraph 14.9절). 둘 섞기와 가산 더하기가 함께 쓴다.
namespace rocks::animation_nodes {

struct WeightSettings {
    AnimationWeightInput input;
    // Bool의 곡선이다. input의 easing과 customCurve 대신 쓴다.
    EasingSettings easing;
};

// 속성 weight를 읽는다. 오류: 필드 오류, 유한하지 않은 수, Curve인데 이름이 없음.
ROCKS_ANIMATIONGRAPH_API Result<void> ReadWeight(AnimationSettingsReader& reader,
                                                 WeightSettings& out) noexcept;

// 속성 weight의 source에 맞는 핀(Weight, Enabled, 없음)을 더한다. 핀은 노드의 값 입력 가운데
// 처음이다.
ROCKS_ANIMATIONGRAPH_API Result<void> DescribeWeightPin(nodegraph::NodePropertyReader& properties,
                                                        float defaultWeight,
                                                        AnimationNodePinList& pins) noexcept;

ROCKS_ANIMATIONGRAPH_API Result<void>
CollectWeightReference(nodegraph::NodePropertyReader& properties,
                       AnimationReferenceSink& references) noexcept;

// 가중의 상태다. 부드럽게 따라가기와 참·거짓의 섞기가 갱신을 넘어 이어진다.
class NodeWeight {
public:
    void Reset() noexcept {
        *this = NodeWeight();
    }

    // 이번 갱신의 가중(0–1)이다. 갱신마다 한 번 부른다.
    ROCKS_ANIMATIONGRAPH_API float Update(AnimationUpdateContext& context,
                                          const WeightSettings& settings) noexcept;

private:
    // 자르기 전의 가중이다.
    float FollowValue(AnimationUpdateContext& context, const AnimationWeightInput& input,
                      float value) noexcept;
    float BlendSwitch(AnimationUpdateContext& context, const WeightSettings& settings,
                      bool enabled) noexcept;

    // 처음 갱신은 기다리지 않고 바로 목표가 된다.
    bool started_ = false;
    bool enabled_ = false;
    float value_ = 0.0f;
    // 참·거짓이 마지막으로 바뀐 순간의 가중, 그 뒤 흐른 시간, 걸리는 시간(초)이다.
    float from_ = 0.0f;
    double elapsed_ = 0.0;
    double duration_ = 0.0;
};

} // namespace rocks::animation_nodes
