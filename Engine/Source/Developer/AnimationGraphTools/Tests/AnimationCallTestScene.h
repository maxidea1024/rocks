#pragma once

#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>

// 그래프를 부르는 문서를 만드는 시험 도우미다(Docs/Design/AnimationGraph 19.2절).
namespace animation_graph_tools_test {

// 부르는 노드의 출력 핀 이름이다.
inline constexpr StringView CallOutputPin = "/Pose";
inline constexpr Guid CalledGraphId{0x414e494d43414c4cull, 1};
inline constexpr Guid OtherCalledGraphId{0x414e494d43414c4cull, 2};

// 부르는 노드의 핀이 될 파라미터다.
struct CallPin {
    StringView name;
    AnimationValueType type = AnimationValueType::Float;
};

// 부르는 노드의 속성이다. 비운 name은 "Call"이다.
inline Array<uint8> CallOf(ToolsEnv& env, Guid graph, Span<const StringView> inputs = {},
                           Span<const CallPin> parameters = {}, StringView name = "Call") noexcept {
    AnimationCallGraphProperties properties(env.Memory());
    properties.name = name.IsEmpty() ? Name() : env.N(name);
    properties.graph = {graph};
    for (const StringView input : inputs) {
        CHECK(properties.inputs.TryPushBack(env.N(input)));
    }

    for (const CallPin& pin : parameters) {
        AnimationCallParameter parameter;
        parameter.name = env.N(pin.name);
        parameter.type = pin.type;
        CHECK(properties.parameters.TryPushBack(parameter));
    }

    return env.Save(properties);
}

inline Array<uint8> InputPoseName(ToolsEnv& env, StringView name) noexcept {
    AnimationInputPoseProperties properties;
    properties.name = name.IsEmpty() ? Name() : env.N(name);
    return env.Save(properties);
}

// 불린 그래프의 서명을 손으로 준 문서다. 서명은 CalledGraphId의 것이고, 처음에는 비어 있다.
struct CallDocument : MachineDocument {
    explicit CallDocument(ToolsEnv& environment, bool sameSkeleton = true) noexcept
        : MachineDocument(environment), signature(environment.Memory()) {
        AddCalled(CalledGraphId, signature, sameSkeleton);
    }

    void AddCalled(Guid id, const AnimationGraphSignature& called,
                   bool sameSkeleton = true) noexcept {
        AnimationGraphAssetInfo info;
        info.reference = {AnimationReferenceKind::Graph, id};
        info.sameSkeleton = sameSkeleton;
        info.signature = &called;
        CHECK(assets.TryPushBack(info));
    }

    void Takes(StringView input) noexcept {
        CHECK(signature.inputs.TryPushBack(env.N(input)));
    }

    void TakesValue(StringView name, AnimationValueType type) noexcept {
        CHECK(signature.parameters.TryPushBack(AnimationCallValue{env.N(name), type}));
    }

    // 주 그래프의 결과가 부르는 노드를 읽는다. 입력마다 기준 자세를 잇는다.
    Guid ShowCall(Span<const StringView> inputs = {}, Span<const CallPin> parameters = {},
                  Guid graph = CalledGraphId, StringView name = "Call") noexcept {
        const Guid call =
            Add(AnimationCallGraphNodeKey, CallOf(env, graph, inputs, parameters, name));
        for (const StringView input : inputs) {
            Connect(Add(AnimationReferencePoseNodeKey), "Pose", call, input);
        }

        Connect(call, CallOutputPin, Add(AnimationOutputNodeKey), "Result");
        return call;
    }

    bool IsQuiet() noexcept {
        return Compile().IsOk() && diagnostics.items.IsEmpty() && Load();
    }

    // 컴파일이 실패하고 진단이 code 하나뿐이며 pin을 가리키는지다.
    bool FailsAt(Code code, Guid node, StringView pin) noexcept {
        return FailsOnlyWith(code, node) && diagnostics.items[0].pin == env.N(pin);
    }

    AnimationGraphSignature signature;
};

} // namespace animation_graph_tools_test
