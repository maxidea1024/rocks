#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeScriptSourceTestSupport.h"

#include <PlumeCompiler/PlumeCompileVariables.h>

// PU4f2c1 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md —
// PUD105): 원본 version.variables 가져오기(차례·모드·binding 저장, 재가져오기가 통째로 바꿈),
// 형식 음성(InvalidSource·영어 로그), 속성 칸 예약, 해석기 변환(BuildPlumeCompileVariables).
namespace rocks::plume_cook_test {

namespace {

constexpr StringView VariableHead =
    "{\"format\": \"rocks.plume-script-source\", \"formatVersion\": 1, ";
constexpr StringView VariableVersion = "5c1e7a20-3b9d-4f62-8a41-0d7e93c5b2f1";
constexpr StringView VariableInvalidTemplate =
    "Plume script source {Path} variable {Index} is invalid: {Reason}";
constexpr StringView VariableShapeTemplate = "Plume script source {Path} is invalid: {Reason}";
constexpr StringView VariableUnknownTypeTemplate =
    "Plume script variable {Name} has unknown type {Type}";
constexpr StringView VariablePair =
    "[{\"name\": \"Module.Velocity Origin\", \"type\": \"position\", \"defaultMode\": "
    "\"Binding\", \"defaultBinding\": \"Engine.Emitter.SimulationPosition\"}, "
    "{\"name\": \"Module.Speed\", \"type\": \"float\"}]";

// variables(JSON 글 — 비면 칸 없음)를 version에 둔 원본이다.
String VariableSource(Allocator& allocator, StringView graph, StringView variables,
                      StringView versionProperties = StringView()) noexcept {
    return SourceJoin(allocator,
                      {VariableHead, "\"version\": {\"id\": \"", VariableVersion, "\"",
                       versionProperties.IsEmpty() ? "" : ", \"properties\": ", versionProperties,
                       variables.IsEmpty() ? "" : ", \"variables\": ", variables,
                       "}, \"graph\": ", graph, "}"});
}

// 원본 하나를 가져온다(importer·문맥·결과).
struct VariableRun {
    VariableRun(SourceEnv& env, StringView text, AssetId asset, ObjectHandle existing = {}) noexcept
        : context(env.objects, env.roots, text, asset, existing), result(importer.Import(context)) {
    }

    PlumeScriptSourceImporter importer;
    SourceImportContext context;
    Result<void> result;
};

// 원본이 InvalidSource(InvalidArgument, detail 0)로 거부되는가.
bool VariableRejects(SourceEnv& env, StringView text) noexcept {
    VariableRun run(env, text, SourceAssetId(0x99));
    return !run.result && run.result.Error() == ErrorCode::InvalidArgument &&
           run.context.failCode == AssetDiagnosticCode::InvalidSource &&
           run.context.failDetail == 0;
}

// 원소 거부 로그 속성 글이다.
String VariableReason(Allocator& allocator, StringView index, StringView reason) noexcept {
    return SourceJoin(allocator, {"Path=Test.rplumescript;Index=", index, ";Reason=", reason, ";"});
}

bool VariableNameIs(SourceEnv& env, Name name, StringView text) noexcept {
    auto lease = env.names.Acquire(name);
    return lease && lease.Value().View() == text;
}

} // namespace

// 양성: 차례·이름·타입 이름·모드(생략하면 Value)·binding(없으면 None)을 저장하고, 재가져오기는
// 원본 목록으로 통째로 바꾼다(칸이 없으면 빈 목록 — 그래프처럼 원본이 전부 정한다).
TEST(PlumeCook_ScriptSourceVariables) {
    SourceEnv env;
    REQUIRE(env.ready);
    const String graph = SourceGraphText(env.system, {});
    const String text = VariableSource(env.system, graph.View(), VariablePair);
    VariableRun run(env, text.View(), SourceAssetId(1));
    REQUIRE(run.result);
    const ObjectHandle asset = run.context.output;
    const ObjectHandle version = env.FirstVersion(asset);
    REQUIRE(!version.IsNull());
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        REQUIRE(value.variables.Size() == 2);
        const PlumeScriptVariable& origin = value.variables[0];
        CHECK(VariableNameIs(env, origin.name, "Module.Velocity Origin"));
        CHECK(VariableNameIs(env, origin.type, "position"));
        CHECK(origin.defaultMode == PlumeDefaultMode::Binding);
        CHECK(VariableNameIs(env, origin.defaultBinding, "Engine.Emitter.SimulationPosition"));
        const PlumeScriptVariable& speed = value.variables[1];
        CHECK(VariableNameIs(env, speed.name, "Module.Speed"));
        CHECK(VariableNameIs(env, speed.type, "float"));
        CHECK(speed.defaultMode == PlumeDefaultMode::Value);
        CHECK(speed.defaultBinding.IsNone());
    }));

    // 같은 이름이라도 타입이 다르면 다른 항목이다.
    const String sameName = VariableSource(
        env.system, graph.View(),
        "[{\"name\": \"Module.Speed\", \"type\": \"float\"}, {\"name\": \"Module.Speed\", "
        "\"type\": \"vec3\", \"defaultMode\": \"FailIfPreviouslyNotSet\"}]");
    VariableRun again(env, sameName.View(), SourceAssetId(1), asset);
    REQUIRE(again.result);
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        REQUIRE(value.variables.Size() == 2);
        CHECK(VariableNameIs(env, value.variables[1].type, "vec3"));
        CHECK(value.variables[1].defaultMode == PlumeDefaultMode::FailIfPreviouslyNotSet);
    }));

    // 빈 binding의 Binding(칸 없음·빈 글)은 받고 binding은 None이다(06.12.20 PUD117 — UE
    // DefaultBinding이 무효인 Solve의 Particles.Mass).
    const String emptyBinding = VariableSource(
        env.system, graph.View(),
        "[{\"name\": \"Particles.Mass\", \"type\": \"float\", \"defaultMode\": \"Binding\"}, "
        "{\"name\": \"Module.A\", \"type\": \"float\", \"defaultMode\": \"Binding\", "
        "\"defaultBinding\": \"\"}]");
    VariableRun empty(env, emptyBinding.View(), SourceAssetId(1), asset);
    REQUIRE(empty.result);
    CHECK(env.With<PlumeScriptVersion>(version, [&](PlumeScriptVersion& value) noexcept {
        REQUIRE(value.variables.Size() == 2);
        for (const PlumeScriptVariable& variable : value.variables) {
            CHECK(variable.defaultMode == PlumeDefaultMode::Binding);
            CHECK(variable.defaultBinding.IsNone());
        }
    }));

    const String without = VariableSource(env.system, graph.View(), StringView());
    VariableRun cleared(env, without.View(), SourceAssetId(1), asset);
    REQUIRE(cleared.result);
    CHECK(env.With<PlumeScriptVersion>(
        version, [&](PlumeScriptVersion& value) noexcept { CHECK(value.variables.IsEmpty()); }));
}

// 음성: 배열 아님, 원소가 객체 아님·모르는 키, 이름 빔, 모르는 타입, 모드·binding이 문자열 아님,
// 모르는 모드, (name, type) 겹침. version.properties의 variables 칸은
// 예약이다.
TEST(PlumeCook_ScriptSourceVariablesReject) {
    SourceEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    Allocator& a = env.system;
    const String graph = SourceGraphText(a, {});
    const auto rejects = [&](StringView variables) noexcept {
        return VariableRejects(env, VariableSource(a, graph.View(), variables).View());
    };

    CHECK(rejects("{}"));
    CHECK(logs.CountWith(LogLevel::Error, VariableShapeTemplate,
                         SourceJoin(a, {"Path=Test.rplumescript;Reason=version.variables must be "
                                        "an array;"})
                             .View()) == 1);

    constexpr StringView shape = "it must be an object of name, type, defaultMode, defaultBinding";
    CHECK(rejects("[1]"));
    CHECK(rejects("[{\"name\": \"Module.A\", \"type\": \"float\", \"other\": 1}]"));
    CHECK(logs.CountWith(LogLevel::Error, VariableInvalidTemplate,
                         VariableReason(a, "0", shape).View()) == 2);

    CHECK(rejects("[{\"name\": \"\", \"type\": \"float\"}]"));
    CHECK(rejects("[{\"type\": \"float\"}]"));
    CHECK(logs.CountWith(LogLevel::Error, VariableInvalidTemplate,
                         VariableReason(a, "0", "name must be a non-empty string").View()) == 2);

    CHECK(rejects("[{\"name\": \"Module.A\", \"type\": \"Plume.NoSuch\"}]"));
    CHECK(rejects("[{\"name\": \"Module.A\"}]"));
    CHECK(logs.CountWith(LogLevel::Error, VariableInvalidTemplate,
                         VariableReason(a, "0", "type must be a registered type name").View()) ==
          2);

    CHECK(rejects("[{\"name\": \"Module.A\", \"type\": \"float\", \"defaultMode\": 1}]"));
    CHECK(rejects("[{\"name\": \"Module.A\", \"type\": \"float\", \"defaultBinding\": 1}]"));
    CHECK(logs.CountWith(
              LogLevel::Error, VariableInvalidTemplate,
              VariableReason(a, "0", "defaultMode and defaultBinding must be strings").View()) ==
          2);

    CHECK(rejects("[{\"name\": \"Module.A\", \"type\": \"float\", \"defaultMode\": \"Nope\"}]"));
    CHECK(logs.CountWith(LogLevel::Error, VariableInvalidTemplate,
                         VariableReason(a, "0", "defaultMode is not a default mode name").View()) ==
          1);

    CHECK(rejects("[{\"name\": \"Module.A\", \"type\": \"float\"}, {\"name\": \"Module.A\", "
                  "\"type\": \"float\", \"defaultMode\": \"Custom\"}]"));
    CHECK(logs.CountWith(
              LogLevel::Error, VariableInvalidTemplate,
              VariableReason(a, "1", "another variable has the same name and type").View()) == 1);

    // 대입 칸의 variables는 예약이다(detail = 키 번호).
    VariableRun reserved(
        env,
        VariableSource(a, graph.View(), StringView(), "{\"variables[0].name\": \"Module.A\"}")
            .View(),
        SourceAssetId(0x98));
    CHECK(!reserved.result);
    CHECK(reserved.context.failCode == AssetDiagnosticCode::InvalidSource);
    CHECK(reserved.context.failDetail == 1);
}

// 해석기 변환: 차례·이름·binding을 그대로 두고 타입 이름을 타입 id로 푼다. 모르는 타입은 NotFound와
// Error 로그이고 out은 그대로다.
TEST(PlumeCook_BuildPlumeCompileVariables) {
    SourceEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const auto intern = [&](StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        CHECK(static_cast<bool>(name));
        return name ? name.Value() : Name();
    };

    PlumeScriptVariable source[2];
    source[0].name = intern("Module.Velocity Origin");
    source[0].type = intern("position");
    source[0].defaultMode = PlumeDefaultMode::Binding;
    source[0].defaultBinding = intern("Engine.Emitter.SimulationPosition");
    source[1].name = intern("Module.Speed");
    source[1].type = intern("vec3");
    Array<PlumeCompileVariable> out(env.system);
    REQUIRE(BuildPlumeCompileVariables(env.names, source, out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0].name == source[0].name);
    CHECK(out[0].type == PlumeTypes::Position);
    CHECK(out[0].mode == PlumeDefaultMode::Binding);
    CHECK(out[0].binding == source[0].defaultBinding);
    CHECK(out[1].type == PlumeTypes::Vec3);
    CHECK(out[1].mode == PlumeDefaultMode::Value);
    CHECK(out[1].binding.IsNone());

    source[1].type = intern("Plume.NoSuch");
    auto failed = BuildPlumeCompileVariables(env.names, source, out);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
    CHECK(out.Size() == 2);
    CHECK(logs.CountWith(LogLevel::Error, VariableUnknownTypeTemplate,
                         "Name=Module.Speed;Type=Plume.NoSuch;") == 1);
}

} // namespace rocks::plume_cook_test

#endif
