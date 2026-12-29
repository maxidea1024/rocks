#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/AnimationGraphParameter.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationParameterText.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 파라미터를 클립보드의 글로 옮기는 시험이다(Docs/Design/AnimationGraph 24.7절).
namespace animation_parameter_text_tests {

using namespace animation_graph_tools_test;

AnimationGraphParameter MakeParameter(ToolsEnv& env, StringView name,
                                      AnimationValueType type) noexcept {
    AnimationGraphParameter parameter;
    parameter.name = env.N(name);
    parameter.type = type;
    return parameter;
}

bool WritesAs(ToolsEnv& env, const AnimationGraphParameter& parameter,
              StringView expected) noexcept {
    StringBuilder<> text(env.Memory());
    return WriteAnimationParameterText(parameter, env.assets.names, text) &&
           text.View() == expected && IsAnimationParameterText(text.View(), env.Memory());
}

// text를 읽지 못하고 오류가 error인지다.
bool FailsToRead(ToolsEnv& env, StringView text, ErrorCode error) noexcept {
    auto read = ReadAnimationParameterText(text, env.assets.names, env.Memory());
    return !read && read.Error() == error;
}

TEST(AnimationParameterText_Format) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationGraphParameter parameter = MakeParameter(env, "Speed", AnimationValueType::Float);
    parameter.defaultValue.x = 1.5f;
    parameter.tooltip = Text::FromValue("Speed on the \"ground\"");
    CHECK(WritesAs(
        env, parameter,
        "{\"format\":\"Rocks.AnimationParameter\",\"version\":1,\"name\":\"Speed\","
        "\"type\":\"Float\",\"value\":1.5,\"tooltip\":\"Speed on the \\\"ground\\\"\"}\n"));
    // 타입이 쓰지 않는 칸은 적지 않는다.
    parameter.type = AnimationValueType::Bool;
    parameter.tooltip = Text();
    CHECK(WritesAs(env, parameter,
                   "{\"format\":\"Rocks.AnimationParameter\",\"version\":1,\"name\":\"Speed\","
                   "\"type\":\"Bool\",\"value\":false,\"tooltip\":\"\"}\n"));
}

TEST(AnimationParameterText_RoundTrip) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (uint32 index = 0; index < AnimationValueTypeCount; ++index) {
        const auto type = static_cast<AnimationValueType>(index);
        AnimationGraphParameter parameter = MakeParameter(env, "Walk Speed_3", type);
        parameter.defaultValue.boolValue = true;
        parameter.defaultValue.intValue = -2147483647 - 1;
        parameter.defaultValue.x = 0.1f;
        parameter.defaultValue.y = -3.0e-20f;
        parameter.defaultValue.z = 16777216.0f;
        parameter.defaultValue.name = env.N("Crouch");
        parameter.tooltip = Text::FromValue("줄\n바꿈");
        StringBuilder<> text(env.Memory());
        REQUIRE(WriteAnimationParameterText(parameter, env.assets.names, text));
        auto read = ReadAnimationParameterText(text.View(), env.assets.names, env.Memory());
        REQUIRE(read);
        const AnimationGraphParameter& copy = read.Value();
        CHECK(copy.name == parameter.name && copy.type == type);
        CHECK(copy.tooltip.SourcePattern() == "줄\n바꿈");
        const AnimationGraphValue& value = copy.defaultValue;
        const bool isVector = type == AnimationValueType::Vec2 || type == AnimationValueType::Vec3;
        CHECK(value.boolValue == (type == AnimationValueType::Bool));
        CHECK(value.intValue ==
              (type == AnimationValueType::Int ? parameter.defaultValue.intValue : 0));
        CHECK(value.x == (isVector || type == AnimationValueType::Float ? 0.1f : 0.0f));
        CHECK(value.y == (isVector ? -3.0e-20f : 0.0f));
        CHECK(value.z == (type == AnimationValueType::Vec3 ? 16777216.0f : 0.0f));
        CHECK(value.name == (type == AnimationValueType::Name ? env.N("Crouch") : Name()));
    }

    // 이름 값은 비어 있을 수 있다.
    const AnimationGraphParameter empty = MakeParameter(env, "Style", AnimationValueType::Name);
    StringBuilder<> text(env.Memory());
    REQUIRE(WriteAnimationParameterText(empty, env.assets.names, text));
    auto read = ReadAnimationParameterText(text.View(), env.assets.names, env.Memory());
    REQUIRE(read);
    CHECK(read.Value().defaultValue.name.IsNone() && read.Value().tooltip.IsEmpty());
}

TEST(AnimationParameterText_RefusesWhatCannotBePasted) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationGraphParameter endless = MakeParameter(env, "Speed", AnimationValueType::Float);
    endless.defaultValue.x = platform::PlatformMath::Infinity<float>();
    const AnimationGraphParameter& infinite = endless;
    const AnimationGraphParameter unnamed = MakeParameter(env, "", AnimationValueType::Float);
    const AnimationGraphParameter path = MakeParameter(env, "A/B", AnimationValueType::Float);
    const AnimationGraphParameter unknown =
        MakeParameter(env, "Speed", static_cast<AnimationValueType>(AnimationValueTypeCount));
    for (const AnimationGraphParameter* parameter : {&infinite, &unnamed, &path, &unknown}) {
        StringBuilder<> text(env.Memory());
        auto written = WriteAnimationParameterText(*parameter, env.assets.names, text);
        CHECK(!written && written.Error() == ErrorCode::InvalidArgument);
    }

    // 읽을 때 받지 않는 길이의 이름 값과 설명이다.
    StringBuilder<> longName(env.Memory());
    REQUIRE(longName.TryAppendRepeated('n', AnimationMaxNameBytes));
    AnimationGraphParameter style = MakeParameter(env, "Style", AnimationValueType::Name);
    style.defaultValue.name = env.N(longName.View());
    StringBuilder<> kept(env.Memory());
    REQUIRE(WriteAnimationParameterText(style, env.assets.names, kept));
    CHECK(ReadAnimationParameterText(kept.View(), env.assets.names, env.Memory()));
    REQUIRE(longName.TryAppendRepeated('n', 1));
    style.defaultValue.name = env.N(longName.View());
    StringBuilder<> refused(env.Memory());
    auto written = WriteAnimationParameterText(style, env.assets.names, refused);
    CHECK(!written && written.Error() == ErrorCode::InvalidArgument);

    constexpr usize LargeTextBytes = usize{1} << 20;
    StringBuilder<> tooltip(env.Memory());
    REQUIRE(tooltip.TryAppendRepeated('t', LargeTextBytes));
    AnimationGraphParameter described = MakeParameter(env, "Speed", AnimationValueType::Float);
    described.tooltip = Text::FromValue(tooltip.View());
    StringBuilder<> large(env.Memory());
    written = WriteAnimationParameterText(described, env.assets.names, large);
    CHECK(!written && written.Error() == ErrorCode::CapacityExceeded);
}

TEST(AnimationParameterText_RefusesDamagedText) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 파라미터의 글이 아니다.
    for (const StringView text :
         {StringView(), StringView("Speed"), StringView("[1]"), StringView("{}"),
          StringView("{\"format\":1}"), StringView("{\"format\":\"Rocks.Other\",\"version\":1}")}) {
        CHECK(!IsAnimationParameterText(text, env.Memory()));
        CHECK(FailsToRead(env, text, ErrorCode::InvalidArgument));
    }

    struct TextCase {
        StringView fields;
        ErrorCode error;
    };

    const TextCase cases[] = {
        {"\"version\":2", ErrorCode::Unsupported},
        {"\"version\":0", ErrorCode::CorruptData},
        {"\"version\":\"1\"", ErrorCode::CorruptData},
        {"\"version\":1", ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"\",\"type\":\"Bool\",\"value\":true,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A/B\",\"type\":\"Bool\",\"value\":true,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Pose\",\"value\":true,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Bool\",\"tooltip\":\"\"", ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Bool\",\"value\":1,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Bool\",\"value\":true,\"tooltip\":1",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Int\",\"value\":2147483648,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Int\",\"value\":1.5,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Float\",\"value\":1e300,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Vec2\",\"value\":[1,2,3],\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Vec3\",\"value\":[1,2,\"3\"],\"tooltip\":\"\"",
         ErrorCode::CorruptData},
        {"\"version\":1,\"name\":\"A\",\"type\":\"Name\",\"value\":false,\"tooltip\":\"\"",
         ErrorCode::CorruptData},
    };
    for (const TextCase& each : cases) {
        StringBuilder<> text(env.Memory());
        REQUIRE(
            text.TryAppendFormat("{{\"format\":\"Rocks.AnimationParameter\",{}}}", each.fields));
        CHECK(IsAnimationParameterText(text.View(), env.Memory()));
        CHECK(FailsToRead(env, text.View(), each.error));
    }

    // 정수로 적은 실수는 받는다. 사람이 고친 글일 수 있다.
    auto read = ReadAnimationParameterText(
        "{\"format\":\"Rocks.AnimationParameter\",\"version\":1,\"name\":\"A\",\"type\":\"Vec2\","
        "\"value\":[1,-2],\"tooltip\":\"\"}",
        env.assets.names, env.Memory());
    REQUIRE(read);
    CHECK(read.Value().defaultValue.x == 1.0f && read.Value().defaultValue.y == -2.0f);
}

} // namespace animation_parameter_text_tests
