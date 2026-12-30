#include "RigTestProgram.h"

#include <ControlRig/RigProgramLimits.h>
#include <Core/Memory/DebugAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_program_link_tests_file {

namespace {

// 명령의 종류를 모두 쓰는 올바른 프로그램이다. 시험은 표의 수를 하나씩 틀리게 한다.
struct LinkScene : RigProgramScene {
    LinkScene() noexcept : properties(SumProperties(1, "wrist")) {
        RigTestTables& t = tables;
        flag = t.Variable(Text("flag"), t.Constant(RigValueType::Bool, 1));
        count = t.Variable(Text("count"), t.Constant(RigValueType::Int, 2), true);
        number = t.Work(RigValueType::Float);
        index = t.Work(RigValueType::Int);
        element = t.Work(RigValueType::Float);
        place = t.Work(RigValueType::Vec3);
        t.Event(RigEvent::Named, Text("step"));
        sumNode = t.CallNode(t.Node("Test.Sum", RigValueType::Float, properties.View()), number,
                             t.Work(RigValueType::Name), t.Number(1.0));
        (void)t.Emit(RigOpcode::End);
        t.Event(RigEvent::Forward);
        skip = t.JumpIfFalse(flag);
        passNode = t.CallNode(t.Node("Test.Pass", RigValueType::Vec3),
                              t.Constant(RigValueType::Vec3, 1, 2, 3), place);
        copy = t.Next();
        t.Copy(place, number, RigValueComponent::Y);
        t.PatchJump(skip);
        outerLoop = t.BeginLoop(count, index, number);
        innerLoop = t.BeginLoop(t.NumberArray(1.0, 2.0), RigOperand(), RigOperand(), element);
        (void)t.Call("Test.Count", t.Work(RigValueType::Float), t.Work(RigValueType::Bool));
        innerSkip = t.JumpIfFalse(flag);
        (void)t.Emit(RigOpcode::LoopContinue);
        t.PatchJump(innerSkip);
        exit = t.Emit(RigOpcode::LoopExit);
        t.EndLoop(innerLoop);
        t.EndLoop(outerLoop);
        CHECK(t.operands.TryPushBack(count));
        table = t.Emit(RigOpcode::JumpTable, static_cast<uint32>(t.operands.Size() - 1), 0, 2);
        CHECK(t.jumps.TryPushBack(RigProgramJump{1, t.Next()}));
        CHECK(t.jumps.TryPushBack(RigProgramJump{2, t.Next() + 1}));
        call = t.Emit(RigOpcode::CallEvent, 0);
        Append(number);
        (void)t.Emit(RigOpcode::End);
    }

    Array<uint8> properties;
    RigOperand flag;
    RigOperand count;
    RigOperand number;
    RigOperand index;
    RigOperand element;
    RigOperand place;
    uint32 sumNode = 0;
    uint32 passNode = 0;
    uint32 skip = 0;
    uint32 copy = 0;
    uint32 outerLoop = 0;
    uint32 innerLoop = 0;
    uint32 innerSkip = 0;
    uint32 exit = 0;
    uint32 table = 0;
    uint32 call = 0;
};

// 표를 change로 바꾼 뒤 연결한 결과다.
template <typename Change>
ErrorCode LinkChanged(Change change) noexcept {
    LinkScene scene;
    change(scene, scene.tables);
    return scene.Link();
}

template <typename Change>
bool IsCorrupt(Change change) noexcept {
    return LinkChanged(change) == ErrorCode::CorruptData;
}

using T = RigTestTables;

} // namespace

TEST(RigProgramLink_AcceptsAValidProgram) {
    LinkScene scene;
    CHECK(scene.Link() == ErrorCode::None);
    scene.Start();
    const RigExecuteResult result = scene.Run();
    CHECK(result.isComplete && result.failureCount == 0);
    CHECK(scene.program.Events().Size() == 2 && scene.program.NodeCount() == 4);
    RigProgram empty(scene.allocator);
    CHECK(empty.Link(RigProgramTables(), scene.nodes, scene.names));
    CHECK(empty.IsLinked() && empty.Events().IsEmpty());
}

TEST(RigProgramLink_ChecksConstants) {
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.constants[0].type = static_cast<RigValueType>(RigValueTypeCount);
    }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.constants[1].count = 2; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.constants[1].count = 0; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.constants[1].firstNumber = static_cast<uint32>(t.numbers.Size());
    }));
    CHECK(IsCorrupt(
        [](LinkScene&, T& t) noexcept { t.constants[1].firstNumber = RigProgram::NoIndex; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.constants[0].count = RigNodeContext::MaxArrayCount + 1;
    }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.constants[0].count = 60000; }));
    // 자세는 수로 적을 수 없다. 배열은 비어 있어야 한다.
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        (void)t.AddConstant(RigValueType::PoseItem, true, 1, Span<const double>());
    }));
    CHECK(!IsCorrupt([](LinkScene&, T& t) noexcept {
        (void)t.AddConstant(RigValueType::PoseItem, true, 0, Span<const double>());
        (void)t.AddConstant(RigValueType::PoseItem, false, 1, Span<const double>());
    }));
    // Bool에 0.5다.
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.numbers[0] = 0.5; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        (void)t.NameConstant(s.Text("a"));
        t.numbers.Last() = 1.0;
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        (void)t.Element(RigElementKind::Bone, s.Text("a"));
        t.numbers[t.numbers.Size() - 2] = RigElementKeyKindCount;
    }));
    CHECK(IsCorrupt(
        [](LinkScene&, T& t) noexcept { (void)t.Constant(RigValueType::Quaternion, 0, 0, 0, 0); }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        (void)t.NumberArray(1.0, platform::PlatformMath::Infinity<double>());
    }));
}

TEST(RigProgramLink_ChecksWorksAndVariables) {
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.works[0].type = static_cast<RigValueType>(RigValueTypeCount);
    }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.variables[1].name = Name(); }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.variables[1].name = t.variables[0].name; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.variables[1].initial = static_cast<uint32>(t.constants.Size());
    }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.variables[1].type = RigValueType::Int; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.variables[1].isArray = true; }));
}

TEST(RigProgramLink_ChecksEvents) {
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.events.Clear(); }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.events[0].firstInstruction = 1; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.events[1].firstInstruction = 0; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.events[1].firstInstruction = 1; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.events[1].firstInstruction = static_cast<uint32>(t.instructions.Size());
    }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.events[1].event = static_cast<RigEvent>(RigEventCount);
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.events[1].name = s.Text("extra"); }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.events[0].name = Name(); }));
    // 같은 이벤트가 둘이다.
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.events[1] = {RigEvent::Named, t.events[0].name, t.events[1].firstInstruction};
    }));
    CHECK(LinkChanged([](LinkScene& s, T& t) noexcept {
              t.events[1] = {RigEvent::Named, s.Text("other"), t.events[1].firstInstruction};
          }) == ErrorCode::None);
    CHECK(IsCorrupt(
        [](LinkScene&, T& t) noexcept { t.instructions.Last().opcode = RigOpcode::LoopExit; }));
}

TEST(RigProgramLink_ChecksNodes) {
    CHECK(LinkChanged([](LinkScene&, T& t) noexcept { t.nodes[0].key = "Test.None"; }) ==
          ErrorCode::DependencyFailed);
    CHECK(LinkChanged([](LinkScene&, T& t) noexcept { t.nodes[0].version = 2; }) ==
          ErrorCode::Unsupported);
    // 속성이 없는 노드에 속성이 있다.
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.nodes[s.passNode].properties = s.properties.View(); }));
    CHECK(LinkChanged([](LinkScene& s, T&) noexcept {
              for (uint8& byte : s.properties) {
                  byte = 0xff;
              }
          }) != ErrorCode::None);
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.nodes[s.passNode].anyType = RigValueType::Int; }));
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.nodes[s.passNode].anyType = RigValueType::Float; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[0].first = static_cast<uint32>(t.nodes.Size());
        (void)s;
    }));
    // 노드 하나를 두 번 부른다.
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.instructions[s.skip + 1] = t.instructions[0]; }));
}

TEST(RigProgramLink_ChecksOperands) {
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.instructions[0].second = static_cast<uint32>(t.operands.Size()) - 1;
    }));
    CHECK(IsCorrupt(
        [](LinkScene&, T& t) noexcept { t.instructions[0].second = RigProgram::NoIndex; }));
    // 결과를 상수에 쓴다.
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.operands[0] = t.Number(0.0); }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.operands[0] = RigOperand(); }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.operands[0] =
            RigOperand::Make(RigOperandTable::Work, static_cast<uint32>(t.works.Size()));
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.operands[0] = s.index; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.operands[0] = s.log; }));
    // 입력의 자리에 결과를 쓴다. 결과 둘을 같은 자리에 쓰는 것도 안 된다.
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.operands[2] = s.number; }));
    const auto split = [](bool sharesArray, bool sharesInput, bool sharesOutput) noexcept {
        return LinkChanged([=](LinkScene& s, T& t) noexcept {
            const RigOperand first = t.Work(RigValueType::Float);
            const RigOperand second = t.Work(RigValueType::Float);
            t.Event(RigEvent::Backward);
            (void)t.Call(
                "Test.Split", s.log, sharesArray ? s.log : t.Work(RigValueType::Float, true),
                sharesInput ? second : t.Number(1.0), first, sharesOutput ? first : second);
            (void)t.Emit(RigOpcode::End);
        });
    };
    CHECK(split(false, false, false) == ErrorCode::None);
    CHECK(split(true, false, false) == ErrorCode::CorruptData);
    CHECK(split(false, true, false) == ErrorCode::CorruptData);
    CHECK(split(false, false, true) == ErrorCode::CorruptData);
    // 먼저 읽고 나중에 쓰는 자리다.
    CHECK(LinkChanged([](LinkScene& s, T& t) noexcept {
              t.Event(RigEvent::Backward);
              (void)t.Call("Test.Add", s.number, t.Number(1.0), s.element);
              (void)t.Emit(RigOpcode::End);
          }) == ErrorCode::None);
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.Event(RigEvent::Backward);
        (void)t.Call("Test.Add", s.number, t.Number(1.0), s.number);
        (void)t.Emit(RigOpcode::End);
    }));
    // 조건의 타입이다.
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.operands[t.instructions[s.skip].second] = s.count; }));
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.operands[t.instructions[s.table].first] = s.flag; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.skip].second = static_cast<uint32>(t.operands.Size());
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.operands[t.instructions[s.skip].second] = t.Work(RigValueType::Bool, true);
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.operands[t.instructions[s.table].first] = t.Work(RigValueType::Int, true);
    }));
}

TEST(RigProgramLink_ChecksCopies) {
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.copy].first = static_cast<uint32>(t.copies.Size());
    }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.copies[0].target = t.Number(0.0); }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.copies[0].target = s.log; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.copies[0].source = s.number; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.copies[0].sourceComponent = static_cast<RigValueComponent>(RigValueComponentCount);
    }));
    CHECK(IsCorrupt(
        [](LinkScene&, T& t) noexcept { t.copies[0].sourceComponent = RigValueComponent::Whole; }));
    // 줄이는 바꿈은 없다: Float에서 Int, Int에서 Bool.
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.copies[0].target = s.count; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.copies[0] =
            RigProgramCopy{s.count, s.flag, RigValueComponent::Whole, RigValueComponent::Whole};
    }));
    // 타입이 다른 배열과, 배열의 성분이다.
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.copies[0] = RigProgramCopy{t.Work(RigValueType::Int, true), s.log,
                                     RigValueComponent::Whole, RigValueComponent::Whole};
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.copies[0] = RigProgramCopy{t.NumberArray(1.0), s.log, RigValueComponent::X,
                                     RigValueComponent::Whole};
    }));
}

TEST(RigProgramLink_ChecksLoops) {
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.loops[0].source = s.flag; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.loops[0].source = RigOperand(); }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.loops[0].index = s.number; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.loops[0].ratio = s.index; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.loops[0].index = t.Number(0.0); }));
    // 횟수의 반복에는 원소가 없다.
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.loops[0].element = s.index; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.loops[1].element = s.index; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.outerLoop].first = static_cast<uint32>(t.loops.Size());
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.instructions[s.innerLoop].first = 0; }));
    // 짝이 어긋난 반복이다.
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.innerLoop].second = t.instructions[s.outerLoop].second;
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.outerLoop].second = t.instructions[s.innerLoop].second;
    }));
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.instructions[s.outerLoop].second = s.outerLoop; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.outerLoop].second = static_cast<uint32>(t.instructions.Size());
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[t.instructions[s.innerLoop].second].first = s.outerLoop;
    }));
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.instructions[s.copy].opcode = RigOpcode::LoopExit; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.copy].opcode = RigOpcode::LoopContinue;
    }));
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.instructions[s.copy].opcode = RigOpcode::LoopEnd; }));
}

TEST(RigProgramLink_LimitsTheLoopDepth) {
    const auto links = [](uint32 depth) noexcept {
        RigProgramScene scene;
        RigTestTables& t = scene.tables;
        uint32 begins[RigProgramLimits::LoopDepth + 1];
        t.Event(RigEvent::Forward);
        for (uint32 loop = 0; loop < depth; ++loop) {
            begins[loop] = t.BeginLoop(t.Constant(RigValueType::Int, 1));
        }

        scene.Append(1.0);
        for (uint32 loop = depth; loop != 0; --loop) {
            t.EndLoop(begins[loop - 1]);
        }

        (void)t.Emit(RigOpcode::End);
        return scene.Link();
    };
    CHECK(links(RigProgramLimits::LoopDepth) == ErrorCode::None);
    CHECK(links(RigProgramLimits::LoopDepth + 1) == ErrorCode::CorruptData);
}

TEST(RigProgramLink_ChecksJumps) {
    const auto jumpsTo = [](uint32 target) noexcept {
        return LinkChanged(
            [target](LinkScene& s, T& t) noexcept { t.instructions[s.skip].first = target; });
    };
    LinkScene scene;
    const uint32 end = static_cast<uint32>(scene.tables.instructions.Size());
    CHECK(jumpsTo(scene.outerLoop) == ErrorCode::None);
    CHECK(jumpsTo(end - 1) == ErrorCode::None);
    // 뒤로, 제자리, 구간 밖, 반복 안으로다.
    CHECK(jumpsTo(0) == ErrorCode::CorruptData);
    CHECK(jumpsTo(scene.skip) == ErrorCode::CorruptData);
    CHECK(jumpsTo(end) == ErrorCode::CorruptData);
    CHECK(jumpsTo(RigProgram::NoIndex) == ErrorCode::CorruptData);
    CHECK(jumpsTo(scene.innerLoop) == ErrorCode::CorruptData);
    CHECK(jumpsTo(scene.exit) == ErrorCode::CorruptData);
    // 반복의 밖으로는 LoopExit로만 나간다.
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.innerSkip].first = t.instructions[s.outerLoop].second;
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.instructions[s.table].third = 3; }));
    CHECK(IsCorrupt(
        [](LinkScene& s, T& t) noexcept { t.instructions[s.table].second = RigProgram::NoIndex; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.jumps[0].target = 0; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.jumps[0].value = 2; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.copy].opcode = static_cast<RigOpcode>(RigOpcodeCount);
    }));
}

TEST(RigProgramLink_RefusesEventCycles) {
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.instructions[s.call].first = static_cast<uint32>(t.events.Size());
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept { t.instructions[s.call].first = 1; }));
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept {
        t.instructions[0] = RigInstruction{RigOpcode::CallEvent, 1, 0, 0};
    }));
    // 앞의 이벤트가 뒤의 이벤트를 부르는 사슬이다.
    const auto links = [](uint32 depth) noexcept {
        RigProgramScene scene;
        for (uint32 index = 0; index < depth; ++index) {
            scene.tables.Event(RigEvent::Named, scene.Numbered("event", index));
            if (index + 1 < depth) {
                (void)scene.tables.Emit(RigOpcode::CallEvent, index + 1);
            }

            (void)scene.tables.Emit(RigOpcode::End);
        }

        return scene.Link();
    };
    CHECK(links(RigProgramLimits::EventDepth) == ErrorCode::None);
    CHECK(links(RigProgramLimits::EventDepth + 1) == ErrorCode::CorruptData);
}

TEST(RigProgramLink_LimitsTableSizes) {
    const auto links = [](uint32 events) noexcept {
        RigProgramScene scene;
        for (uint32 index = 0; index < events; ++index) {
            scene.tables.Event(RigEvent::Named, scene.Numbered("event", index));
            (void)scene.tables.Emit(RigOpcode::End);
        }

        return scene.Link();
    };
    CHECK(links(RigProgramLimits::Events) == ErrorCode::None);
    CHECK(links(RigProgramLimits::Events + 1) == ErrorCode::CorruptData);
}

// 이벤트 말고 나머지 표의 한도다. 내용이 0인 항목이 한도보다 하나 많다.
TEST(RigProgramLink_LimitsEveryTable) {
    using Limits = RigProgramLimits;
    const auto refuses = [](auto member, uint32 limit) noexcept {
        LinkScene scene;
        CHECK((scene.tables.*member).TryResize(static_cast<usize>(limit) + 1));
        return scene.Link() == ErrorCode::CorruptData;
    };
    CHECK(refuses(&T::operands, Limits::Operands));
    CHECK(refuses(&T::numbers, Limits::Numbers));
    CHECK(refuses(&T::names, Limits::Names));
    CHECK(refuses(&T::works, Limits::Works));
    CHECK(refuses(&T::jumps, Limits::Jumps));
    // 나머지는 0인 항목이 다른 까닭으로도 거절되므로, 있는 항목을 되풀이해 한도까지는 되는 것을
    // 함께 본다.
    const auto constants = [](uint32 count) noexcept {
        RigProgramScene scene;
        const RigProgramConstant one = scene.tables.constants[0];
        while (scene.tables.constants.Size() < count) {
            CHECK(scene.tables.constants.TryPushBack(one));
        }

        return scene.Link();
    };
    CHECK(constants(Limits::Constants) == ErrorCode::None);
    CHECK(constants(Limits::Constants + 1) == ErrorCode::CorruptData);
    const auto copies = [](uint32 count) noexcept {
        LinkScene scene;
        const RigProgramCopy one = scene.tables.copies[0];
        while (scene.tables.copies.Size() < count) {
            CHECK(scene.tables.copies.TryPushBack(one));
        }

        return scene.Link();
    };
    CHECK(copies(Limits::Copies) == ErrorCode::None);
    CHECK(copies(Limits::Copies + 1) == ErrorCode::CorruptData);
    const auto variables = [](uint32 count) noexcept {
        RigProgramScene scene;
        const RigOperand zero = scene.tables.Number(0.0);
        while (scene.tables.variables.Size() < count) {
            (void)scene.tables.Variable(
                scene.Numbered("value", static_cast<uint32>(scene.tables.variables.Size())), zero);
        }

        return scene.Link();
    };
    CHECK(variables(Limits::Variables) == ErrorCode::None);
    CHECK(variables(Limits::Variables + 1) == ErrorCode::CorruptData);
}

// 여러 항목이 같은 내용을 가리키는 작은 파일이 큰 메모리나 긴 시간이 되지 않는다.
TEST(RigProgramLink_LimitsSharedContent) {
    const auto constants = [](uint32 shares) noexcept {
        RigProgramScene scene;
        constexpr uint32 Width = RigNodeContext::MaxArrayCount;
        const uint32 first = static_cast<uint32>(scene.tables.numbers.Size());
        CHECK(scene.tables.numbers.TryResize(first + Width));
        for (uint32 index = 0; index < shares; ++index) {
            CHECK(scene.tables.constants.TryPushBack(
                RigProgramConstant{RigValueType::Float, true, Width, first}));
        }

        return scene.Link();
    };
    constexpr uint32 Shares = RigProgramLimits::Numbers / RigNodeContext::MaxArrayCount;
    CHECK(constants(Shares) == ErrorCode::None);
    CHECK(constants(Shares + 1) == ErrorCode::CorruptData);

    const auto variables = [](uint32 count) noexcept {
        RigProgramScene scene;
        constexpr uint32 Width = RigNodeContext::MaxArrayCount;
        const RigOperand initial = RigOperand::Make(
            RigOperandTable::Constant, static_cast<uint32>(scene.tables.constants.Size()));
        const uint32 first = static_cast<uint32>(scene.tables.numbers.Size());
        CHECK(scene.tables.numbers.TryResize(first + Width));
        CHECK(scene.tables.constants.TryPushBack(
            RigProgramConstant{RigValueType::Float, true, Width, first}));
        for (uint32 index = 0; index < count; ++index) {
            (void)scene.tables.Variable(scene.Numbered("list", index), initial);
        }

        return scene.Link();
    };
    CHECK(variables(Shares) == ErrorCode::None);
    CHECK(variables(Shares + 1) == ErrorCode::CorruptData);

    const auto jumps = [](uint32 shares) noexcept {
        RigProgramScene scene;
        RigTestTables& t = scene.tables;
        constexpr uint32 Entries = RigProgramLimits::Jumps / 4;
        const RigOperand value = t.Constant(RigValueType::Int, 0);
        CHECK(t.operands.TryPushBack(value));
        t.Event(RigEvent::Forward);
        for (uint32 index = 0; index < shares; ++index) {
            (void)t.Emit(RigOpcode::JumpTable, 0, 0, Entries);
        }

        for (uint32 index = 0; index < Entries; ++index) {
            CHECK(t.jumps.TryPushBack(RigProgramJump{static_cast<int32>(index), t.Next()}));
        }

        (void)t.Emit(RigOpcode::End);
        return scene.Link();
    };
    CHECK(jumps(4) == ErrorCode::None);
    CHECK(jumps(5) == ErrorCode::CorruptData);
}

// 표를 아무렇게나 바꿔도 거절하거나 끝까지 돈다. 실행기는 검사하지 않고 포인터로 쓰므로, 할당마다
// 앞뒤를 지키는 allocator로 범위 밖에 쓴 것을 잡는다.
TEST(RigProgramLink_SurvivesRandomChanges) {
    RandomStream random(20261228);
    uint32 linkedCount = 0;
    for (uint32 round = 0; round < 6000; ++round) {
        LinkScene scene;
        RigTestTables& t = scene.tables;
        (void)scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
        const auto pick = [&random](usize count) noexcept {
            return random.NextUInt32Below(static_cast<uint32>(count));
        };
        const auto value = [&]() noexcept {
            const uint32 kind = pick(8);
            return kind == 0 ? random.NextUInt32Below(0xffffffffu) : pick(kind < 6 ? 6 : 40);
        };
        const uint32 changes = 1 + pick(3);
        for (uint32 change = 0; change < changes; ++change) {
            switch (pick(12)) {
            case 0: {
                RigInstruction& entry = t.instructions[pick(t.instructions.Size())];
                uint32* const fields[] = {&entry.first, &entry.second, &entry.third};
                *fields[pick(3)] = value();
                break;
            }
            case 1:
                t.instructions[pick(t.instructions.Size())].opcode =
                    static_cast<RigOpcode>(pick(RigOpcodeCount + 1));
                break;
            case 2:
                t.operands[pick(t.operands.Size())] =
                    RigOperand::Make(static_cast<RigOperandTable>(pick(4)), pick(12));
                break;
            case 3:
                t.works[pick(t.works.Size())] = RigProgramWork{
                    static_cast<RigValueType>(pick(RigValueTypeCount + 1)), pick(4) == 0};
                break;
            case 4: {
                RigProgramCopy& entry = t.copies[pick(t.copies.Size())];
                entry.sourceComponent =
                    static_cast<RigValueComponent>(pick(RigValueComponentCount + 1));
                entry.targetComponent =
                    static_cast<RigValueComponent>(pick(RigValueComponentCount + 1));
                RigOperand& side = pick(2) == 0 ? entry.source : entry.target;
                side = RigOperand::Make(static_cast<RigOperandTable>(pick(4)), pick(12));
                break;
            }
            case 5: {
                RigProgramJump& entry = t.jumps[pick(t.jumps.Size())];
                entry = RigProgramJump{static_cast<int32>(pick(4)), value()};
                break;
            }
            case 6: {
                RigProgramLoop& entry = t.loops[pick(t.loops.Size())];
                RigOperand* const fields[] = {&entry.source, &entry.index, &entry.ratio,
                                              &entry.element};
                *fields[pick(4)] =
                    RigOperand::Make(static_cast<RigOperandTable>(pick(4)), pick(12));
                break;
            }
            case 7: {
                RigProgramEvent& entry = t.events[pick(t.events.Size())];
                if (pick(2) == 0) {
                    entry.firstInstruction = value();
                } else {
                    entry.event = static_cast<RigEvent>(pick(RigEventCount + 1));
                }

                break;
            }
            case 8: {
                RigProgramConstant& entry = t.constants[pick(t.constants.Size())];
                entry.type = static_cast<RigValueType>(pick(RigValueTypeCount + 1));
                entry.isArray = pick(2) == 0;
                entry.count = pick(4) == 0 ? value() : 1;
                entry.firstNumber = value();
                break;
            }
            case 9: {
                RigProgramVariable& entry = t.variables[pick(t.variables.Size())];
                entry.initial = pick(static_cast<uint32>(t.constants.Size()) + 1);
                if (pick(2) == 0 && entry.initial < t.constants.Size()) {
                    entry.type = t.constants[entry.initial].type;
                    entry.isArray = t.constants[entry.initial].isArray;
                }

                break;
            }
            case 10:
                t.numbers[pick(t.numbers.Size())] = static_cast<double>(value());
                break;
            default:
                t.nodes[pick(t.nodes.Size())].anyType =
                    static_cast<RigValueType>(pick(RigValueTypeCount + 1));
                break;
            }
        }

        DebugAllocator guarded(scene.allocator);
        RigProgram program(guarded);
        if (!program.Link(t.View(), scene.nodes, scene.names)) {
            continue;
        }

        ++linkedCount;
        RigProgramRunner runner(guarded);
        REQUIRE(runner.Create(program, scene.hierarchy));
        RigExecuteInput input;
        input.maxInstructions = 2000;
        for (uint32 event = 0; event < program.Events().Size(); ++event) {
            (void)runner.Execute(event, input);
            (void)runner.Execute(event, input);
        }

        const auto report = guarded.Validate();
        REQUIRE(report && report.Value().issue == DebugMemoryIssue::None);
    }

    // 둘 다 충분히 나와야 시험이 뜻이 있다.
    CHECK(linkedCount > 300 && linkedCount < 5000);
}

} // namespace rig_program_link_tests_file
