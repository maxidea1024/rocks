#pragma once

#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>

// 그래프가 그래프를 부르는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 19.11절).
namespace animation_graph_play_test {

// 부르는 노드의 pose 핀 하나와 거기에 이은 노드다.
struct CallInput {
    StringView name;
    uint32 pose = 0;
};

// 부르는 노드의 값 핀 하나와 거기에 이은 값이다.
struct CallValue {
    StringView name;
    AnimationValueType type = AnimationValueType::Float;
    AnimationValueRef value;
};

// Layer 노드에만 있는 설정이다.
struct LayerOptions {
    float blendDuration = 0.0f;
    StringView blendProfile;
};

// 안쪽 그래프부터 표를 채우고 TakeGraph로 떼어 낸 뒤, 바깥 그래프에서 CallGraph로 부른다.
struct CallScene : MachineScene {
    uint32 InputPose(StringView name) noexcept {
        const uint32 node = t.Pose(AnimationInputPoseNodeKey, {});
        Properties<AnimationInputPoseProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", name).IsOk();
        });
        return node;
    }

    // 지금까지 채운 표를 불린 그래프로 떼어 내고 빈 표로 다시 시작한다. 그 번호를 돌려준다.
    // 파라미터의 지금 값이 기본값이 된다.
    uint32 TakeGraph() noexcept {
        for (usize index = 0; index < values.Size(); ++index) {
            AnimationGraphValue& value = t.tables.parameters[index].defaultValue;
            if (t.tables.parameters[index].type == AnimationValueType::Bool) {
                value.boolValue = values[index].AsBool();
            } else {
                value.x = values[index].AsFloat();
            }
        }

        CalledGraphTables taken(Memory());
        taken.tables = Move(t.tables);
        taken.graphs = Move(graphs);
        CHECK(called.TryPushBack(Move(taken)));
        t.tables = AnimationProgramTables(Memory());
        graphs = Array<uint32>(Memory());
        values.Clear();
        always = ConstantBool(t, true);
        ClearMachine();
        return static_cast<uint32>(called.Size() - 1);
    }

    // 다음 상태 기계를 처음부터 채운다.
    void ClearMachine() noexcept {
        machine.states.Clear();
        machine.transitions.Clear();
        machine.modes.Clear();
        machine.edges.Clear();
        stateClips.Clear();
    }

    uint32 CallGraph(uint32 graph, StringView name, std::initializer_list<CallInput> inputs = {},
                     std::initializer_list<CallValue> parameters = {},
                     std::initializer_list<uint32> required = {}) noexcept {
        return AddCall<AnimationCallGraphProperties>(
            AnimationCallGraphNodeKey, graph, name, inputs, parameters, required,
            [](NodePropertyWriter&) noexcept { return true; });
    }

    // 기본 그래프가 graph인 레이어다.
    uint32 Layer(uint32 graph, StringView name, std::initializer_list<CallInput> inputs = {},
                 std::initializer_list<CallValue> parameters = {},
                 const LayerOptions& options = {}) noexcept {
        return AddCall<AnimationLayerProperties>(
            AnimationLayerNodeKey, graph, name, inputs, parameters, {},
            [&](NodePropertyWriter& writer) noexcept {
                return writer.WriteFloat("blendDuration", options.blendDuration) &&
                       writer.WriteText("blendProfile", options.blendProfile);
            });
    }

    template <typename T, typename WriteOptions>
    uint32 AddCall(StringView key, uint32 graph, StringView name,
                   std::initializer_list<CallInput> inputs,
                   std::initializer_list<CallValue> parameters,
                   std::initializer_list<uint32> required, WriteOptions writeOptions) noexcept {
        if (!graphs.Contains(graph)) {
            CHECK(graphs.TryPushBack(graph));
        }

        const uint32 node = t.Pose(key, {}, {}, required);
        AnimationProgramPose& pose = t.tables.poses.Last();
        Array<StringView> names(Memory());
        Array<Array<uint8>> records(Memory());
        for (const CallInput& input : inputs) {
            CHECK(t.tables.poseInputs.TryPushBack(input.pose) && names.TryPushBack(input.name));
            ++pose.poses.count;
        }

        for (const CallValue& parameter : parameters) {
            CHECK(t.tables.valueInputs.TryPushBack(parameter.value));
            ++pose.inputs.count;
            CHECK(records.TryPushBack(
                Record<AnimationCallParameter>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", parameter.name) &&
                           writer.WriteEnum("type", parameter.type);
                })));
        }

        Properties<T>([&](NodePropertyWriter& writer) noexcept {
            return writeOptions(writer) && writer.WriteText("name", name) &&
                   writer.WriteGuid("graph", GraphGuid(graph)) &&
                   writer.WriteTextArray("inputs", names.View()) &&
                   writer.WriteRecordArray("parameters",
                                           GeneratedType<AnimationCallParameter>::Schema(),
                                           records.View());
        });
        return node;
    }

    // 입력 하나를 그대로 내는 그래프다.
    uint32 TakePassGraph(StringView input = "Base") noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)InputPose(input);
        return TakeGraph();
    }

    // 클립 하나를 재생하는 그래프다.
    uint32 TakeClipGraph(uint32 clip, const PlayOptions& options = {}) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)PlayClip(clip, options);
        return TakeGraph();
    }
};

} // namespace animation_graph_play_test
