#pragma once

#include "RigTestProgram.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigInstance.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <TestSupport/NFailAllocator.h>

namespace rocks::rig_test {

// 인스턴스의 시험이 쓰는 rig다. 계층을 만들고 이벤트마다 할 일을 적은 뒤 Load를 부른다. 할 일은
// action이 step의 번호로 고른다.
struct RigInstanceScene : RigScene {
    using Action = void (*)(RigInstanceScene& scene, RigExecutionContext& context, int32 step);

    static constexpr RigNodePin ActionPins[] = {
        RigExecuteInputPin(),
        RigInputPin("Step", RigValueType::Int),
        RigExecuteOutputPin(),
    };

    static void Act(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                    Span<const RigValueSlot>) noexcept {
        current->action(*current, context, inputs[0].Get<int32>());
    }

    RigInstanceScene() noexcept
        : counting(allocator), nodes(allocator), tables(allocator), rig(counting) {
        current = this;
        RegisterTestNodes(nodes);
        CHECK(nodes.Register(ExecutionNode("Test.Action", ActionPins, &Act), ModuleLease()));
        log = tables.Variable(Text("log"), tables.NumberArray());
    }

    ~RigInstanceScene() noexcept {
        current = nullptr;
    }

    // 이벤트 하나가 step의 일을 한다. 더 적을 것이 있으면 End를 부르기 전에 적는다.
    void Begin(RigEvent event, int32 step, Name name = Name()) noexcept {
        tables.Event(event, name);
        (void)tables.Call("Test.Action", tables.Constant(RigValueType::Int, step));
    }

    void End() noexcept {
        (void)tables.Emit(RigOpcode::End);
    }

    void On(RigEvent event, int32 step, Name name = Name()) noexcept {
        Begin(event, step, name);
        End();
    }

    void AppendCount(StringView key) noexcept {
        const RigOperand count = tables.Work(RigValueType::Float);
        (void)tables.Call(key, count, tables.Work(RigValueType::Bool));
        (void)tables.Call("Test.Append", log, count);
    }

    void Load() noexcept {
        auto program = SharedPtr<RigProgram>::TryMake(allocator, allocator);
        REQUIRE(program);
        REQUIRE(program.Value()->Link(tables.View(), nodes, names));
        auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
        REQUIRE(made);
        REQUIRE(made.Value()->hierarchy.CopyFrom(hierarchy));
        made.Value()->program = Move(program.Value());
        data = Move(made.Value());
    }

    void Mesh(Span<const ControlRigBone> list, Span<const Name> curves = {}) noexcept {
        auto made = ControlRigBones::Create(list, curves, allocator);
        REQUIRE(made);
        bones = Move(made.Value());
    }

    void Start(const ControlRigInstanceOptions& options = {}) noexcept {
        if (!data) {
            Load();
        }

        CHECK(rig.Bind(data, bones, options));
    }

    static RigExecuteInput Input() noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 0.25;
        input.worldSeconds = 7.0;
        input.maxInstructions = 10000;
        return input;
    }

    RigExecuteResult Run(RigEvent event = RigEvent::Forward) noexcept {
        return rig.Execute(event, Input());
    }

    uint32 Find(RigElementKind kind, StringView name) noexcept {
        return rig.Hierarchy().Find(RigElementKey{kind, Text(name)});
    }

    double Float(StringView control) noexcept {
        const uint32 element = Find(RigElementKind::Control, control);
        CHECK(element != NoElement);
        return element == NoElement ? -1.0 : rig.Hierarchy().ControlValue(element).AsFloat();
    }

    Result<void> SetFloat(StringView control, double value) noexcept {
        return rig.SetControlValue(Text(control), RigControlType::Float,
                                   RigControlValue::FromFloat(value));
    }

    // log에 적힌 것이 values와 같으면 참이다. 적힌 것은 지운다.
    template <typename... Numbers>
    static bool TakeLog(ControlRigInstance& from, RigOperand log, Numbers... values) noexcept {
        const double expected[] = {0.0, static_cast<double>(values)...};
        const RigValueSlot written = from.Variable(log.Index());
        const Span<const double> found = written.Values<double>();
        bool isSame = found.Size() == sizeof...(values);
        for (usize index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index] == expected[index + 1];
        }

        written.Clear();
        return isSame;
    }

    static inline RigInstanceScene* current = nullptr;

    // 인스턴스만 쓰는 할당기다.
    test::NFailAllocator counting;
    RigNodeRegistry nodes;
    RigTestTables tables;
    SharedPtr<const ControlRigData> data;
    SharedPtr<const ControlRigBones> bones;
    ControlRigInstance rig;
    RigOperand log;
    Action action = [](RigInstanceScene&, RigExecutionContext&, int32) noexcept {};
    // action이 읽고 쓰는 수다.
    int32 mode = 0;
    int32 calls = 0;
};

// 시험 동안의 로그에서 글을 찾는다. 장면보다 먼저 만든다.
class RigLogCapture final : public RuntimeLogSink {
public:
    RigLogCapture() noexcept : system_(allocator_, Config()), scope_(system_) {
        CHECK(system_.Start());
        CHECK(system_.AddSink(*this));
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        for (Watch& watch : watches_) {
            watch.count += !watch.text.IsEmpty() &&
                                   message.Contains(watch.text, StringComparison::CaseSensitive)
                               ? 1
                               : 0;
        }

        return Result<void>::Success();
    }

    // index번째로 찾을 글이다. 기록이 나기 전에 정한다.
    void Find(uint32 index, StringView text) noexcept {
        watches_[index] = Watch{text, 0};
    }

    // 지금까지 나온 수다.
    uint32 Count(uint32 index) noexcept {
        (void)system_.Pump();
        return watches_[index].count;
    }

private:
    struct Watch {
        StringView text;
        uint32 count = 0;
    };

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    SystemAllocator allocator_;
    LogSystem system_;
    LogInstallScope scope_;
    Watch watches_[4];
};

} // namespace rocks::rig_test
