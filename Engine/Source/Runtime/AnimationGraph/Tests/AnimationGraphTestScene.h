#pragma once

#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/AnimationProgramTables.h>
#include <AnimationGraph/AnimationValueContext.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AnimationGraph 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 13.13절): 엔진 노드를 등록한
// 등록표, 이름 pool, 프로그램의 표를 손으로 만드는 도우미. 컴파일러를 거치지 않는다.
namespace animation_graph_test {

using namespace rocks;

using Slot = AnimationValueSlot;

struct GraphTestEnv {
    GraphTestEnv() noexcept : names(allocator), nodes(allocator) {
        ready = names.Initialize().IsOk() && RegisterBuiltInAnimationNodes(nodes).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // 노드 하나를 계산한다. 출력은 넷까지다.
    struct Outcome {
        Slot values[4];
        bool invalid = false;
    };

    Outcome Evaluate(StringView key, std::initializer_list<Slot> inputs,
                     const void* settings = nullptr) noexcept {
        const RegisteredAnimationNode* node = nodes.Find(key);
        if (node == nullptr || node->type.evaluate == nullptr) {
            platform::Fatal("Animation graph test node is missing");
        }

        uint32 inputCount = 0;
        uint32 outputCount = 0;
        for (const AnimationNodePin& pin : node->type.pins) {
            ++(pin.input ? inputCount : outputCount);
        }

        Outcome outcome;
        CHECK(inputs.size() == inputCount && outputCount <= 4);
        AnimationValueContext context;
        node->type.evaluate(context, settings, Span<const Slot>(inputs.begin(), inputs.size()),
                            Span<Slot>(outcome.values, outputCount));
        outcome.invalid = context.HasInvalid();
        return outcome;
    }

    float Float(StringView key, std::initializer_list<Slot> inputs) noexcept {
        return Evaluate(key, inputs).values[0].AsFloat();
    }

    int32 Int(StringView key, std::initializer_list<Slot> inputs) noexcept {
        return Evaluate(key, inputs).values[0].AsInt();
    }

    bool Bool(StringView key, std::initializer_list<Slot> inputs) noexcept {
        return Evaluate(key, inputs).values[0].AsBool();
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationNodeRegistry nodes;
    bool ready = false;
};

// 프로그램의 표를 차례로 채운다.
struct TableBuilder {
    explicit TableBuilder(Allocator& allocator) noexcept : memory(allocator), tables(allocator) {
    }

    uint32 NodeType(StringView key, uint32 version = 1) noexcept {
        for (uint32 index = 0; index < tables.nodeTypes.Size(); ++index) {
            if (tables.nodeTypes[index].key == key) {
                return index;
            }
        }

        CHECK(tables.nodeTypes.TryPushBack(AnimationProgramNodeType{key, version}));
        return static_cast<uint32>(tables.nodeTypes.Size() - 1);
    }

    AnimationValueRef Constant(float value) noexcept {
        AnimationProgramConstant constant;
        constant.type = AnimationValueType::Float;
        constant.value.x = value;
        CHECK(tables.constants.TryPushBack(constant));
        return AnimationValueRef::Make(AnimationValueTable::Constant,
                                       static_cast<uint32>(tables.constants.Size() - 1));
    }

    AnimationValueRef Parameter(Name name, float value) noexcept {
        AnimationProgramParameter parameter;
        parameter.name = name;
        parameter.defaultValue.x = value;
        CHECK(tables.parameters.TryPushBack(parameter));
        return AnimationValueRef::Make(AnimationValueTable::Parameter,
                                       static_cast<uint32>(tables.parameters.Size() - 1));
    }

    AnimationProgramRange Inputs(std::initializer_list<AnimationValueRef> inputs) noexcept {
        return InputsOf(Span<const AnimationValueRef>(inputs.begin(), inputs.size()));
    }

    // 수가 실행 중에 정해지는 입력이다.
    AnimationProgramRange InputsOf(Span<const AnimationValueRef> inputs) noexcept {
        AnimationProgramRange range{static_cast<uint32>(tables.valueInputs.Size()),
                                    static_cast<uint32>(inputs.Size())};
        CHECK(tables.valueInputs.TryAppend(inputs));
        return range;
    }

    // 결과 자리의 번호는 명령의 출력 수에 따라 다르므로 부르는 쪽이 안다.
    uint32 Command(StringView key, std::initializer_list<AnimationValueRef> inputs) noexcept {
        AnimationProgramCommand command;
        command.nodeType = NodeType(key);
        command.inputs = Inputs(inputs);
        CHECK(tables.commands.TryPushBack(command));
        return static_cast<uint32>(tables.commands.Size() - 1);
    }

    static AnimationValueRef Result(uint32 slot) noexcept {
        return AnimationValueRef::Make(AnimationValueTable::Result, slot);
    }

    uint32 Pose(StringView key, std::initializer_list<uint32> poses,
                std::initializer_list<AnimationValueRef> inputs = {},
                std::initializer_list<uint32> required = {},
                AnimationPoseSpace space = AnimationPoseSpace::Pose) noexcept {
        AnimationProgramPose pose;
        pose.nodeType = NodeType(key);
        pose.poses = {static_cast<uint32>(tables.poseInputs.Size()),
                      static_cast<uint32>(poses.size())};
        CHECK(tables.poseInputs.TryAppend(Span<const uint32>(poses.begin(), poses.size())));
        pose.inputs = Inputs(inputs);
        pose.required = {static_cast<uint32>(tables.requiredCommands.Size()),
                         static_cast<uint32>(required.size())};
        CHECK(tables.requiredCommands.TryAppend(
            Span<const uint32>(required.begin(), required.size())));
        pose.space = space;
        CHECK(tables.poses.TryPushBack(pose));
        return static_cast<uint32>(tables.poses.Size() - 1);
    }

    // write가 채운 속성 struct 하나의 Record다. 원소가 상한을 넘는 자료를 읽는 것도 시험하도록
    // 배열에 쓸 때의 상한은 푼다.
    template <typename T, typename Write>
    Array<uint8> Record(Write write) noexcept {
        TypeSchema schema = GeneratedType<T>::Schema();
        Array<FieldSchema> fields(memory);
        CHECK(fields.TryAppend(schema.fields));
        for (FieldSchema& field : fields) {
            if (field.value.kind == ValueKind::Array) {
                field.maxElements = MaxArrayElements;
            }
        }

        schema.fields = fields.View();
        nodegraph::NodePropertyWriter writer(memory, schema);
        CHECK(write(writer));
        auto bytes = writer.Finish();
        if (!bytes) {
            platform::Fatal("Animation graph test properties were not written");
        }

        return Move(bytes.Value());
    }

    // 마지막에 더한 pose 노드의 속성이다.
    template <typename T, typename Write>
    void Properties(Write write) noexcept {
        tables.poses.Last().properties = Append(Record<T>(write));
    }

    // 마지막에 더한 값 노드의 속성이다.
    template <typename T, typename Write>
    void CommandProperties(Write write) noexcept {
        tables.commands.Last().properties = Append(Record<T>(write));
    }

    AnimationProgramRange Append(const Array<uint8>& record) noexcept {
        const AnimationProgramRange range{static_cast<uint32>(tables.properties.Size()),
                                          static_cast<uint32>(record.Size())};
        CHECK(tables.properties.TryAppend(record.View()));
        return range;
    }

    Allocator& memory;
    AnimationProgramTables tables;
};

// 출력 <- 두 자세 섞기(기준 자세 둘, 무게 = (Speed + 2) * 3)인 표다.
struct WeightedBlendTables : TableBuilder {
    explicit WeightedBlendTables(GraphTestEnv& env) noexcept : TableBuilder(env.allocator) {
        const AnimationValueRef speed = Parameter(env.Intern("Speed"), 0.5f);
        const uint32 sum = Command("Animation.Add.Float", {speed, Constant(2.0f)});
        const uint32 product = Command("Animation.Multiply.Float", {Result(sum), Constant(3.0f)});
        (void)Pose(AnimationOutputNodeKey, {1});
        (void)Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {Result(product)}, {sum, product});
        (void)Pose(AnimationReferencePoseNodeKey, {});
        (void)Pose(AnimationReferencePoseNodeKey, {});
    }
};

} // namespace animation_graph_test
