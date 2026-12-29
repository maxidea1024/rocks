#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigNameBudget.h>
#include <ControlRig/RigTextMatch.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

// 이름의 글을 다루는 노드를 시험한다(Docs/Design/ControlRig 10.7절과 10.11절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_name_node_tests_file {

namespace {

using Type = RigValueType;

// 이름과 수를 나눠 핀의 차례로 적는다. 참·거짓과 열거형은 수다. 적지 않은 수는 핀의 기본값이다.
struct NameCase {
    static constexpr int32 Unwritten = -2147483647;
    static constexpr uint32 NoError = NodeCase::NoError;

    StringView key;
    StringView names[3];
    int32 numbers[2] = {Unwritten, Unwritten};
    StringView results[2];
    int32 number = 0;
    bool isTrue = false;
    uint32 error = NoError;
};

constexpr NameCase Joined(StringView a, StringView b, StringView result,
                          uint32 error = NameCase::NoError) noexcept {
    NameCase each;
    each.key = "Rig.Name.Concat";
    each.names[0] = a;
    each.names[1] = b;
    each.results[0] = result;
    each.error = error;
    return each;
}

constexpr NameCase Numbered(StringView name, int32 number, int32 digits,
                            StringView result) noexcept {
    NameCase each;
    each.key = "Rig.Name.AppendNumber";
    each.names[0] = name;
    each.numbers[0] = number;
    each.numbers[1] = digits;
    each.results[0] = result;
    return each;
}

constexpr NameCase Replaced(StringView name, StringView old, StringView text, RigTextMatch match,
                            StringView result) noexcept {
    NameCase each;
    each.key = "Rig.Name.Replace";
    each.names[0] = name;
    each.names[1] = old;
    each.names[2] = text;
    each.numbers[0] = static_cast<int32>(match);
    each.results[0] = result;
    return each;
}

constexpr NameCase Cut(StringView name, int32 count, int32 fromEnd, StringView result,
                       StringView removed) noexcept {
    NameCase each;
    each.key = "Rig.Name.Truncate";
    each.names[0] = name;
    each.numbers[0] = count;
    each.numbers[1] = fromEnd;
    each.results[0] = result;
    each.results[1] = removed;
    return each;
}

constexpr NameCase Tested(StringView key, StringView name, StringView text, bool isTrue) noexcept {
    NameCase each;
    each.key = key;
    each.names[0] = name;
    each.names[1] = text;
    each.isTrue = isTrue;
    return each;
}

constexpr NameCase Suffix(StringView name, int32 number, bool isFound) noexcept {
    NameCase each;
    each.key = "Rig.Name.NumberSuffix";
    each.names[0] = name;
    each.number = number;
    each.isTrue = isFound;
    return each;
}

constexpr auto Anywhere = RigTextMatch::Anywhere;
constexpr auto Start = RigTextMatch::Start;
constexpr auto End = RigTextMatch::End;
constexpr int32 Unwritten = NameCase::Unwritten;

constexpr NameCase Cases[] = {
    Joined("hand", "_l", "hand_l"),
    Joined("hand", "", "hand"),
    Joined("", "hand", "hand"),
    Joined("", "", ""),
    Joined("손", "가락", "손가락"),

    Numbered("finger", 3, 2, "finger03"),
    Numbered("finger", 3, Unwritten, "finger3"),
    Numbered("finger_", 12, Unwritten, "finger_12"),
    Numbered("finger", 123, 2, "finger123"),
    Numbered("finger", 0, 0, "finger0"),
    Numbered("finger", 0, 3, "finger000"),
    Numbered("finger", -5, 2, "finger-05"),
    Numbered("finger", 7, 99, "finger0000000007"),
    Numbered("finger", 7, -3, "finger7"),
    Numbered("finger", Lowest, 1, "finger-2147483648"),
    Numbered("", 7, 1, "7"),

    Replaced("arm_l_arm", "arm", "leg", Anywhere, "leg_l_leg"),
    Replaced("arm_l_arm", "ARM", "leg", Start, "leg_l_arm"),
    Replaced("arm_l_arm", "arm", "leg", End, "arm_l_leg"),
    Replaced("arm_l", "arm", "leg", End, "arm_l"),
    Replaced("l_arm", "arm", "leg", Start, "l_arm"),
    Replaced("arm_l", "arm_", "", Anywhere, "l"),
    Replaced("arm", "arm", "", End, ""),
    Replaced("arm", "", "x", Anywhere, "arm"),
    // 넣은 글에서는 다시 찾지 않고, 겹친 것은 앞의 것부터다.
    Replaced("aaa", "aa", "ab", Anywhere, "aba"),
    Replaced("aa", "a", "aa", Anywhere, "aaaa"),
    Replaced("", "a", "b", Anywhere, ""),
    Replaced("손_l", "손", "발", Anywhere, "발_l"),

    Cut("hand_l", 2, Unwritten, "hand", "_l"),
    Cut("hand_l", Unwritten, Unwritten, "hand_", "l"),
    Cut("hand_l", 4, 0, "_l", "hand"),
    Cut("hand", 9, 1, "", "hand"),
    Cut("hand", 9, 0, "", "hand"),
    Cut("hand", 0, 1, "hand", ""),
    Cut("hand", -1, 0, "hand", ""),
    Cut("손가락", 1, 1, "손가", "락"),
    Cut("손가락", 1, 0, "가락", "손"),
    Cut("", 1, 1, "", ""),

    Tested("Rig.Name.StartsWith", "Hand_L", "hand", true),
    Tested("Rig.Name.StartsWith", "hand_l", "_l", false),
    Tested("Rig.Name.StartsWith", "hand_l", "", true),
    Tested("Rig.Name.StartsWith", "", "hand", false),
    Tested("Rig.Name.EndsWith", "hand_l", "_L", true),
    Tested("Rig.Name.EndsWith", "hand_l", "hand", false),
    Tested("Rig.Name.EndsWith", "", "", true),
    Tested("Rig.Name.Contains", "hand_l", "D_", true),
    Tested("Rig.Name.Contains", "hand_l", "foot", false),
    Tested("Rig.Name.Contains", "hand_l", "", true),
    Tested("Rig.Name.IsEmpty", "", "", true),
    Tested("Rig.Name.IsEmpty", "hand", "", false),

    Suffix("finger_12", 12, true),
    Suffix("finger12", 12, true),
    Suffix("finger03", 3, true),
    Suffix("finger_l", 0, false),
    Suffix("finger2147483647", 2147483647, true),
    Suffix("finger2147483648", 0, false),
    Suffix("finger99999999999999999999999999", 0, false),
    Suffix("finger00000000000000000000000005", 5, true),
    Suffix("42", 42, true),
    Suffix("", 0, false),
};

void Give(RigNodeProbe& probe, const NameCase& each) noexcept {
    uint32 name = 0;
    uint32 number = 0;
    for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
        const RigValueSlot slot = probe.Input(pin);
        if (slot.Type() == Type::Name) {
            const StringView text = each.names[name++];
            slot.Get<Name>() = text.IsEmpty() ? Name() : probe.Text(text);
            continue;
        }

        const int32 value = each.numbers[number++];
        if (value == NameCase::Unwritten) {
            continue;
        }

        if (slot.Type() == Type::Bool) {
            slot.Get<bool>() = value != 0;
        } else {
            slot.Get<int32>() = value;
        }
    }
}

bool Holds(RigNodeProbe& probe, const NameCase& each) noexcept {
    uint32 name = 0;
    bool isSame = true;
    for (uint32 pin = 0; pin < probe.outputs.Size(); ++pin) {
        const RigValueSlot slot = probe.Output(pin);
        if (slot.Type() == Type::Name) {
            const StringView text = each.results[name++];
            isSame = isSame && slot.Get<Name>() == (text.IsEmpty() ? Name() : probe.Text(text));
        } else if (slot.Type() == Type::Bool) {
            isSame = isSame && slot.Get<bool>() == each.isTrue;
        } else {
            isSame = isSame && slot.Get<int32>() == each.number;
        }
    }

    return isSame;
}

RigNodeError ErrorOf(const RigExecuteResult& result) noexcept {
    CHECK(result.isComplete && result.failureCount == 1);
    return result.firstFailure.error;
}

} // namespace

} // namespace rig_name_node_tests_file

namespace rocks::rig_test {

bool HasNameNodeCase(StringView key) noexcept {
    for (const rig_name_node_tests_file::NameCase& each : rig_name_node_tests_file::Cases) {
        if (each.key == key) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::rig_test

namespace rig_name_node_tests_file {

// 같은 입력으로 다시 돌려도, 다른 입력을 거쳐 돌아와도 같다.
TEST(RigNameNodes_FollowTheTable) {
    for (const NameCase& each : Cases) {
        RigNodeProbe probe(each.key, Type::Float);
        for (uint32 run = 0; run < 2; ++run) {
            Give(probe, each);
            const RigExecuteResult result = probe.Run();
            const bool isRight =
                Holds(probe, each) && (each.error == NameCase::NoError
                                           ? result.failureCount == 0
                                           : static_cast<uint32>(ErrorOf(result)) == each.error);
            CHECK(isRight);
            if (!isRight) {
                fprintf(stderr, "  case: %.*s(%.*s)\n", static_cast<int>(each.key.ByteCount()),
                        each.key.Data(), static_cast<int>(each.names[0].ByteCount()),
                        each.names[0].Data());
            }
        }

        // 다른 입력을 넣으면 기억한 결과를 쓰지 않는다.
        NameCase other = each;
        other.names[0] = each.names[0].IsEmpty() ? "elsewhere" : StringView();
        Give(probe, other);
        CHECK(probe.Run().isComplete);
        Give(probe, each);
        CHECK(probe.Run().isComplete);
        CHECK(Holds(probe, each));
    }
}

TEST(RigNameNodes_AppendedNumbersComeBack) {
    RigNodeProbe append("Rig.Name.AppendNumber", Type::Float);
    RandomStream random(41);
    append.Input(0).Get<Name>() = append.Text("joint_");
    for (uint32 round = 0; round < 300; ++round) {
        const int32 number = random.NextInt32InRange(0, round % 2 == 0 ? 50 : Highest);
        append.Input(1).Get<int32>() = number;
        append.Input(2).Get<int32>() = random.NextInt32InRange(0, 10);
        CHECK(append.Run().failureCount == 0);
        // 풀이 달라 글자로 옮긴다.
        RigNodeProbe suffix("Rig.Name.NumberSuffix", Type::Float);
        const auto text = append.names.Acquire(append.Output(0).Get<Name>());
        REQUIRE(text);
        suffix.Input(0).Get<Name>() = suffix.Text(text.Value().View());
        CHECK(suffix.Run().failureCount == 0);
        CHECK(suffix.Output(1).Get<bool>() && suffix.Output(0).Get<int32>() == number);
    }
}

// 결과를 바꾸지 않는 기억이므로 같은 입력이면 이름 풀에 가지 않는다. 풀을 닫아 두면 알 수 있다.
TEST(RigNameNodes_RememberTheLastResult) {
    RigNodeProbe probe("Rig.Name.Concat", Type::Float);
    probe.Input(0).Get<Name>() = probe.Text("hand");
    probe.Input(1).Get<Name>() = probe.Text("_l");
    CHECK(probe.Run().failureCount == 0);
    const Name result = probe.Output(0).Get<Name>();
    CHECK(result == probe.Text("hand_l"));
    CHECK(probe.names.Shutdown());
    CHECK(probe.Run().failureCount == 0 && probe.Output(0).Get<Name>() == result);
    probe.Input(1).Get<Name>() = Name();
    CHECK(ErrorOf(probe.Run()) == RigNodeError::InvalidValue);
    CHECK(probe.Output(0).Get<Name>().IsNone());
}

TEST(RigNameNodes_RejectTextsThatAreNotNames) {
    RigNodeProbe probe("Rig.Name.Truncate", Type::Float);
    probe.Input(0).Get<Name>() = probe.Text("hand_7");
    probe.Input(1).Get<int32>() = 4;
    probe.Input(2).Get<bool>() = false;
    // 남은 "_7"은 이름이 될 수 없지만 뗀 것은 된다. 다시 돌려도 알린다.
    for (uint32 run = 0; run < 2; ++run) {
        CHECK(ErrorOf(probe.Run()) == RigNodeError::InvalidValue);
        CHECK(probe.Output(0).Get<Name>().IsNone());
        CHECK(probe.Output(1).Get<Name>() == probe.Text("hand"));
    }
}

// 이름 하나는 255바이트까지다.
TEST(RigNameNodes_LimitTheLengthOfAName) {
    char letters[RigNodeContext::MaxNameBytes];
    for (char& letter : letters) {
        letter = 'a';
    }

    RigNodeProbe probe("Rig.Name.Concat", Type::Float);
    probe.Input(0).Get<Name>() = probe.Text(StringView(letters, RigNodeContext::MaxNameBytes - 1));
    probe.Input(1).Get<Name>() = probe.Text("b");
    CHECK(probe.Run().failureCount == 0 && !probe.Output(0).Get<Name>().IsNone());
    probe.Input(1).Get<Name>() = probe.Text("bc");
    CHECK(ErrorOf(probe.Run()) == RigNodeError::LimitExceeded);
    CHECK(probe.Output(0).Get<Name>().IsNone());
}

// 만들기가 아닌 이벤트에서 인스턴스 하나가 새로 만드는 이름에는 한도가 있다. 이미 있는 것은 세지
// 않는다.
TEST(RigNameNodes_LimitNewNamesPerInstance) {
    RigNodeProbe probe("Rig.Name.AppendNumber", Type::Float);
    RigNameBudget budget;
    REQUIRE(probe.runner.Create(probe.program, probe.hierarchy, budget));
    probe.Input(0).Get<Name>() = probe.Text("name");
    // "name0"과 "name1"은 먼저 있다.
    (void)probe.Text("name0");
    (void)probe.Text("name1");
    const auto run = [&probe](int32 number) noexcept {
        probe.Input(1).Get<int32>() = number;
        return probe.Run();
    };
    for (uint32 number = 0; number < RigProgramRunner::MaxNewNames + 2; ++number) {
        CHECK(run(static_cast<int32>(number)).failureCount == 0);
    }

    CHECK(budget.Count() == RigProgramRunner::MaxNewNames);
    const int32 next = RigProgramRunner::MaxNewNames + 2;
    CHECK(ErrorOf(run(next)) == RigNodeError::LimitExceeded);
    CHECK(probe.Output(0).Get<Name>().IsNone() && budget.Count() == RigProgramRunner::MaxNewNames);
    CHECK(run(5).failureCount == 0 && !probe.Output(0).Get<Name>().IsNone());
    // 다른 인스턴스는 따로 센다.
    REQUIRE(probe.runner.Create(probe.program, probe.hierarchy, budget));
    probe.Input(0).Get<Name>() = probe.Text("name");
    CHECK(run(next).failureCount == 0 && budget.Count() == RigProgramRunner::MaxNewNames + 1);
}

// 모든 rig가 함께 만드는 이름에도 한도가 있고, 만들지 못한 것은 세지 않는다.
TEST(RigNameNodes_LimitNewNamesOfAllRigs) {
    RigNodeProbe probe("Rig.Name.AppendNumber", Type::Float);
    RigNameBudget budget(3);
    REQUIRE(probe.runner.Create(probe.program, probe.hierarchy, budget));
    probe.Input(0).Get<Name>() = probe.Text("name");
    for (int32 number = 0; number < 3; ++number) {
        probe.Input(1).Get<int32>() = number;
        CHECK(probe.Run().failureCount == 0);
    }

    probe.Input(1).Get<int32>() = 3;
    CHECK(ErrorOf(probe.Run()) == RigNodeError::LimitExceeded && budget.Count() == 3);

    RigNodeProbe invalid("Rig.Name.Truncate", Type::Float);
    RigNameBudget one(1);
    REQUIRE(invalid.runner.Create(invalid.program, invalid.hierarchy, one));
    invalid.Input(0).Get<Name>() = invalid.Text("hand_7");
    invalid.Input(1).Get<int32>() = 4;
    invalid.Input(2).Get<bool>() = false;
    CHECK(ErrorOf(invalid.Run()) == RigNodeError::InvalidValue);
    CHECK(one.Count() == 1 && !invalid.Output(1).Get<Name>().IsNone());
}

// 버리는 쪽이 이름이 될 수 없는 글이어도 남은 이름은 온전하므로 오류가 아니다.
TEST(RigNameNodes_TheRemovedTextNeedNotBeAName) {
    RigNodeProbe probe("Rig.Name.Truncate", Type::Float);
    probe.Input(0).Get<Name>() = probe.Text("finger_7");
    probe.Input(1).Get<int32>() = 2;
    for (uint32 run = 0; run < 2; ++run) {
        CHECK(probe.Run().failureCount == 0);
        CHECK(probe.Output(0).Get<Name>() == probe.Text("finger") &&
              probe.Output(1).Get<Name>().IsNone());
    }

    // 한도에 걸린 것은 그대로 알린다.
    RigNameBudget none(0);
    REQUIRE(probe.runner.Create(probe.program, probe.hierarchy, none));
    (void)probe.Text("gate");
    probe.Input(0).Get<Name>() = probe.Text("gate_open");
    probe.Input(1).Get<int32>() = 5;
    CHECK(ErrorOf(probe.Run()) == RigNodeError::LimitExceeded);
}

// 바뀌지 않은 이름은 노드가 만들 수 있는 길이보다 길어도 그대로 나온다.
TEST(RigNameNodes_UnchangedNamesPassThrough) {
    char letters[RigNodeContext::MaxNameBytes + 40];
    for (char& letter : letters) {
        letter = 'a';
    }

    const StringView text(letters, sizeof(letters));
    for (const StringView key : {"Rig.Name.Concat", "Rig.Name.Replace", "Rig.Name.Truncate"}) {
        RigNodeProbe probe(key, Type::Float);
        const Name name = probe.Text(text);
        probe.Input(0).Get<Name>() = name;
        if (key == "Rig.Name.Truncate") {
            probe.Input(1).Get<int32>() = 0;
        }

        CHECK(probe.Run().failureCount == 0 && probe.Output(0).Get<Name>() == name);
        if (key == "Rig.Name.Concat") {
            const Name first = probe.Input(0).Get<Name>();
            probe.Input(0).Get<Name>() = probe.Input(1).Get<Name>();
            probe.Input(1).Get<Name>() = first;
            CHECK(probe.Run().failureCount == 0 && probe.Output(0).Get<Name>() == name);
        } else if (key == "Rig.Name.Replace") {
            // 찾는 글이 없어도 그대로다.
            probe.Input(1).Get<Name>() = probe.Text("b");
            CHECK(probe.Run().failureCount == 0 && probe.Output(0).Get<Name>() == name);
        } else {
            CHECK(probe.Output(1).Get<Name>().IsNone());
        }
    }
}

// 이름 풀이 차서 만들지 못한 이름은 세지 않는다.
TEST(RigNameNodes_AFullPoolIsNotCounted) {
    SystemAllocator allocator;
    NamePool names(allocator);
    NamePoolConfig config;
    config.maxEntries = 2;
    REQUIRE(names.Initialize(config));
    RigNameBudget budget;
    uint32 remaining = 10;
    CHECK(budget.FindOrMake(names, "one", remaining) && budget.FindOrMake(names, "two", remaining));
    CHECK(budget.FindOrMake(names, "three", remaining).Error() == ErrorCode::CapacityExceeded);
    CHECK(budget.FindOrMake(names, "ONE", remaining));
    CHECK(budget.Count() == 2 && remaining == 8);
    CHECK(names.Shutdown());
}

// 글까지 같은 이름은 대소문자만 다른 이름이 있어도 따로 만들고 하나로 센다.
TEST(RigNameNodes_ExactNamesKeepTheirLetters) {
    RigScene scene;
    const Name first = scene.Text("Attack_7");
    RigNameBudget budget;
    uint32 remaining = 2;
    const auto shows = [&](const Result<Name>& name, StringView text) noexcept {
        const auto shown = scene.names.Acquire(name ? name.Value() : Name());
        return name && name.Value() == first && shown && shown.Value().View() == text;
    };
    CHECK(shows(budget.FindOrMake(scene.names, "attack_7", remaining), "Attack_7"));
    CHECK(shows(budget.FindOrMakeExact(scene.names, "Attack_7", remaining), "Attack_7"));
    CHECK(budget.Count() == 0 && remaining == 2);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(shows(budget.FindOrMakeExact(scene.names, "attack_7", remaining), "attack_7"));
        CHECK(budget.Count() == 1 && remaining == 1);
    }

    // 빈 이름으로 읽는 글은 만들지 않는다.
    for (const StringView text : {"none", "None", "_7"}) {
        const auto none = budget.FindOrMakeExact(scene.names, text, remaining);
        CHECK(none && none.Value().IsNone());
    }

    CHECK(budget.Count() == 1 && remaining == 1);
    remaining = 0;
    CHECK(budget.FindOrMakeExact(scene.names, "ATTACK_7", remaining).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(shows(budget.FindOrMakeExact(scene.names, "attack_7", remaining), "attack_7"));
}

namespace {

// 스레드 하나가 만드는 이름들이다. 모두 같은 때에 시작한다.
struct NameMaker {
    static constexpr uint32 Count = 200;

    static void Run(void* data) noexcept {
        NameMaker& self = *static_cast<NameMaker*>(data);
        (void)self.start->Wait();
        for (uint32 number = 0; number < Count; ++number) {
            char text[] = "name_a000";
            text[6] = static_cast<char>('0' + number / 100);
            text[7] = static_cast<char>('0' + number / 10 % 10);
            text[8] = static_cast<char>('0' + number % 10);
            self.isDone =
                self.budget->FindOrMake(*self.names, text, self.remaining).IsOk() && self.isDone;
        }
    }

    RigNameBudget* budget = nullptr;
    NamePool* names = nullptr;
    platform::ManualResetEvent* start = nullptr;
    uint32 remaining = Count;
    bool isDone = true;
};

} // namespace

// 여러 스레드가 같은 새 이름을 함께 만들어도 이름 하나를 한 번만 센다. 두 번 세면 한도가 모자라
// 실패한다.
TEST(RigNameNodes_SharedNewNamesAreCountedOnce) {
    SystemAllocator allocator;
    for (uint32 round = 0; round < 4; ++round) {
        RigNameBudget budget(NameMaker::Count);
        NamePool fresh(allocator);
        REQUIRE(fresh.Initialize());
        platform::ManualResetEvent start;
        constexpr uint32 ThreadCount = 4;
        NameMaker makers[ThreadCount];
        platform::Thread threads[ThreadCount];
        for (uint32 index = 0; index < ThreadCount; ++index) {
            makers[index].budget = &budget;
            makers[index].names = &fresh;
            makers[index].start = &start;
            REQUIRE(threads[index].Start(&NameMaker::Run, &makers[index]) ==
                    platform::ThreadStatus::Success);
        }

        start.Signal();
        uint32 made = 0;
        for (uint32 index = 0; index < ThreadCount; ++index) {
            CHECK(threads[index].Join() == platform::ThreadStatus::Success);
            CHECK(makers[index].isDone);
            made += NameMaker::Count - makers[index].remaining;
        }

        CHECK(budget.Count() == NameMaker::Count && made == NameMaker::Count);
        CHECK(fresh.Shutdown());
    }
}

// 만들기에서는 인스턴스의 한도를 세지 않고, 만들기를 실행하면 다시 센다.
TEST(RigNameNodes_ConstructionDoesNotCountPerInstance) {
    RigNodeProbe probe("Rig.Name.AppendNumber", Type::Float);
    // 노드는 한 곳에서만 부르므로 하나 더 만든다. 핀은 같은 변수를 쓴다.
    const uint32 second = probe.tables.Node("Rig.Name.AppendNumber");
    Array<RigOperand>& operands = probe.tables.operands;
    const usize count = operands.Size();
    probe.tables.Event(RigEvent::Construction);
    (void)probe.tables.Emit(RigOpcode::Call, second, static_cast<uint32>(count));
    for (usize index = 0; index < count; ++index) {
        const RigOperand pin = operands[index];
        CHECK(operands.TryPushBack(pin));
    }

    (void)probe.tables.Emit(RigOpcode::End);
    // 한 번 연결한 프로그램은 다시 연결하지 않는다.
    RigProgram program(probe.allocator);
    REQUIRE(program.Link(probe.tables.View(), EngineRigNodes(), probe.names));
    RigProgramRunner runner(probe.allocator);
    RigNameBudget budget;
    REQUIRE(runner.Create(program, probe.hierarchy, budget));
    runner.Variable(probe.inputs[0]).Get<Name>() = probe.Text("name");
    const auto run = [&](RigEvent event, int32 number) noexcept {
        runner.Variable(probe.inputs[1]).Get<int32>() = number;
        return runner.Execute(program.FindEvent(event), RigExecuteInput());
    };
    constexpr int32 Many = RigProgramRunner::MaxNewNames + 50;
    for (int32 number = 0; number < Many; ++number) {
        CHECK(run(RigEvent::Construction, number).failureCount == 0);
    }

    for (int32 number = 0; number < static_cast<int32>(RigProgramRunner::MaxNewNames); ++number) {
        CHECK(run(RigEvent::Forward, Many + number).failureCount == 0);
    }

    CHECK(ErrorOf(run(RigEvent::Forward, 100000)) == RigNodeError::LimitExceeded);
    CHECK(run(RigEvent::Construction, 100001).failureCount == 0);
    CHECK(run(RigEvent::Forward, 100000).failureCount == 0);
}

} // namespace rig_name_node_tests_file
