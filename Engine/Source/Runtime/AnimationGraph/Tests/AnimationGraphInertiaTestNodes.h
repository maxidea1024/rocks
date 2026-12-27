#pragma once

#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>

// 관성 노드와 바로 바꾸는 고르기를 표에 더하는 도우미다(Docs/Design/AnimationGraph 15.8절).
namespace animation_graph_play_test {

inline uint32 AddInertializeNode(PlayScene& scene, uint32 source,
                                 StringView profile = {}) noexcept {
    const uint32 node = scene.t.Pose(AnimationInertializeNodeKey, {source});
    scene.Properties<AnimationInertializeNodeProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteText("boneProfile", profile).IsOk();
    });
    return node;
}

// condition이 참이면 a, 거짓이면 b로 바꾸는 고르기다.
inline uint32 AddBoolSwitchNode(
    PlayScene& scene, uint32 a, uint32 b, AnimationValueRef condition, float secondsToA,
    float secondsToB,
    AnimationSelectTransition transition = AnimationSelectTransition::Inertial) noexcept {
    const uint32 node =
        scene.t.Pose(AnimationSelectByBoolNodeKey, {a, b},
                     {condition, scene.t.Constant(secondsToA), scene.t.Constant(secondsToB)});
    const Array<uint8> blend =
        scene.Record<AnimationSelectBlend>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteEnum("transition", transition).IsOk();
        });
    scene.Properties<AnimationSelectByBoolProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer
            .WriteRecord("blend", GeneratedType<AnimationSelectBlend>::Schema(), blend.View())
            .IsOk();
    });
    return node;
}

} // namespace animation_graph_play_test
