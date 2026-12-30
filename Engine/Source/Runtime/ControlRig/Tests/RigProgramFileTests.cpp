#include "ControlRigTestAsset.h"

#include <ControlRig/ControlRigData.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramLimits.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>

// 프로그램의 바이트 형식의 시험이다(Docs/Design/ControlRig 8.3절).
using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

namespace rig_program_file_tests_file {

namespace {

// 표가 모두 차 있는 프로그램이다. 실행하면 log에 206, 2, 0, 1, 7을 적는다.
struct FileScene : RigAssetScene {
    FileScene() noexcept : properties(SumProperties(2, "wrist")), bytes(allocator) {
        RigTestTables& t = tables;
        const RigOperand gain = t.Variable(Text("gain"), t.Number(3.0), true);
        const RigOperand sum = t.Work(RigValueType::Float);
        const RigOperand place = t.Work(RigValueType::Vec3);
        const RigOperand index = t.Work(RigValueType::Int);
        const RigOperand height = t.Work(RigValueType::Float);
        t.Event(RigEvent::Forward);
        (void)t.CallNode(t.Node("Test.Sum", RigValueType::Float, properties.View()), sum,
                         t.Work(RigValueType::Name), t.Number(3.0), gain);
        Append(sum);
        t.Copy(t.Constant(RigValueType::Vec3, 1, 2, 3), place);
        t.Copy(place, height, RigValueComponent::Y);
        Append(height);
        const uint32 loop = t.BeginLoop(t.Constant(RigValueType::Int, 2), index);
        const RigOperand number = t.Work(RigValueType::Float);
        t.Copy(index, number);
        Append(number);
        t.EndLoop(loop);
        CHECK(t.operands.TryPushBack(t.Constant(RigValueType::Int, -5)));
        const uint32 operand = static_cast<uint32>(t.operands.Size() - 1);
        (void)t.Emit(RigOpcode::JumpTable, operand, 0, 1);
        const uint32 skipped = t.Emit(RigOpcode::Jump);
        CHECK(t.jumps.TryPushBack(RigProgramJump{-5, t.Next()}));
        (void)t.Emit(RigOpcode::CallEvent, 1);
        t.PatchJump(skipped);
        (void)t.Emit(RigOpcode::End);
        t.Event(RigEvent::Named, Text("Finish"));
        Append(7.0);
        (void)t.Emit(RigOpcode::End);
        CHECK(WriteRigProgram(t.View(), names, bytes));
    }

    Array<uint8> properties;
    Array<uint8> bytes;
};

template <typename T, typename Same>
bool SameTable(Span<const T> left, Span<const T> right, Same&& same) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!same(left[index], right[index])) {
            return false;
        }
    }

    return !left.IsEmpty();
}

template <typename T>
bool SameValues(Span<const T> left, Span<const T> right) noexcept {
    return (left.IsEmpty() && right.IsEmpty()) ||
           SameTable(left, right, [](const T& a, const T& b) noexcept { return a == b; });
}

bool SameTables(const RigProgramTables& left, const RigProgramTables& right) noexcept {
    const auto equal = [](const auto& a, const auto& b) noexcept { return a == b; };
    return SameTable(left.instructions, right.instructions, equal) &&
           SameTable(left.operands, right.operands, equal) &&
           SameTable(left.numbers, right.numbers, equal) &&
           SameTable(left.constants, right.constants,
                     [](const RigProgramConstant& a, const RigProgramConstant& b) noexcept {
                         return a.type == b.type && a.isArray == b.isArray && a.count == b.count &&
                                a.firstNumber == b.firstNumber;
                     }) &&
           SameTable(left.works, right.works,
                     [](const RigProgramWork& a, const RigProgramWork& b) noexcept {
                         return a.type == b.type && a.isArray == b.isArray;
                     }) &&
           SameTable(left.variables, right.variables,
                     [](const RigProgramVariable& a, const RigProgramVariable& b) noexcept {
                         return a.name == b.name && a.type == b.type && a.isArray == b.isArray &&
                                a.isPublic == b.isPublic && a.initial == b.initial;
                     }) &&
           SameTable(left.nodes, right.nodes,
                     [](const RigProgramNode& a, const RigProgramNode& b) noexcept {
                         return a.key == b.key && a.version == b.version &&
                                a.anyType == b.anyType && SameValues(a.properties, b.properties);
                     }) &&
           SameTable(left.copies, right.copies,
                     [](const RigProgramCopy& a, const RigProgramCopy& b) noexcept {
                         return a.source == b.source && a.target == b.target &&
                                a.sourceComponent == b.sourceComponent &&
                                a.targetComponent == b.targetComponent;
                     }) &&
           SameTable(left.jumps, right.jumps,
                     [](const RigProgramJump& a, const RigProgramJump& b) noexcept {
                         return a.value == b.value && a.target == b.target;
                     }) &&
           SameTable(left.loops, right.loops,
                     [](const RigProgramLoop& a, const RigProgramLoop& b) noexcept {
                         return a.source == b.source && a.index == b.index && a.ratio == b.ratio &&
                                a.element == b.element;
                     }) &&
           SameTable(left.events, right.events,
                     [](const RigProgramEvent& a, const RigProgramEvent& b) noexcept {
                         return a.event == b.event && a.name == b.name &&
                                a.firstInstruction == b.firstInstruction;
                     });
}

} // namespace

TEST(RigProgramFile_KeepsEveryTable) {
    FileScene scene;
    RigProgramFile file(scene.allocator);
    REQUIRE(file.Read(scene.bytes.View(), scene.names));
    CHECK(SameTables(scene.tables.View(), file.Tables()));

    // 다시 적으면 같은 바이트다.
    Array<uint8> again(scene.allocator);
    REQUIRE(WriteRigProgram(file.Tables(), scene.names, again));
    CHECK(SameValues<uint8>(again.View(), scene.bytes.View()));

    // 이름은 글자로 적으므로 다른 이름 pool에서도 읽는다.
    RigScene other;
    (void)other.Text("somethingElse");
    REQUIRE(file.Read(scene.bytes.View(), other.names));
    CHECK(file.Tables().events[1].name == other.Text("Finish"));
}

TEST(RigProgramFile_LoadsAndRuns) {
    FileScene scene;
    auto program = LoadRigProgram(scene.bytes.View(), scene.nodes, scene.names, scene.allocator);
    REQUIRE(program);
    // 바이트가 없어져도 돈다.
    for (uint8& byte : scene.bytes) {
        byte = 0xcd;
    }

    RigProgramRunner runner(scene.allocator);
    REQUIRE(runner.Create(*program.Value(), scene.hierarchy));
    RigExecuteInput input;
    CHECK(runner.Execute(program.Value()->FindEvent(RigEvent::Forward), input).isComplete);
    const Span<const double> log = runner.Variable(scene.log.Index()).Values<double>();
    const double expected[] = {206.0, 2.0, 0.0, 1.0, 7.0};
    CHECK(SameValues<double>(log, expected));
}

TEST(RigProgramFile_RejectsCutAndLongFiles) {
    FileScene scene;
    RigProgramFile file(scene.allocator);
    for (usize size = 0; size < scene.bytes.Size(); ++size) {
        const auto read = file.Read(Span<const uint8>(scene.bytes.Data(), size), scene.names);
        CHECK(read.Error() == ErrorCode::CorruptData);
        CHECK(file.Tables().instructions.IsEmpty() && file.Tables().events.IsEmpty());
    }

    CHECK(scene.bytes.TryPushBack(0));
    CHECK(file.Read(scene.bytes.View(), scene.names).Error() == ErrorCode::CorruptData);
}

TEST(RigProgramFile_ChecksTheHeader) {
    FileScene scene;
    RigProgramFile file(scene.allocator);
    scene.bytes[4] = static_cast<uint8>(RigProgramFormatVersion + 1);
    CHECK(file.Read(scene.bytes.View(), scene.names).Error() == ErrorCode::Unsupported);
    scene.bytes[0] ^= 1;
    CHECK(file.Read(scene.bytes.View(), scene.names).Error() == ErrorCode::CorruptData);
}

// 개수만 큰 파일은 메모리를 잡기 전에 거절한다.
TEST(RigProgramFile_RejectsLargeCountsBeforeAllocating) {
    RigScene scene;
    Array<uint8> bytes(scene.allocator);
    REQUIRE(WriteRigProgram(RigProgramTables(), scene.names, bytes));
    // 앞 글자와 버전 뒤에 표 열셋의 개수가 있다.
    REQUIRE(bytes.Size() == 8 + 13 * 4);
    NFailAllocator failing(scene.allocator);
    failing.FailOnAttempt(1);
    RigProgramFile file(failing);
    CHECK(file.Read(bytes.View(), scene.names));
    for (usize table = 0; table < 13; ++table) {
        const uint8 values[] = {1, 0xff};
        for (const uint8 value : values) {
            Array<uint8> changed(scene.allocator);
            CHECK(changed.TryAppend(bytes.View()));
            for (usize byte = 0; byte < 4; ++byte) {
                changed[8 + table * 4 + byte] = value;
            }

            CHECK(file.Read(changed.View(), scene.names).Error() == ErrorCode::CorruptData);
        }
    }
}

// 바꾼 파일은 거절하거나, 읽히면 연결이 거절하거나 끝까지 돈다.
TEST(RigProgramFile_SurvivesRandomBytes) {
    FileScene scene;
    (void)scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    RandomStream random(20261229);
    uint32 readCount = 0;
    uint32 linkedCount = 0;
    for (uint32 round = 0; round < 20000; ++round) {
        Array<uint8> changed(scene.allocator);
        CHECK(changed.TryAppend(scene.bytes.View()));
        const uint32 changes = 1 + random.NextUInt32Below(3);
        for (uint32 change = 0; change < changes; ++change) {
            const uint32 at = random.NextUInt32Below(static_cast<uint32>(changed.Size()));
            changed[at] = random.NextUInt32Below(2) == 0
                              ? static_cast<uint8>(random.NextUInt32Below(256))
                              : static_cast<uint8>(random.NextUInt32Below(8));
        }

        RigProgramFile file(scene.allocator);
        if (!file.Read(changed.View(), scene.names)) {
            continue;
        }

        ++readCount;
        RigProgram program(scene.allocator);
        if (!program.Link(file.Tables(), scene.nodes, scene.names)) {
            continue;
        }

        ++linkedCount;
        RigProgramRunner runner(scene.allocator);
        REQUIRE(runner.Create(program, scene.hierarchy));
        RigExecuteInput input;
        input.maxInstructions = 10000;
        for (uint32 event = 0; event < program.Events().Size(); ++event) {
            (void)runner.Execute(event, input);
        }
    }

    CHECK(readCount > 1000 && linkedCount > 200);
}

TEST(RigProgramFile_WriteChecksTables) {
    RigProgramScene scene;
    Array<uint8> bytes(scene.allocator);
    Array<Name> many(scene.allocator);
    REQUIRE(many.TryResize(RigProgramLimits::Names + 1));
    RigProgramTables tables;
    tables.names = many.View();
    CHECK(WriteRigProgram(tables, scene.names, bytes).Error() == ErrorCode::CapacityExceeded);

    // 한 종류는 버전이 하나다.
    RigProgramNode nodes[2];
    nodes[0].key = "Test.Add";
    nodes[1].key = "Test.Add";
    nodes[1].version = 2;
    tables = RigProgramTables();
    tables.nodes = nodes;
    CHECK(WriteRigProgram(tables, scene.names, bytes).Error() == ErrorCode::InvalidArgument);
}

TEST(RigProgramFile_FailsCleanly) {
    FileScene scene;
    const auto count = [](NFailAllocator& failing, auto&& run) noexcept {
        uint64 attempt = 1;
        for (;; ++attempt) {
            failing.FailOnAttempt(attempt);
            const ErrorCode error = run();
            if (error == ErrorCode::None) {
                return attempt;
            }

            CHECK(error == ErrorCode::OutOfMemory);
        }
    };
    NFailAllocator failing(scene.allocator);
    CHECK(count(failing, [&]() noexcept {
              Array<uint8> bytes(failing);
              return WriteRigProgram(scene.tables.View(), scene.names, bytes).Error();
          }) > 3);
    CHECK(count(failing, [&]() noexcept {
              return LoadRigProgram(scene.bytes.View(), scene.nodes, scene.names, failing).Error();
          }) > 20);
}

TEST(ControlRigData_ReadsAnAsset) {
    FileScene scene;
    (void)scene.AddElement(RigElementKind::Bone, "root", At(1.0, 2.0, 3.0));
    ControlRigData data(scene.allocator);
    CHECK(ReadControlRigData(scene.rig, scene.names, data, scene.nodes).Error() ==
          ErrorCode::NotReady);
    CHECK(scene.rig.program.TryAppend(scene.bytes.View()));
    REQUIRE(ReadControlRigData(scene.rig, scene.names, data, scene.nodes));
    REQUIRE(data.program.Get() != nullptr);
    CHECK(data.program->Events().Size() == 2 && data.hierarchy.ElementCount() == 1);

    // 실패하면 앞의 자료가 남는다.
    const RigProgram* const previous = data.program.Get();
    scene.rig.program[0] ^= 1;
    CHECK(ReadControlRigData(scene.rig, scene.names, data, scene.nodes).Error() ==
          ErrorCode::CorruptData);
    scene.rig.program[0] ^= 1;
    scene.rig.elements[0].name = Name();
    CHECK(ReadControlRigData(scene.rig, scene.names, data, scene.nodes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(data.program.Get() == previous && data.hierarchy.ElementCount() == 1);

    // 사본은 자료를 바꾸지 않는다.
    RigHierarchy copy(scene.allocator);
    REQUIRE(copy.CopyFrom(data.hierarchy));
    CHECK(copy.SetTransform(0, At(9.0, 0.0, 0.0), RigSpace::Global));
    CHECK(NearTransform(data.hierarchy.Transform(0, RigSpace::Global), At(1.0, 2.0, 3.0)));
}

} // namespace rig_program_file_tests_file
