#include "RigTestProgram.h"

#include <ControlRig/RigProgramLimits.h>

using namespace rocks;
using namespace rocks::rig_test;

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
    // Bool에 0.5다.
    CHECK(IsCorrupt([](LinkScene&, T& t) noexcept { t.numbers[0] = 0.5; }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        (void)t.NameConstant(s.Text("a"));
        t.numbers.Last() = 1.0;
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        (void)t.Element(RigElementKind::Bone, s.Text("a"));
        t.numbers[t.numbers.Size() - 2] = RigElementKindCount;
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
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.Event(RigEvent::Backward);
        (void)t.Call("Test.Resize", s.log, s.log);
        (void)t.Emit(RigOpcode::End);
    }));
    CHECK(IsCorrupt([](LinkScene& s, T& t) noexcept {
        t.Event(RigEvent::Backward);
        (void)t.Call("Test.Fail", s.count, s.flag, s.count);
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

// 표를 아무렇게나 바꿔도 거절하거나 끝까지 돈다. 실행기는 검사하지 않으므로 놓친 것이 있으면 배열의
// 범위 검사에서 멈춘다.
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
            switch (pick(9)) {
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
                entry.source = RigOperand::Make(static_cast<RigOperandTable>(pick(4)), pick(12));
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
            case 7:
                t.events[pick(t.events.Size())].firstInstruction = value();
                break;
            default:
                t.nodes[pick(t.nodes.Size())].anyType =
                    static_cast<RigValueType>(pick(RigValueTypeCount + 1));
                break;
            }
        }

        RigProgram program(scene.allocator);
        if (!program.Link(t.View(), scene.nodes, scene.names)) {
            continue;
        }

        ++linkedCount;
        RigProgramRunner runner(scene.allocator);
        REQUIRE(runner.Create(program, scene.hierarchy));
        RigExecuteInput input;
        input.maxInstructions = 2000;
        for (uint32 event = 0; event < program.Events().Size(); ++event) {
            (void)runner.Execute(event, input);
            (void)runner.Execute(event, input);
        }
    }

    // 둘 다 충분히 나와야 시험이 뜻이 있다.
    CHECK(linkedCount > 300 && linkedCount < 5000);
}
