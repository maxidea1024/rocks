#include <PlumeTestFixtures/PlumeScriptOpTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>

#include <Plume/PlumeEngineTypes.h>
#include <PlumeSchema/PlumeConvertConnection.generated.h>
#include <TestSupport/Test.h>

// 변환 성분 경로와 일반 수치 연결
// 시험이다(Docs/Design/Plume/24-Revisions/24.168-Pu8g4FirstRun.ko.md PUD407·PUD408·PUD410): Convert
// 연결의 struct 필드·점 경로·값 전체 경로와 성분 수가 다른 경로의 InvalidComponent, 일반 수치
// 출력의 스칼라 퍼짐, 일반 수치 출력의 position·vec3 짝. 일반 수치가 아닌 근원은 지금처럼
// IncompatiblePinType이다.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize NumericLinkRows = 2;
constexpr float NumericLinkBary[] = {1.0f, 2.0f, 3.0f};
constexpr int32 NumericLinkTri = 7;
constexpr StringView NumericLinkTriCoordinate = PlumeMeshTriCoordinateTypeName;

// Convert 연결 하나를 더한다(빈 성분 경로는 None — 값 전체).
void NumericLinkConnect(ScriptEnv& env, PlumeConvertNodeProperties& properties, StringView fromPin,
                        StringView fromComponent, StringView toPin,
                        StringView toComponent) noexcept {
    PlumeConvertConnection connection;
    connection.fromPin = env.Intern(fromPin);
    connection.fromComponent = fromComponent.IsEmpty() ? Name() : env.Intern(fromComponent);
    connection.toPin = env.Intern(toPin);
    connection.toComponent = toComponent.IsEmpty() ? Name() : env.Intern(toComponent);
    Need(properties.connections.TryPushBack(connection).IsOk(), "connection failed");
}

// 저장 값 V(vec3)·N(int)으로 PlumeMeshTriCoordinate C를 만드는 Convert다(V → C.BaryCoord 값
// 전체 → 필드 경로, N → C.Tri).
Guid NumericLinkMakeCoordinate(ScriptEnv& env, ScriptDoc& doc) noexcept {
    PlumeConvertNodeProperties properties(env.allocator);
    env.Pins(properties.inputs, {{"V", "vec3"}, {"N", "int"}});
    env.Pins(properties.outputs, {{"C", NumericLinkTriCoordinate}});
    NumericLinkConnect(env, properties, "V", "", "C", "BaryCoord");
    NumericLinkConnect(env, properties, "N", "", "C", "Tri");
    const Guid make = doc.Add(PlumeNodeKind::Convert, properties);
    doc.SetValue(make, "V",
                 FloatBytes({NumericLinkBary[0], NumericLinkBary[1], NumericLinkBary[2]}));
    doc.SetValue(make, "N", IntBytes({NumericLinkTri}));
    return make;
}

// 값 하나를 갱신 단계 속성 attribute(type)에 쓰는 그래프의 출력 노드다.
Guid NumericLinkWrite(ScriptDoc& doc, Guid value, StringView pin, StringView attribute,
                      StringView type) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{attribute, type}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(value, pin, set, attribute);
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

} // namespace

TEST(PlumeCompiler_ConvertMemberPaths) {
    // struct 필드 경로(C.BaryCoord ← V 값 전체, C.Tri ← N)와 점 경로(C.BaryCoord.Y → float),
    // 필드 값 전체(C.BaryCoord → vec3)다(UE FNiagaraConvertConnection 경로 — PUD407).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid make = NumericLinkMakeCoordinate(env, doc);
    PlumeConvertNodeProperties split(env.allocator);
    env.Pins(split.inputs, {{"C", NumericLinkTriCoordinate}});
    env.Pins(split.outputs, {{"Y", "float"}, {"B", "vec3"}, {"T", "int"}});
    NumericLinkConnect(env, split, "C", "BaryCoord.Y", "Y", "");
    NumericLinkConnect(env, split, "C", "BaryCoord", "B", "");
    // int 필드 안의 스칼라 성분 이름(Tri.Value)도 점 경로다.
    NumericLinkConnect(env, split, "C", "Tri.Value", "T", "");
    const Guid take = doc.Add(PlumeNodeKind::Convert, split);
    doc.Connect(make, "C", take, "C");
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet(
        {{"Particles.Age", "float"}, {"Particles.Velocity", "vec3"}, {"Particles.Tri", "int"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(take, "Y", set, "Particles.Age");
    doc.Connect(take, "B", set, "Particles.Velocity");
    doc.Connect(take, "T", set, "Particles.Tri");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    ScriptRun run(compiled, NumericLinkRows);
    run.Execute();
    for (usize row = 0; row < NumericLinkRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == NumericLinkBary[1]);
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.OutFloat("Particles.Velocity", component, row) == NumericLinkBary[component]);
        }

        CHECK(run.OutInt("Particles.Tri", 0, row) == NumericLinkTri);
    }
}

TEST(PlumeCompiler_ConvertMemberPathRejects) {
    // 성분 수가 다른 두 경로(BaryCoord 셋 → X 하나)는 받는 쪽 경로가 subject다. 모르는 경로
    // (BaryCoord.W·없는 필드)는 그 경로가 subject다(조용히 0이 되지 않는다 — PUD407).
    struct Case {
        StringView from;
        StringView to;
        StringView outputType;
        StringView subject;
    };

    const Case cases[] = {
        {"BaryCoord", "X", "vec3", "X"},
        {"BaryCoord.W", "", "float", "BaryCoord.W"},
        {"Normal", "", "vec3", "Normal"},
        {"BaryCoord.", "", "float", "BaryCoord."},
    };

    for (const Case& entry : cases) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid make = NumericLinkMakeCoordinate(env, doc);
        PlumeConvertNodeProperties split(env.allocator);
        env.Pins(split.inputs, {{"C", NumericLinkTriCoordinate}});
        env.Pins(split.outputs, {{"Out", entry.outputType}});
        NumericLinkConnect(env, split, "C", entry.from, "Out", entry.to);
        const Guid take = doc.Add(PlumeNodeKind::Convert, split);
        doc.Connect(make, "C", take, "C");
        const Guid output = NumericLinkWrite(doc, take, "Out", "Particles.Value", entry.outputType);
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidComponent, entry.subject));
        CHECK(compiled.messages[0].node == take);
    }
}

TEST(PlumeCompiler_NumericScalarBroadcast) {
    // 일반 수치 출력이 float로 풀려 vec3 입력에 닿으면 성분마다 퍼진다(UE HLSL 스칼라 확장 —
    // PUD408). 일반 수치가 아닌 float 근원(입력 노드)은 IncompatiblePinType이다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const OpTestArg args[] = {OpTestFloat(1.0f), OpTestFloat(2.0f)};
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Add", args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.Float(component) == 3.0f);
        }
    }

    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid input = doc.Input("User.In0", "float", PlumeInputUsage::Parameter);
        const Guid output = NumericLinkWrite(doc, input, "Output", OpTestResult, "vec3");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::IncompatiblePinType, "float"));
    }
}

TEST(PlumeCompiler_NumericPositionRelabel) {
    // 일반 수치 출력이 position으로 풀려 vec3 입력에 닿거나(위치 + 벡터 Add) vec3로 풀려 position
    // 입력에 닿으면 성분 그대로다(UE 시뮬레이션 타입이 둘 다 float3 — PUD410). 일반 수치가 아닌
    // position 근원은 IncompatiblePinType이다(UE 엄격 연결 규칙).
    struct Case {
        StringView first;
        StringView result;
    };

    const Case cases[] = {{"position", "vec3"}, {"vec3", "position"}};
    for (const Case& entry : cases) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const OpTestArg args[] = {OpTestFloats(entry.first, {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("vec3", {10.0f, 20.0f, 30.0f})};
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Add", args, entry.result);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        OpTestRun run(compiled, args);
        CHECK(run.Float(0) == 11.0f);
        CHECK(run.Float(1) == 22.0f);
        CHECK(run.Float(2) == 33.0f);
    }

    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid input = doc.Input("User.In0", "position", PlumeInputUsage::Parameter);
    const Guid output = NumericLinkWrite(doc, input, "Output", OpTestResult, "vec3");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::IncompatiblePinType, "position"));
}

} // namespace rocks::plume_compiler_test
