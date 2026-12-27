#include "AnimationGraphTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

// 프로그램의 바이트 형식이다(Docs/Design/AnimationGraph 13.9절).
namespace animation_program_format_tests {

using namespace animation_graph_test;

constexpr usize VersionOffset = 4;
constexpr usize FirstCountOffset = 8;

bool SameRange(AnimationProgramRange left, AnimationProgramRange right) noexcept {
    return left == right;
}

// 표마다 원소 하나 이상을 담는다. 값 타입 여섯도 모두 담는다.
void FillEveryTable(GraphTestEnv& env, WeightedBlendTables& scene) noexcept {
    CHECK(scene.tables.references.TryPushBack(
        AnimationReference{AnimationReferenceKind::Curve, Guid{1, 2}}));
    for (uint32 type = 0; type < AnimationValueTypeCount; ++type) {
        AnimationProgramConstant constant;
        constant.type = static_cast<AnimationValueType>(type);
        constant.value.boolValue = constant.type == AnimationValueType::Bool;
        constant.value.intValue = constant.type == AnimationValueType::Int ? -7 : 0;
        const uint32 components = AnimationValueComponentCount(constant.type);
        constant.value.x = components > 0 ? 1.5f : 0.0f;
        constant.value.y = components > 1 ? 2.5f : 0.0f;
        constant.value.z = components > 2 ? -3.5f : 0.0f;
        constant.value.name =
            constant.type == AnimationValueType::Name ? env.Intern("Run_12") : Name();
        CHECK(scene.tables.constants.TryPushBack(constant));
    }
}

TEST(AnimationProgramFormat_RoundTrip) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    WeightedBlendTables scene(env);
    FillEveryTable(env, scene);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));

    AnimationProgramTables read(env.allocator);
    REQUIRE(ReadAnimationProgramTables(bytes.View(), env.names, read));
    REQUIRE(read.nodeTypes.Size() == scene.tables.nodeTypes.Size());
    for (usize index = 0; index < read.nodeTypes.Size(); ++index) {
        CHECK(read.nodeTypes[index].key == scene.tables.nodeTypes[index].key);
        CHECK(read.nodeTypes[index].version == scene.tables.nodeTypes[index].version);
    }

    REQUIRE(read.references.Size() == 1);
    CHECK(read.references[0] == scene.tables.references[0]);
    REQUIRE(read.parameters.Size() == 1);
    CHECK(read.parameters[0].name == env.Intern("Speed"));
    CHECK(read.parameters[0].defaultValue.x == 0.5f);
    REQUIRE(read.constants.Size() == scene.tables.constants.Size());
    for (usize index = 0; index < read.constants.Size(); ++index) {
        const AnimationProgramConstant& left = read.constants[index];
        const AnimationProgramConstant& right = scene.tables.constants[index];
        CHECK(left.type == right.type);
        CHECK(MakeAnimationValueSlot(left.type, left.value) ==
              MakeAnimationValueSlot(right.type, right.value));
    }

    REQUIRE(read.commands.Size() == 2 && read.poses.Size() == 4);
    CHECK(read.commands[1].nodeType == scene.tables.commands[1].nodeType);
    CHECK(SameRange(read.commands[1].inputs, scene.tables.commands[1].inputs));
    CHECK(SameRange(read.poses[1].poses, scene.tables.poses[1].poses));
    CHECK(SameRange(read.poses[1].required, scene.tables.poses[1].required));
    CHECK(read.valueInputs.Size() == scene.tables.valueInputs.Size());
    CHECK(read.requiredCommands.Size() == 2 && read.requiredCommands[1] == 1);

    // 다시 적으면 같은 바이트다.
    Array<uint8> again(env.allocator);
    REQUIRE(WriteAnimationProgram(read, env.names, again));
    REQUIRE(again.Size() == bytes.Size());
    CHECK(platform::MemoryCompare(again.Data(), bytes.Data(), bytes.Size()) == 0);
}

TEST(AnimationProgramFormat_EveryTruncationIsCorrupt) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    WeightedBlendTables scene(env);
    FillEveryTable(env, scene);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    AnimationProgramTables read(env.allocator);
    for (usize size = 0; size < bytes.Size(); ++size) {
        const auto result = ReadAnimationProgramTables(bytes.View().Left(size), env.names, read);
        CHECK(!result && result.Error() == ErrorCode::CorruptData);
        CHECK(read.nodeTypes.IsEmpty() && read.properties.IsEmpty());
    }

    // 뒤에 남는 바이트도 받지 않는다.
    REQUIRE(bytes.TryPushBack(0));
    const auto longer = ReadAnimationProgramTables(bytes.View(), env.names, read);
    CHECK(!longer && longer.Error() == ErrorCode::CorruptData);
}

TEST(AnimationProgramFormat_OtherVersionIsUnsupported) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    WeightedBlendTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    ++bytes[VersionOffset];
    AnimationProgramTables read(env.allocator);
    const auto result = ReadAnimationProgramTables(bytes.View(), env.names, read);
    CHECK(!result && result.Error() == ErrorCode::Unsupported);

    // 앞 글자가 다르면 이 형식이 아니다.
    bytes[0] ^= 1;
    const auto other = ReadAnimationProgramTables(bytes.View(), env.names, read);
    CHECK(!other && other.Error() == ErrorCode::CorruptData);
}

// 개수를 크게 적은 바이트는 그만큼 할당하지 않고 거부한다.
TEST(AnimationProgramFormat_HugeCountIsCorrupt) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    WeightedBlendTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    for (usize index = 0; index < sizeof(uint32); ++index) {
        bytes[FirstCountOffset + index] = NumericLimits<uint8>::Max();
    }

    AnimationProgramTables read(env.allocator);
    const auto result = ReadAnimationProgramTables(bytes.View(), env.names, read);
    CHECK(!result && result.Error() == ErrorCode::CorruptData);
}

// 바이트 하나를 바꾼 프로그램은 거부되거나 그대로 다시 적을 수 있다. 어느 쪽이든 로드가 안전하다.
TEST(AnimationProgramFormat_EveryChangedByteIsHandled) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    WeightedBlendTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    REQUIRE(LoadAnimationProgram(bytes.View(), env.nodes, env.names, env.allocator));
    for (usize index = 0; index < bytes.Size(); ++index) {
        const uint8 original = bytes[index];
        for (const uint8 change : {uint8{0x01}, uint8{0x80}, uint8{0xFF}}) {
            bytes[index] = static_cast<uint8>(original ^ change);
            const auto loaded =
                LoadAnimationProgram(bytes.View(), env.nodes, env.names, env.allocator);
            CHECK(loaded || loaded.Error() == ErrorCode::CorruptData ||
                  loaded.Error() == ErrorCode::Unsupported);
        }

        bytes[index] = original;
    }
}

TEST(AnimationProgramFormat_WriterRejectsRangesOutsideTheTables) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto rejects = [&](auto change) noexcept {
        WeightedBlendTables scene(env);
        change(scene.tables);
        Array<uint8> bytes(env.allocator);
        const auto written = WriteAnimationProgram(scene.tables, env.names, bytes);
        return !written && written.Error() == ErrorCode::InvalidArgument && bytes.IsEmpty();
    };
    CHECK(rejects([](AnimationProgramTables& t) noexcept { t.commands[0].inputs.first = 1000; }));
    CHECK(rejects([](AnimationProgramTables& t) noexcept { t.commands[0].inputs.count = 1000; }));
    CHECK(rejects([](AnimationProgramTables& t) noexcept { t.commands[0].properties.count = 1; }));
    CHECK(rejects([](AnimationProgramTables& t) noexcept { t.poses[1].poses.count = 1000; }));
    CHECK(rejects([](AnimationProgramTables& t) noexcept {
        t.poses[1].inputs.first = NumericLimits<uint32>::Max();
    }));
}

} // namespace animation_program_format_tests
