#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>

#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <PlumeSchema/PlumeConvertConnection.generated.h>
#include <TestSupport/Test.h>

// 분기·변환·순회 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 노드 규칙):
// static 분기·단계·대상 선택(고르지 않은 쪽은 낮추지 않는다), Select·If의 static 입력(모든 경우를
// 컴파일한다), Convert·AutoConvert·재경유·직접 연결 변환, 비활성 노드 통과·순환, 산술 셋의 타입
// 규칙. Select·If의 실행 규칙과 static 분기 경계는 PlumeScriptBranchTests.cpp다.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize FlowRows = 4;
constexpr float FlowTrueValue = 1.0f;
constexpr float FlowFalseValue = 2.0f;
constexpr float FlowCaseBase = 10.0f;
constexpr int32 FlowIntegerCases = 3;
constexpr int32 FlowChosenCase = 2;
constexpr int32 FlowOutOfRangeCase = 5;
constexpr int32 FlowOutOfRangeEnum = 7;
constexpr float FlowStoredAge = 4.0f;
constexpr float FlowDeltaTime = 0.5f;

Guid FlowMapInput(ScriptDoc& doc) noexcept {
    return doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
}

// map → set(Particles.Age) → output. value 노드의 valuePin을 Age에 잇는다.
struct FlowAgeGraph {
    Guid map;
    Guid set;
    Guid output;
};

FlowAgeGraph FlowWriteAge(ScriptDoc& doc, Guid value, StringView valuePin,
                          StringView attribute = "Particles.Age",
                          StringView type = "float") noexcept {
    FlowAgeGraph graph;
    graph.map = FlowMapInput(doc);
    graph.set = doc.MapSet({{attribute, type}});
    graph.output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(graph.map, "Output", graph.set, "Source");
    doc.Connect(value, valuePin, graph.set, attribute);
    doc.Connect(graph.set, "Dest", graph.output, "Source");
    return graph;
}

// 갱신 단계에서 낮추면 AttributeNotWritten이 나는 근원이다(고르지 않은 쪽에 잇는다).
Guid FlowBrokenSource(ScriptDoc& doc) noexcept {
    const Guid map = FlowMapInput(doc);
    const Guid get = doc.MapGet({{"Particles.Missing", "float"}});
    doc.Connect(map, "Output", get, "Source");
    return get;
}

PlumeCompiledScript FlowCompile(ScriptDoc& doc, Guid output,
                                Span<const PlumeStaticValue> statics = {}) noexcept {
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, statics);
}

// Convert 연결 하나를 더한다(빈 성분 이름은 None — 핀 전체).
void FlowConnect(ScriptEnv& env, PlumeConvertNodeProperties& properties, StringView fromPin,
                 StringView fromComponent, StringView toPin, StringView toComponent) noexcept {
    PlumeConvertConnection connection;
    connection.fromPin = env.Intern(fromPin);
    connection.fromComponent = fromComponent.IsEmpty() ? Name() : env.Intern(fromComponent);
    connection.toPin = env.Intern(toPin);
    connection.toComponent = toComponent.IsEmpty() ? Name() : env.Intern(toComponent);
    Need(properties.connections.TryPushBack(connection).IsOk(), "connection failed");
}

float FlowAgeAt(const PlumeCompiledScript& compiled, usize row) noexcept {
    ScriptRun run(compiled, FlowRows);
    run.Execute();
    return run.OutFloat("Particles.Age", 0, row);
}

} // namespace

TEST(PlumeCompiler_ScriptStaticSwitchBool) {
    // 노출하지 않은 bool 분기는 inputParameter 이름의 static 값으로 고른다(없으면 0 — false).
    ScriptEnv env;
    for (const int32 flag : {1, 0}) {
        ScriptDoc doc(env);
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Bool;
        properties.inputParameter = env.Intern("UseFast");
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        const Guid broken = FlowBrokenSource(doc);
        doc.SetValue(choose, "Value if true", FloatBytes({FlowTrueValue}));
        doc.Connect(broken, "Particles.Missing", choose, "Value if false");
        const FlowAgeGraph graph = FlowWriteAge(doc, choose, "Value");
        const PlumeStaticValue statics[] = {{env.Intern("UseFast"), flag}};
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output, statics);
        if (flag != 0) {
            // 고르지 않은 false 쪽의 망가진 근원은 낮추지 않는다.
            REQUIRE(compiled.succeeded);
            CHECK(FlowAgeAt(compiled, 0) == FlowTrueValue);
        } else {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::AttributeNotWritten,
                              "Particles.Missing"));
        }
    }
}

TEST(PlumeCompiler_ScriptStaticSwitchIntegerPin) {
    // 노출한 정수 선택자는 static 입력 노드 값이다. 범위 밖은 끝 경우로 자르고(UE clamp)
    // StaticSwitchOutOfRange Warning을 남긴다.
    ScriptEnv env;
    for (const int32 mode : {FlowChosenCase, FlowOutOfRangeCase}) {
        ScriptDoc doc(env);
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Integer;
        properties.caseCount = FlowIntegerCases;
        properties.exposeAsPin = true;
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        const Guid selector = doc.Input("Mode", "int", PlumeInputUsage::Parameter, true);
        doc.Connect(selector, "Output", choose, "Selector");
        for (int32 index = 0; index < FlowIntegerCases; ++index) {
            const StringView pins[] = {"Value if 0", "Value if 1", "Value if 2"};
            doc.SetValue(choose, pins[index],
                         FloatBytes({FlowCaseBase + static_cast<float>(index)}));
        }

        const FlowAgeGraph graph = FlowWriteAge(doc, choose, "Value");
        const PlumeStaticValue statics[] = {{env.Intern("Mode"), mode}};
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output, statics);
        REQUIRE(compiled.succeeded);
        CHECK(FlowAgeAt(compiled, 0) == FlowCaseBase + static_cast<float>(FlowChosenCase));
        if (mode == FlowChosenCase) {
            CHECK(compiled.messages.IsEmpty());
        } else {
            REQUIRE(OnlyWarning(compiled, PlumeCompileMessageCode::StaticSwitchOutOfRange, "5"));
            CHECK(compiled.messages[0].node == choose);
        }
    }
}

TEST(PlumeCompiler_ScriptStaticSwitchEnum) {
    // enum 분기는 보이는 enum 값으로 경우를 찾는다(PlumeExecutionState::Complete = 3). 숨긴
    // Disabled(UE UMETA(Hidden))는 경우가 아니고, 맞는 경우가 없으면 값을 경우 번호로 잘라(끝 경우
    // Complete) Warning을 남긴다.
    ScriptEnv env;
    const StringView cases[] = {"Value if Active", "Value if Inactive", "Value if InactiveClear",
                                "Value if Complete"};
    for (const int32 state :
         {static_cast<int32>(PlumeExecutionState::Complete),
          static_cast<int32>(PlumeExecutionState::Disabled), FlowOutOfRangeEnum}) {
        ScriptDoc doc(env);
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Enum;
        properties.enumType = env.Intern(PlumeExecutionStateTypeName);
        properties.inputParameter = env.Intern("State");
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            doc.SetValue(choose, cases[index],
                         FloatBytes({FlowCaseBase + static_cast<float>(index)}));
        }

        const FlowAgeGraph graph = FlowWriteAge(doc, choose, "Value");
        const PlumeStaticValue statics[] = {{env.Intern("State"), state}};
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output, statics);
        REQUIRE(compiled.succeeded);
        const int32 complete = static_cast<int32>(PlumeExecutionState::Complete);
        CHECK(FlowAgeAt(compiled, 0) == FlowCaseBase + static_cast<float>(complete));
        CHECK(compiled.messages.Size() == (state == complete ? 0u : 1u));
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::StaticSwitchOutOfRange) ==
              (state == complete ? 0u : 1u));
    }
}

TEST(PlumeCompiler_ScriptStaticNotResolved) {
    // static 핀에 static이 아닌 값을 이으면 오류다.
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeStaticSwitchNodeProperties properties(env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.exposeAsPin = true;
    env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    const Guid dynamic = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
    doc.Connect(dynamic, "Output", choose, "Selector");
    const FlowAgeGraph graph = FlowWriteAge(doc, choose, "Value");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::StaticNotResolved, ""));
    CHECK(compiled.messages[0].node == choose);
    CHECK(compiled.messages[0].pin == env.Intern("Selector"));
}

TEST(PlumeCompiler_ScriptSelectStaticSelector) {
    // static 값이 들어오는 Select 선택자도 모든 경우를 컴파일한다(UE — 고르지 않은 쪽의 결함도
    // 오류다). 값은 실행 때 고른다.
    ScriptEnv env;
    for (const bool broken : {true, false}) {
        ScriptDoc doc(env);
        PlumeSelectNodeProperties properties(env.allocator);
        properties.selectorType = env.Intern("bool");
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::Select, properties);
        const Guid flag = doc.Input("Flag", "bool", PlumeInputUsage::Parameter, true);
        doc.Connect(flag, "Output", choose, "Selector");
        if (broken) {
            doc.Connect(FlowBrokenSource(doc), "Particles.Missing", choose, "Value if True");
        } else {
            doc.SetValue(choose, "Value if True", FloatBytes({FlowTrueValue}));
        }

        doc.SetValue(choose, "Value if False", FloatBytes({FlowFalseValue}));
        const FlowAgeGraph graph = FlowWriteAge(doc, choose, "Value");
        const PlumeStaticValue statics[] = {{env.Intern("Flag"), 0}};
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output, statics);
        if (broken) {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::AttributeNotWritten,
                              "Particles.Missing"));
        } else {
            REQUIRE(compiled.succeeded);
            CHECK(FlowAgeAt(compiled, 0) == FlowFalseValue);
        }
    }
}

TEST(PlumeCompiler_ScriptIfDynamicCondition) {
    // If 조건이 bool 속성(int32 열을 bool로 읽는다)이면 행마다 고른다.
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumePinListProperties properties(env.allocator);
    env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid branch = doc.Add(PlumeNodeKind::If, properties);
    const FlowAgeGraph graph = FlowWriteAge(doc, branch, "Value");
    const Guid get = doc.MapGet({{"Particles.Flag", "bool"}});
    doc.Connect(graph.map, "Output", get, "Source");
    doc.Connect(get, "Particles.Flag", branch, "Condition");
    doc.SetValue(branch, "Value if True", FloatBytes({FlowTrueValue}));
    doc.SetValue(branch, "Value if False", FloatBytes({FlowFalseValue}));
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Flag"), PlumeTypes::Bool}};
    const PlumeCompiledScript compiled =
        doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, FlowRows);
    for (usize row = 0; row < FlowRows; ++row) {
        // UE bool 열: 참은 −1(모든 bit), 거짓은 0.
        run.SetInt("Particles.Flag", 0, row, row % 2 == 0 ? -1 : 0);
    }

    run.Execute();
    for (usize row = 0; row < FlowRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) ==
              (row % 2 == 0 ? FlowTrueValue : FlowFalseValue));
        // 쓰지 않은 bool 속성은 입력 그대로다.
        CHECK(run.OutInt("Particles.Flag", 0, row) == (row % 2 == 0 ? -1 : 0));
    }
}

TEST(PlumeCompiler_ScriptUsageAndTargetSelect) {
    // 단계 선택은 입자(Particle), 대상 선택은 CPU VM 경우만 낮춘다.
    ScriptEnv env;
    const PlumeNodeKind kinds[] = {PlumeNodeKind::UsageSelect, PlumeNodeKind::TargetSelect};
    const StringView chosen[] = {"Value if Particle", "Value if CPU VM"};
    const StringView other[] = {"Value if Emitter", "Value if GPU Shader"};
    for (usize index = 0; index < 2; ++index) {
        ScriptDoc doc(env);
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(kinds[index], properties);
        const Guid broken = FlowBrokenSource(doc);
        doc.SetValue(choose, chosen[index], FloatBytes({FlowStoredAge}));
        doc.Connect(broken, "Particles.Missing", choose, other[index]);
        const FlowAgeGraph graph = FlowWriteAge(doc, choose, "Value");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(compiled.succeeded);
        CHECK(FlowAgeAt(compiled, 0) == FlowStoredAge);
    }
}

TEST(PlumeCompiler_ScriptConvertComponents) {
    // Convert: Out(vec2) = (In.Y, In.X), Count(float) = N(int) 전체 핀(I2F). 잇지 않은 성분은
    // 0이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeConvertNodeProperties properties(env.allocator);
    env.Pins(properties.inputs, {{"In", "vec3"}, {"N", "int"}});
    env.Pins(properties.outputs, {{"Out", "vec2"}, {"Count", "float"}, {"Rest", "vec2"}});
    FlowConnect(env, properties, "In", "Y", "Out", "X");
    FlowConnect(env, properties, "In", "X", "Out", "Y");
    FlowConnect(env, properties, "N", "", "Count", "");
    FlowConnect(env, properties, "In", "Z", "Rest", "Y");

    const Guid convert = doc.Add(PlumeNodeKind::Convert, properties);
    const Guid map = FlowMapInput(doc);
    const Guid get = doc.MapGet({{"Particles.Velocity", "vec3"}, {"Engine.ExecIndex", "int"}});
    const Guid set = doc.MapSet(
        {{"Particles.Size", "vec2"}, {"Particles.Age", "float"}, {"Particles.Rest", "vec2"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Velocity", convert, "In");
    doc.Connect(get, "Engine.ExecIndex", convert, "N");
    doc.Connect(convert, "Out", set, "Particles.Size");
    doc.Connect(convert, "Count", set, "Particles.Age");
    doc.Connect(convert, "Rest", set, "Particles.Rest");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, FlowRows);
    for (usize row = 0; row < FlowRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            run.SetFloat("Particles.Velocity", component, row,
                         static_cast<float>(row * 10 + component));
        }
    }

    run.Execute();
    for (usize row = 0; row < FlowRows; ++row) {
        const float base = static_cast<float>(row * 10);
        CHECK(run.OutFloat("Particles.Size", 0, row) == base + 1.0f);
        CHECK(run.OutFloat("Particles.Size", 1, row) == base);
        CHECK(run.OutFloat("Particles.Age", 0, row) == static_cast<float>(row));
        CHECK(run.OutFloat("Particles.Rest", 0, row) == 0.0f);
        CHECK(run.OutFloat("Particles.Rest", 1, row) == base + 2.0f);
    }
}

TEST(PlumeCompiler_ScriptConvertSharedName) {
    // 입력·출력이 같은 이름 "V"인 성분 재배치다(UE Convert `Vector3f` → `Vector3f` — PUD115).
    // 출력 간선 키는 "V#Out", 연결의 toPin은 목록 이름 "V"다. 결과는 (In.Z, In.Y, In.X)다.
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeConvertNodeProperties properties(env.allocator);
    env.Pins(properties.inputs, {{"V", "vec3"}});
    env.Pins(properties.outputs, {{"V", "vec3"}});
    FlowConnect(env, properties, "V", "Z", "V", "X");
    FlowConnect(env, properties, "V", "Y", "V", "Y");
    FlowConnect(env, properties, "V", "X", "V", "Z");

    const Guid convert = doc.Add(PlumeNodeKind::Convert, properties);
    const Guid map = FlowMapInput(doc);
    const Guid get = doc.MapGet({{"Particles.Velocity", "vec3"}});
    const Guid set = doc.MapSet({{"Particles.Velocity", "vec3"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Velocity", convert, "V");
    doc.Connect(convert, "V#Out", set, "Particles.Velocity");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, FlowRows);
    for (usize row = 0; row < FlowRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            run.SetFloat("Particles.Velocity", component, row,
                         static_cast<float>(row * 10 + component));
        }
    }

    run.Execute();
    for (usize row = 0; row < FlowRows; ++row) {
        const float base = static_cast<float>(row * 10);
        CHECK(run.OutFloat("Particles.Velocity", 0, row) == base + 2.0f);
        CHECK(run.OutFloat("Particles.Velocity", 1, row) == base + 1.0f);
        CHECK(run.OutFloat("Particles.Velocity", 2, row) == base);
    }
}

TEST(PlumeCompiler_ScriptConvertInvalidComponent) {
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeConvertNodeProperties properties(env.allocator);
    env.Pins(properties.inputs, {{"In", "vec3"}});
    env.Pins(properties.outputs, {{"Out", "float"}});
    FlowConnect(env, properties, "In", "Q", "Out", "Value");
    const Guid convert = doc.Add(PlumeNodeKind::Convert, properties);
    doc.SetValue(convert, "In", FloatBytes({1.0f, 2.0f, 3.0f}));
    const FlowAgeGraph graph = FlowWriteAge(doc, convert, "Out");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidComponent, "Q"));
    CHECK(compiled.messages[0].node == convert);
}

TEST(PlumeCompiler_ScriptConvertUnknownTarget) {
    // 연결의 toPin은 출력 목록 이름이다. 같은 이름 출력의 키 "V#Out"을 적으면 맞는 출력이 없어
    // 메시지다(성분이 조용히 0이 되지 않는다 — PUD115).
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeConvertNodeProperties properties(env.allocator);
    env.Pins(properties.inputs, {{"V", "vec3"}});
    env.Pins(properties.outputs, {{"V", "vec3"}});
    FlowConnect(env, properties, "V", "X", "V#Out", "X");
    const Guid convert = doc.Add(PlumeNodeKind::Convert, properties);
    doc.SetValue(convert, "V", FloatBytes({1.0f, 2.0f, 3.0f}));
    PlumeConvertNodeProperties take(env.allocator);
    env.Pins(take.inputs, {{"In", "vec3"}});
    env.Pins(take.outputs, {{"Out", "float"}});
    FlowConnect(env, take, "In", "X", "Out", "");
    const Guid split = doc.Add(PlumeNodeKind::Convert, take);
    doc.Connect(convert, "V#Out", split, "In");
    const FlowAgeGraph graph = FlowWriteAge(doc, split, "Out");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidComponent, "V#Out"));
    CHECK(compiled.messages[0].node == convert);
}

TEST(PlumeCompiler_ScriptAutoConvert) {
    // AutoConvert: 입력 타입은 근원 출력 핀, 출력 타입은 소비 입력 핀이다. vec3 → color는 남는
    // 성분이 0, int → float는 I2F다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid toColor = doc.Add(PlumeNodeKind::AutoConvert, Array<uint8>(env.allocator));
    const Guid toFloat = doc.Add(PlumeNodeKind::AutoConvert, Array<uint8>(env.allocator));
    const Guid map = FlowMapInput(doc);
    const Guid get = doc.MapGet({{"Particles.Velocity", "vec3"}, {"Engine.ExecIndex", "int"}});
    const Guid set = doc.MapSet({{"Particles.Color", "color"}, {"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Velocity", toColor, "In");
    doc.Connect(get, "Engine.ExecIndex", toFloat, "In");
    doc.Connect(toColor, "Out", set, "Particles.Color");
    doc.Connect(toFloat, "Out", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, FlowRows);
    for (usize row = 0; row < FlowRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            run.SetFloat("Particles.Velocity", component, row,
                         static_cast<float>(row + component + 1));
        }
    }

    run.Execute();
    for (usize row = 0; row < FlowRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.OutFloat("Particles.Color", component, row) ==
                  static_cast<float>(row + component + 1));
        }

        CHECK(run.OutFloat("Particles.Color", 3, row) == 0.0f);
        CHECK(run.OutFloat("Particles.Age", 0, row) == static_cast<float>(row));
    }
}

TEST(PlumeCompiler_ScriptAutoConvertUnresolved) {
    // 잇지 않은 AutoConvert 입력은 타입을 정할 수 없다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid convert = doc.Add(PlumeNodeKind::AutoConvert, Array<uint8>(env.allocator));
    const FlowAgeGraph graph = FlowWriteAge(doc, convert, "Out");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::UnresolvedConversion, ""));
    CHECK(compiled.messages[0].node == convert);
}

TEST(PlumeCompiler_ScriptRerouteChain) {
    // 재경유 노드는 값과 맵을 그대로 넘긴다(사슬 둘).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = FlowMapInput(doc);
    const Guid mapHop = doc.AddReroute();
    const Guid first = doc.AddReroute();
    const Guid second = doc.AddReroute();
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    const Guid value = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
    doc.Connect(map, "Output", mapHop, "In");
    doc.Connect(mapHop, "Out", set, "Source");
    doc.Connect(value, "Output", first, "In");
    doc.Connect(first, "Out", second, "In");
    doc.Connect(second, "Out", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = FlowCompile(doc, output);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, FlowRows);
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(FlowDeltaTime));
    run.Execute();
    CHECK(run.OutFloat("Particles.Age", 0, 0) == FlowDeltaTime);
}

TEST(PlumeCompiler_ScriptDisabledMapSetPassesThrough) {
    // 비활성 MapSet은 Source → Dest로 맵만 넘긴다(쓰기는 없다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = FlowMapInput(doc);
    const Guid first = doc.MapSet({{"Particles.Age", "float"}});
    const Guid disabled = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", disabled, "Source");
    doc.Connect(disabled, "Dest", output, "Source");
    doc.SetValue(first, "Particles.Age", FloatBytes({FlowTrueValue}));
    doc.SetValue(disabled, "Particles.Age", FloatBytes({FlowFalseValue}));
    doc.Disable(disabled);
    const PlumeCompiledScript compiled = FlowCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(FlowAgeAt(compiled, 0) == FlowTrueValue);
}

TEST(PlumeCompiler_ScriptDisabledNodeUsed) {
    // 통과 쌍이 없는 비활성 노드의 출력을 쓰면 오류다(같은 출력을 두 번 써도 메시지 하나).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid value = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
    const Guid add = doc.Op("Numeric::Add");
    doc.Connect(value, "Output", add, "A");
    doc.Connect(value, "Output", add, "B");
    doc.Disable(value);
    const FlowAgeGraph graph = FlowWriteAge(doc, add, "Result");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::DisabledNodeUsed, ""));
    CHECK(compiled.messages[0].node == value);
}

TEST(PlumeCompiler_ScriptCycle) {
    // first.A ← second.Result, second.A ← first.Result: 순환은 한 번 알린다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid first = doc.Op("Numeric::Add");
    const Guid second = doc.Op("Numeric::Add");
    const Guid step = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
    doc.Connect(second, "Result", first, "A");
    doc.Connect(first, "Result", second, "A");
    doc.Connect(step, "Output", first, "B");
    doc.Connect(step, "Output", second, "B");
    const FlowAgeGraph graph = FlowWriteAge(doc, second, "Result");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::GraphCycle, ""));
    CHECK(compiled.messages[0].node == second);
}

TEST(PlumeCompiler_ScriptOpTypeRules) {
    ScriptEnv env;
    {
        // 잇지 않은 genericNumeric 입력은 UnresolvedNumeric이다(UE ResolveNumerics).
        ScriptDoc doc(env);
        const Guid add = doc.Op("Numeric::Add");
        const Guid step = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
        doc.Connect(step, "Output", add, "A");
        const FlowAgeGraph graph = FlowWriteAge(doc, add, "Result");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::UnresolvedNumeric, ""));
        CHECK(compiled.messages[0].pin == env.Intern("B"));
    }

    {
        // 위치 + 위치는 UE Add 입력 검사 Warning이고 컴파일은 이어진다(결과는 위치).
        ScriptDoc doc(env);
        const Guid add = doc.Op("Numeric::Add");
        const Guid owner =
            doc.Input("Engine.Owner.Position", "position", PlumeInputUsage::Parameter);
        doc.Connect(owner, "Output", add, "A");
        doc.Connect(owner, "Output", add, "B");
        const FlowAgeGraph graph =
            FlowWriteAge(doc, add, "Result", "Particles.Position", "position");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(OnlyWarning(compiled, PlumeCompileMessageCode::AddPositions, "Numeric::Add"));
        CHECK(compiled.messages[0].node == add);
        ScriptRun run(compiled, FlowRows);
        run.SetUniform("Engine.Owner.Position", 0, FloatBits(5.0f));
        run.Execute();
        CHECK(run.OutFloat("Particles.Position", 0, 0) == 10.0f);
    }

    {
        // Mul은 위치를 받지 않는다(UE NoPositionTypeCheck — Warning).
        ScriptDoc doc(env);
        const Guid mul = doc.Op("Numeric::Mul");
        const Guid owner =
            doc.Input("Engine.Owner.Position", "position", PlumeInputUsage::Parameter);
        const Guid step = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
        doc.Connect(owner, "Output", mul, "A");
        doc.Connect(step, "Output", mul, "B");
        const FlowAgeGraph graph =
            FlowWriteAge(doc, mul, "Result", "Particles.Position", "position");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(OnlyWarning(compiled, PlumeCompileMessageCode::PositionOperand, "Numeric::Mul"));
        ScriptRun run(compiled, FlowRows);
        run.SetUniform("Engine.Owner.Position", 1, FloatBits(4.0f));
        run.SetUniform("Engine.DeltaTime", 0, FloatBits(FlowDeltaTime));
        run.Execute();
        CHECK(run.OutFloat("Particles.Position", 1, 0) == 4.0f * FlowDeltaTime);
    }

    {
        // 위치 − 위치는 vec3다(UE Subtract custom 출력 타입).
        ScriptDoc doc(env);
        const Guid subtract = doc.Op("Numeric::Subtract");
        const Guid owner =
            doc.Input("Engine.Owner.Position", "position", PlumeInputUsage::Parameter);
        const Guid simulation =
            doc.Input("Engine.Emitter.SimulationPosition", "position", PlumeInputUsage::Parameter);
        doc.Connect(owner, "Output", subtract, "A");
        doc.Connect(simulation, "Output", subtract, "B");
        const FlowAgeGraph graph =
            FlowWriteAge(doc, subtract, "Result", "Particles.Offset", "vec3");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, FlowRows);
        run.SetUniform("Engine.Owner.Position", 0, FloatBits(5.0f));
        run.SetUniform("Engine.Emitter.SimulationPosition", 0, FloatBits(2.0f));
        run.Execute();
        CHECK(run.OutFloat("Particles.Offset", 0, 0) == 3.0f);
    }

    {
        // int + int는 정수 덧셈, int × float는 Largest(float)로 I2F 뒤 곱이다.
        ScriptDoc doc(env);
        const Guid add = doc.Op("Numeric::Add");
        const Guid mul = doc.Op("Numeric::Mul");
        const Guid index = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
        const Guid step = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
        doc.Connect(index, "Output", add, "A");
        doc.Connect(index, "Output", add, "B");
        doc.Connect(index, "Output", mul, "A");
        doc.Connect(step, "Output", mul, "B");
        const Guid map = FlowMapInput(doc);
        const Guid set = doc.MapSet({{"Particles.Twice", "int"}, {"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(add, "Result", set, "Particles.Twice");
        doc.Connect(mul, "Result", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = FlowCompile(doc, output);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, FlowRows);
        run.SetUniform("Engine.DeltaTime", 0, FloatBits(FlowDeltaTime));
        run.Execute();
        for (usize row = 0; row < FlowRows; ++row) {
            CHECK(run.OutInt("Particles.Twice", 0, row) == static_cast<int32>(row * 2));
            CHECK(run.OutFloat("Particles.Age", 0, row) == static_cast<float>(row) * FlowDeltaTime);
        }
    }
}

TEST(PlumeCompiler_ScriptUnsupportedNodes) {
    // 맵 반복 노드는 시뮬레이션 단계(PU10)다. 사용자 코드 노드는 PU4d4가 낮춘다
    // (PlumeScriptCodeTests).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = FlowMapInput(doc);
    const Guid loop = doc.Add(PlumeNodeKind::MapFor, PlumePinListProperties(env.allocator));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", loop, "Source");
    doc.Connect(loop, "Dest", output, "Source");
    REQUIRE(OnlyMessage(FlowCompile(doc, output), PlumeCompileMessageCode::UnsupportedNode,
                        PlumeNodeTypeName(PlumeNodeKind::MapFor)));
}

TEST(PlumeCompiler_ScriptInvalidPinValue) {
    // 저장한 핀 값 byte 수가 타입과 다르면 오류다(float 핀에 8 byte).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = FlowMapInput(doc);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(set, "Particles.Age", IntBytes({1, 2}));
    const PlumeCompiledScript compiled = FlowCompile(doc, output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidPinValue, "float"));
    CHECK(compiled.messages[0].pin == env.Intern("Particles.Age"));
}

TEST(PlumeCompiler_ScriptUnreadablePinValue) {
    // PlumePinValue Record로 읽을 수 없는 핀 값은 메시지 하나다(값 해석에서 다시 알리지 않는다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = FlowMapInput(doc);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetRawValue(set, "Particles.Age", {1, 2, 3});
    const PlumeCompiledScript compiled = FlowCompile(doc, output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidPinValue, ""));
    CHECK(compiled.messages[0].pin == env.Intern("Particles.Age"));
}

TEST(PlumeCompiler_ScriptConvertRejects) {
    // 핀 전체 연결은 성분 수가 같아야 하고(vec3 → float), 없는 입력 핀은 결함이다.
    ScriptEnv env;
    const StringView fromPins[] = {"In", "Nope"};
    for (const StringView fromPin : fromPins) {
        ScriptDoc doc(env);
        PlumeConvertNodeProperties properties(env.allocator);
        env.Pins(properties.inputs, {{"In", "vec3"}});
        env.Pins(properties.outputs, {{"Out", "float"}});
        FlowConnect(env, properties, fromPin, "", "Out", "");
        const Guid convert = doc.Add(PlumeNodeKind::Convert, properties);
        doc.SetValue(convert, "In", FloatBytes({1.0f, 2.0f, 3.0f}));
        const FlowAgeGraph graph = FlowWriteAge(doc, convert, "Out");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidComponent, fromPin));
        CHECK(compiled.messages[0].pin == env.Intern("Out"));
    }
}

TEST(PlumeCompiler_ScriptDirectConnectionTypes) {
    ScriptEnv env;
    {
        // int 출력을 float 입력에 바로 이으면 성분을 바꾼다(UE int ↔ float 대입).
        ScriptDoc doc(env);
        const Guid index = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
        const FlowAgeGraph graph = FlowWriteAge(doc, index, "Output");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, FlowRows);
        run.Execute();
        for (usize row = 0; row < FlowRows; ++row) {
            CHECK(run.OutFloat("Particles.Age", 0, row) == static_cast<float>(row));
        }
    }

    // 위치 → vec3는 대입할 수 없다(엄격 모드 — PUD51).
    ScriptDoc doc(env);
    const Guid owner = doc.Input("Engine.Owner.Position", "position", PlumeInputUsage::Parameter);
    const FlowAgeGraph graph = FlowWriteAge(doc, owner, "Output", "Particles.Offset", "vec3");
    const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::IncompatiblePinType, "position"));
    CHECK(compiled.messages[0].node == graph.set);
    CHECK(compiled.messages[0].pin == env.Intern("Particles.Offset"));
}

TEST(PlumeCompiler_ScriptDisabledPassThroughEdges) {
    ScriptEnv env;
    {
        // 비활성 재경유는 값을 그대로 넘긴다(NodeGraph 기본 통과 쌍).
        ScriptDoc doc(env);
        const Guid value = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
        const Guid hop = doc.AddReroute();
        doc.Connect(value, "Output", hop, "In");
        doc.Disable(hop);
        const FlowAgeGraph graph = FlowWriteAge(doc, hop, "Out");
        const PlumeCompiledScript compiled = FlowCompile(doc, graph.output);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, FlowRows);
        run.SetUniform("Engine.DeltaTime", 0, FloatBits(FlowDeltaTime));
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == FlowDeltaTime);
    }

    // 통과 입력을 잇지 않은 비활성 MapSet은 빈 맵을 넘긴다(쓰는 속성 없음).
    ScriptDoc doc(env);
    const Guid disabled = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(disabled, "Dest", output, "Source");
    doc.SetValue(disabled, "Particles.Age", FloatBytes({FlowTrueValue}));
    doc.Disable(disabled);
    const PlumeCompiledScript compiled = FlowCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.attributesWritten.IsEmpty());
    CHECK(compiled.particleLayout.VariableCount() == 0);
}

} // namespace rocks::plume_compiler_test
