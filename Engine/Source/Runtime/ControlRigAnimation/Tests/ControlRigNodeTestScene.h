#pragma once

#include "../Private/ControlRigDebugView.h"

#include <AnimationGraph/Nodes/AnimationWeightSource.h>
#include <AnimationGraph/Tests/AnimationGraphPlayTestScene.h>
#include <Base/InitializerList.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/RigControlSettings.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/Tests/RigTestProgram.h>
#include <ControlRigAnimation/AnimationControlRigProperties.generated.h>
#include <ControlRigAnimation/AnimationControlRigProperties.h>
#include <ControlRigAnimation/AnimationRigControlPin.generated.h>
#include <ControlRigAnimation/AnimationRigControlPin.h>
#include <ControlRigAnimation/AnimationRigEventRow.generated.h>
#include <ControlRigAnimation/AnimationRigEventRow.h>
#include <ControlRigAnimation/AnimationRigEventType.h>
#include <ControlRigAnimation/AnimationRigVariablePin.generated.h>
#include <ControlRigAnimation/AnimationRigVariablePin.h>
#include <ControlRigAnimation/AnimationRigVariableType.h>
#include <ControlRigAnimation/ControlRigAnimationModule.h>
#include <ControlRigAnimation/ControlRigNodeAsset.h>
#include <ControlRigAnimation/ControlRigNodeKeys.h>

// Control Rig 노드를 손으로 만든 그래프에서 재생하는 시험의 장면이다(Docs/Design/ControlRig
// 11.10절).
namespace control_rig_node_test {

using namespace animation_graph_play_test;
using rig_test::NearTransform;
using rig_test::NoElement;
using rig_test::RigTestTables;

inline constexpr double FrameSeconds = 0.125;
inline constexpr float ClipX = 3.0f;
inline constexpr StringView WeightCurveName = "RigWeight";

inline Transform3d Moved(double x, double y, double z) noexcept {
    return rig_test::At(x, y, z);
}

struct RigNodeOptions {
    AnimationWeightSource weight = AnimationWeightSource::Float;
    bool transfersPose = true;
    bool transfersCurves = true;
    bool resetsToInitial = true;
    bool usesMeshReferencePose = false;
    int32 maxLod = -1;
    // 비면 모두다.
    StringView inputBone;
    StringView outputBone;
};

// 장면의 본은 root, child, tip이다. 클립에서 child는 root의 (3, 10, 0), tip은 child의 (0, 10, 0)에
// 있다. rig는 AddBones로 같은 이름의 본을 가질 수 있고 처음 자세의 child는 (1, 10, 0)이다. 그래프는
// 출력, Control Rig 노드, 클립이다.
//
// 이벤트마다 할 일을 On으로 적으면 action이 step으로 골라 한다. 같은 자료를 여러 인스턴스와 여러
// 스레드가 쓰는 시험의 action은 장면을 바꾸지 않아야 한다.
struct RigNodeScene : PlayScene {
    // 앞 프레임에서 이어지는 상태(memory)는 건너뛰면 0부터다.
    using Action = void (*)(RigNodeScene& scene, RigExecutionContext& context, int32 step,
                            double& memory);

    struct State {
        double value = 0.0;
    };

    static constexpr uint32 RigNode = 1;

    static constexpr RigNodePin ActionPins[] = {
        RigExecuteInputPin(),
        RigInputPin("Step", RigValueType::Int),
        RigExecuteOutputPin(),
    };

    // 받은 값을 seen에 적는다.
    template <RigValueType Type>
    static constexpr RigNodePin SeePins[] = {
        RigExecuteInputPin(),
        RigInputPin("Value", Type),
        RigExecuteOutputPin(),
    };

    static void Act(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                    Span<const RigValueSlot>) noexcept {
        current->action(*current, context, inputs[0].Get<int32>(), context.State<State>().value);
    }

    static void See(RigExecutionContext&, const void*, Span<const RigValueView> inputs,
                    Span<const RigValueSlot>) noexcept {
        current->Keep(inputs[0]);
    }

    RigNodeScene() noexcept
        : rigNodes(Memory()), tables(Memory()), hierarchy(Memory()), builder(hierarchy),
          variables(Memory()), controls(Memory()), events(Memory()), variablePins(Memory()),
          controlPins(Memory()) {
        // 본만 옮기므로 속성은 입력의 값에 남는다.
        checksAttributes = false;
        current = this;
        rig_test::RegisterTestNodes(rigNodes);
        RigNodeType act = rig_test::ExecutionNode("Test.Action", ActionPins, &Act);
        act.stateSize = sizeof(State);
        act.stateAlign = alignof(State);
        CHECK(rigNodes.Register(act, ModuleLease()));
        AddSeen<RigValueType::Bool>("Test.SeeBool");
        AddSeen<RigValueType::Int>("Test.SeeInt");
        AddSeen<RigValueType::Float>("Test.SeeFloat");
        AddSeen<RigValueType::Name>("Test.SeeName");
        AddSeen<RigValueType::Vec2>("Test.SeeVec2");
        AddSeen<RigValueType::Vec3>("Test.SeeVec3");
        AddSeen<RigValueType::Rotator>("Test.SeeRotator");
        AddSeen<RigValueType::Quaternion>("Test.SeeQuaternion");
        AddSeen<RigValueType::Transform>("Test.SeeTransform");
        ready = ready && nodes.Register(ControlRigAnimationNodeType(), ModuleLease()).IsOk() &&
                AddHold(ClipX) && clips.AddCurve(0, "Smile", 0.5f, 0.5f);
    }

    ~RigNodeScene() noexcept {
        current = nullptr;
    }

    // --- rig ---

    void AddBones() noexcept {
        const uint32 root = AddBone("root", NoElement, Moved(0.0, 0.0, 0.0));
        const uint32 child = AddBone("child", root, Moved(1.0, 10.0, 0.0));
        (void)AddBone("tip", child, Moved(0.0, 10.0, 0.0));
    }

    uint32 AddBone(StringView name, uint32 parent, const Transform3d& local) noexcept {
        return Added(builder.AddBone(N(name), parent, local));
    }

    uint32 AddControl(StringView name, RigControlType type, uint32 parent = NoElement) noexcept {
        RigControlSettings settings;
        settings.type = type;
        return Added(builder.AddControl(N(name), parent, settings));
    }

    void AddRigCurve(StringView name) noexcept {
        CHECK(builder.AddCurve(N(name)));
    }

    // 이벤트 하나가 step의 일을 한다. 더 적을 것이 있으면 End를 부르기 전에 적는다.
    void Begin(RigEvent event, int32 step = 0, Name name = Name()) noexcept {
        tables.Event(event, name);
        (void)tables.Call("Test.Action", tables.Constant(RigValueType::Int, step));
    }

    void End() noexcept {
        (void)tables.Emit(RigOpcode::End);
    }

    void On(RigEvent event, int32 step = 0, Name name = Name()) noexcept {
        Begin(event, step, name);
        End();
    }

    // rig의 자료를 노드의 에셋으로 넣는다. isReadable이 거짓이면 읽지 못한 rig다.
    void AddRig(bool isReadable = true) noexcept {
        AddRig(isReadable ? MakeRig() : SharedPtr<const ControlRigData>());
    }

    void AddRig(const SharedPtr<const ControlRigData>& data) noexcept {
        auto asset = SharedPtr<ControlRigNodeAsset>::TryMake(Memory(), data);
        REQUIRE(asset);
        REQUIRE(nodeAssets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(asset.Value()))));
    }

    SharedPtr<const ControlRigData> MakeRig() noexcept {
        using Data = SharedPtr<const ControlRigData>;
        auto program = SharedPtr<RigProgram>::TryMake(Memory(), Memory());
        auto made = SharedPtr<ControlRigData>::TryMake(Memory(), Memory());
        if (!Must(program && made) ||
            !Must(program.Value()->Link(tables.View(), rigNodes, clips.names).IsOk()) ||
            !Must(made.Value()->hierarchy.CopyFrom(hierarchy).IsOk())) {
            return Data();
        }

        for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
            if (hierarchy.Kind(element) == RigElementKind::Bone) {
                CHECK(made.Value()->skeletonBones.TryPushBack(element));
            }
        }

        made.Value()->program = Move(program.Value());
        return Data(Move(made.Value()));
    }

    // --- 노드의 속성 ---

    void VariablePin(StringView name, AnimationRigVariableType type,
                     std::initializer_list<AnimationValueRef> inputs,
                     bool rebuildsRig = false) noexcept {
        CHECK(variables.TryPushBack(
            Record<AnimationRigVariablePin>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", name) && writer.WriteEnum("type", type) &&
                       writer.WriteBool("rebuildsRig", rebuildsRig);
            })));
        CHECK(variablePins.TryAppend(Span<const AnimationValueRef>(inputs.begin(), inputs.size())));
    }

    void ControlPin(StringView name, RigControlType type,
                    std::initializer_list<AnimationValueRef> inputs) noexcept {
        CHECK(controls.TryPushBack(
            Record<AnimationRigControlPin>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", name) && writer.WriteEnum("type", type);
            })));
        CHECK(controlPins.TryAppend(Span<const AnimationValueRef>(inputs.begin(), inputs.size())));
    }

    void EventRow(AnimationRigEventType event, StringView name = StringView()) noexcept {
        CHECK(events.TryPushBack(
            Record<AnimationRigEventRow>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteEnum("event", event) && writer.WriteText("name", name);
            })));
    }

    Array<uint8> PropertyRecord(const RigNodeOptions& options = {}) noexcept {
        const Array<uint8> weight =
            Record<AnimationWeightInput>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteEnum("source", options.weight) &&
                       writer.WriteText("curveName", WeightCurveName);
            });
        return Record<AnimationControlRigProperties>([&](NodePropertyWriter& writer) noexcept {
            const auto bones = [&](StringView field, StringView name) noexcept {
                return name.IsEmpty() ||
                       writer.WriteTextArray(field, Span<const StringView>(&name, 1)).IsOk();
            };
            return writer.WriteGuid("rig", NodeAssetGuid(0)) &&
                   writer.WriteRecord("weight", GeneratedType<AnimationWeightInput>::Schema(),
                                      weight.View()) &&
                   writer.WriteRecordArray("variables",
                                           GeneratedType<AnimationRigVariablePin>::Schema(),
                                           variables.View()) &&
                   writer.WriteRecordArray("controls",
                                           GeneratedType<AnimationRigControlPin>::Schema(),
                                           controls.View()) &&
                   writer.WriteRecordArray("events", GeneratedType<AnimationRigEventRow>::Schema(),
                                           events.View()) &&
                   writer.WriteBool("transfersPose", options.transfersPose) &&
                   writer.WriteBool("transfersCurves", options.transfersCurves) &&
                   writer.WriteBool("resetsToInitial", options.resetsToInitial) &&
                   bones("inputBones", options.inputBone) &&
                   bones("outputBones", options.outputBone) &&
                   writer.WriteBool("usesMeshReferencePose", options.usesMeshReferencePose) &&
                   writer.WriteInteger("maxLod", options.maxLod);
        });
    }

    // 출력, Control Rig 노드, 클립을 놓는다. 가중이 커브면 weight를 쓰지 않는다.
    void Place(const RigNodeOptions& options, AnimationValueRef weight) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {RigNode});
        AddNode(options, weight, RigNode + 1);
        (void)PlayClip(0);
    }

    // input의 pose를 받는 노드 하나를 놓는다.
    void AddNode(const RigNodeOptions& options, AnimationValueRef weight, uint32 input) noexcept {
        (void)t.Pose(ControlRigNodeKey, {input});
        Array<AnimationValueRef>& inputs = t.tables.valueInputs;
        const usize first = inputs.Size();
        if (options.weight != AnimationWeightSource::Curve) {
            CHECK(inputs.TryPushBack(weight));
        }

        CHECK(inputs.TryAppend(variablePins.View()) && inputs.TryAppend(controlPins.View()));
        t.tables.poses.Last().inputs = {static_cast<uint32>(first),
                                        static_cast<uint32>(inputs.Size() - first)};
        t.tables.poses.Last().properties = t.Append(PropertyRecord(options));
    }

    // 가중 1로 놓고 시작한다. rig를 아직 넣지 않았으면 넣는다.
    bool StartRig(const RigNodeOptions& options = {}) noexcept {
        return StartRig(options, t.Constant(1.0f));
    }

    bool StartRig(const RigNodeOptions& options, AnimationValueRef weight) noexcept {
        if (nodeAssets.IsEmpty()) {
            AddRig();
        }

        Place(options, weight);
        return Start();
    }

    // --- 재생 ---

    AnimationGraphStep Step(double seconds = FrameSeconds, int32 lod = 0) noexcept {
        worldSeconds += seconds;
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        step.worldSeconds = worldSeconds;
        step.worldDeltaSeconds = seconds;
        step.lod = lod;
        return step;
    }

    bool EvaluateWith(const AnimationGraphEvaluation& options) noexcept {
        return graph->Evaluate(clips.required, pose, poseChannels, options).IsOk();
    }

    // 갱신하고 평가한다.
    bool Frame(double seconds = FrameSeconds, int32 lod = 0) noexcept {
        return Update(Step(seconds, lod)) && Evaluate();
    }

    // 묻기만 한다. 결과는 pose와 poseChannels다.
    bool Ask(AnimationGraphEvaluation options = {}) noexcept {
        options.isQuery = true;
        return EvaluateWith(options);
    }

    Vec3 Local(uint16 bone) const noexcept {
        return pose.Local()[bone].translation;
    }

    bool IsAt(uint16 bone, float x, float y, float z) const noexcept {
        return (Local(bone) - Vec3(x, y, z)).Length() < PlayTolerance;
    }

    // 세 본이 모두 클립의 자리에 있는지다. 비트까지 같아야 한다.
    bool IsClip() const noexcept {
        return Local(Root) == Vec3(0.0f, 0.0f, 0.0f) && Local(Child) == Vec3(ClipX, 10.0f, 0.0f) &&
               Local(Tip) == Vec3(0.0f, 10.0f, 0.0f);
    }

    // 노드가 디버그 표시에 보이는 것이다.
    ControlRigDebugView Shown() const noexcept {
        ControlRigDebugView shown;
        uint32 count = 0;
        graph->ForEachDebugView<ControlRigDebugView>([&](const ControlRigDebugView& view) noexcept {
            shown = view;
            ++count;
        });
        CHECK(count == 1);
        return shown;
    }

    // 마지막 평가에서 쉰 까닭이다. 돌았으면 빈 글이다.
    StringView Rest() const noexcept {
        const char* const reason = Shown().restReason;
        return reason != nullptr ? StringView(reason) : StringView();
    }

    // --- 할 일이 쓰는 것 ---

    uint32 Find(const RigHierarchy& rig, RigElementKind kind, StringView name) noexcept {
        const uint32 element = rig.Find(RigElementKey{kind, N(name)});
        CHECK(element != NoElement);
        return element;
    }

    // 본을 부모 기준으로 옮긴다.
    void Move3(RigExecutionContext& context, StringView bone, const Vec3d& by) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const uint32 element = Find(rig, RigElementKind::Bone, bone);
        Transform3d local = rig.Transform(element, RigSpace::Local);
        local.translation = local.translation + by;
        CHECK(rig.SetTransform(element, local, RigSpace::Local));
    }

    static inline RigNodeScene* current = nullptr;

    RigNodeRegistry rigNodes;
    RigTestTables tables;
    RigHierarchy hierarchy;
    RigHierarchyBuilder builder;
    Action action = [](RigNodeScene&, RigExecutionContext&, int32, double&) noexcept {};
    Array<Array<uint8>> variables;
    Array<Array<uint8>> controls;
    Array<Array<uint8>> events;
    Array<AnimationValueRef> variablePins;
    Array<AnimationValueRef> controlPins;
    double worldSeconds = 0.0;
    // 마지막으로 본 값이다. 회전은 쿼터니언, 변환은 seenTransform이다.
    Vec3d seen;
    Name seenName;
    Quatd seenRotation;
    Transform3d seenTransform;
    // action이 읽고 쓰는 수다.
    int32 mode = 0;
    int32 calls = 0;

private:
    static uint32 Added(const Result<uint32>& added) noexcept {
        CHECK(added);
        return added ? added.Value() : 0;
    }

    template <RigValueType Type>
    void AddSeen(StringView key) noexcept {
        CHECK(rigNodes.Register(rig_test::ExecutionNode(key, SeePins<Type>, &See), ModuleLease()));
    }

    void Keep(const RigValueView& value) noexcept {
        switch (value.Type()) {
        case RigValueType::Bool:
            seen = Vec3d(value.Get<bool>() ? 1.0 : 0.0, 0.0, 0.0);
            return;
        case RigValueType::Int:
            seen = Vec3d(value.Get<int32>(), 0.0, 0.0);
            return;
        case RigValueType::Float:
            seen = Vec3d(value.Get<double>(), 0.0, 0.0);
            return;
        case RigValueType::Name:
            seenName = value.Get<Name>();
            return;
        case RigValueType::Vec2:
            seen = Vec3d(value.Get<Vec2d>().x, value.Get<Vec2d>().y, 0.0);
            return;
        case RigValueType::Vec3:
            seen = value.Get<Vec3d>();
            return;
        case RigValueType::Rotator:
            seenRotation = value.Get<Rotator<double>>().ToQuaternion();
            return;
        case RigValueType::Quaternion:
            seenRotation = value.Get<Quatd>();
            return;
        case RigValueType::Transform:
            seenTransform = value.Get<Transform3d>();
            return;
        default:
            CHECK(false);
            return;
        }
    }
};

} // namespace control_rig_node_test
