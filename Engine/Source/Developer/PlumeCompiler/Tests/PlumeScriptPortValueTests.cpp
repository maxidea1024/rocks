#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <PlumeSchema/PlumeConvertConnection.generated.h>
#include <PlumeSchema/PlumePinNames.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU8b1 포트 값·맵 읽기·쓰기 시험이다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md
// 9.8.2·9.8.4·9.8.11절): 넘기는 자리, 마커, 소비 금지, 받는 통로의 연결 없음, 함수가 돌려주는
// 포트, 포트 Input usage, 외부 이름·사슬·기본값·Binding 읽기, 쓰기와 mapWrites.
namespace rocks::plume_value_port_test {

using namespace plume_compiler_test;

namespace {

using Code = PlumeCompileMessageCode;

// 입자 갱신 단계 map → set{Particles.X} → 출력과 Scale 호출(result → Particles.X)이다. 시험이
// Scale의 Fixture 핀에 포트 값을 잇는다.
struct PortValueStage {
    explicit PortValueStage(PortScriptEnv& environment) noexcept
        : env(environment), doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        scale = PortCall(doc, env.ports.port, "Scale");
        set = doc.MapSet({{"Particles.X", "float"}});
        output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(scale, "result", set, "Particles.X");
        doc.Connect(set, "Dest", output, "Source");
    }

    // map에서 이름 name을 타입 type으로 읽는 MapGet이다.
    Guid Get(StringView name, StringView type = "PlumeFixturePort") noexcept {
        const Guid get = doc.MapGet({{name, type}});
        doc.Connect(map, "Output", get, "Source");
        return get;
    }

    PlumeCompiledScript Compile(PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float}};
        return doc.Compile(output, role, attributes);
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    Guid map;
    Guid scale;
    Guid set;
    Guid output;
};

// Scale → Particles.X 간선을 뗀다(시험이 다른 노드 출력을 Particles.X에 잇는다).
void PortValueDetachScale(PortValueStage& stage) noexcept {
    Array<nodegraph::GraphEdge>& edges = stage.doc.Main().edges;
    for (usize index = 0; index < edges.Size(); ++index) {
        if (edges[index].fromNode == stage.scale) {
            edges[index] = edges.Last();
            (void)edges.TryPopBack();
            return;
        }
    }

    platform::Fatal("Plume port test scale edge is missing");
}

const PlumeCompiledPort* PortNamed(PortScriptEnv& env, const PlumeCompiledScript& compiled,
                                   StringView name) noexcept {
    for (const PlumeCompiledPort& port : compiled.ports) {
        if (env.Text(port.name) == name) {
            return &port;
        }
    }

    return nullptr;
}

} // namespace

TEST(PlumeCompiler_PortValues) {
    PortScriptEnv env;
    // 넘기는 자리: Reroute·StaticSwitch 고른 경우 → 호출. 원소 하나.
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        const Guid reroute = stage.doc.AddReroute();
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Bool;
        properties.switchConstant = env.Intern("Emitter.LocalSpace");
        env.Pins(properties.outputs, {{"Value", "PlumeFixturePort"}});
        const Guid choose = stage.doc.Add(PlumeNodeKind::StaticSwitch, properties);
        stage.doc.Connect(port, "Output", reroute, "In");
        stage.doc.Connect(reroute, "Out", choose, "Value if false");
        stage.doc.Connect(choose, "Value", stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        CHECK(compiled.ports.Size() == 1 && compiled.externals.Size() == 1);
    }

    // Missing 마커가 Reroute를 지나 멤버 핀에서 메시지 하나(subject 변수 이름).
    {
        PortValueStage stage(env);
        const Guid get = stage.Get("Local.Fx");
        const Guid reroute = stage.doc.AddReroute();
        stage.doc.Connect(get, "Local.Fx", reroute, "In");
        stage.doc.Connect(reroute, "Out", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::PortValueMissing, "Local.Fx"));
    }

    // StaticSwitch가 고른 경우의 Missing 마커도 넘겨져 멤버 핀에서 메시지 하나다.
    {
        PortValueStage stage(env);
        const Guid get = stage.Get("Local.Fx");
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Bool;
        properties.switchConstant = env.Intern("Emitter.LocalSpace");
        env.Pins(properties.outputs, {{"Value", "PlumeFixturePort"}});
        const Guid choose = stage.doc.Add(PlumeNodeKind::StaticSwitch, properties);
        stage.doc.Connect(get, "Local.Fx", choose, "Value if false");
        stage.doc.Connect(choose, "Value", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::PortValueMissing, "Local.Fx"));
    }

    // 멤버가 오류 값이면 메시지가 더 나지 않는다(포트 Input의 SystemConstant usage 하나뿐).
    {
        PortValueStage stage(env);
        const Guid port =
            PortInput(stage.doc, "Port", "PlumeFixturePort", true, PlumeInputUsage::SystemConstant);
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }

    // 포트 타입 Input usage TranslatorConstant·RapidIterationParameter도 UnsupportedType이다.
    for (const PlumeInputUsage usage :
         {PlumeInputUsage::TranslatorConstant, PlumeInputUsage::RapidIterationParameter}) {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port", "PlumeFixturePort", true, usage);
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }

    // 소비 금지: 포트 값 → Op·코드 노드 핀은 UnsupportedType 하나다.
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        const Guid add = stage.doc.Op("Numeric::Add");
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        stage.doc.Connect(port, "Output", add, "A");
        const Guid other = stage.doc.MapSet({{"Particles.X", "float"}});
        stage.doc.Connect(stage.set, "Dest", other, "Source");
        stage.doc.Connect(add, "Result", other, "Particles.X");
        for (nodegraph::GraphEdge& edge : stage.doc.Main().edges) {
            if (edge.toNode == stage.output) {
                edge.fromNode = other;
            }
        }

        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::UnsupportedType) == 1 && !compiled.succeeded);
    }

    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        PlumeCustomCodeNodeProperties properties(env.allocator);
        Need(properties.code.TryAssign("Out = 1.0;").IsOk(), "code failed");
        env.Pins(properties.inputs, {{"Thing", "PlumeFixturePort"}});
        env.Pins(properties.outputs, {{"Out", "float"}});
        const Guid custom = stage.doc.Add(PlumeNodeKind::CustomCode, properties);
        stage.doc.Connect(port, "Output", custom, "Thing");
        stage.doc.Connect(custom, "Out", stage.set, "Particles.X");
        // Scale 연결을 끊는다(set이 코드 노드를 읽는다).
        PortValueDetachScale(stage);
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::UnsupportedType) == 1 && !compiled.succeeded);
    }

    // 소비 금지: Select 경우·If 값·Convert 입력 핀도 UnsupportedType 하나다(9.8.2절 그 밖의 소비).
    // 다른 경우 핀은 float 저장 값이고 노드 출력(float)이 Particles.X에 이어진다.
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        PlumeSelectNodeProperties properties(env.allocator);
        properties.caseCount = 2;
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = stage.doc.Add(PlumeNodeKind::Select, properties);
        stage.doc.Connect(port, "Output", choose, "Value if 0");
        stage.doc.SetValue(choose, "Value if 1", FloatBytes({1.0f}));
        PortValueDetachScale(stage);
        stage.doc.Connect(choose, "Value", stage.set, "Particles.X");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }

    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid branch = stage.doc.Add(PlumeNodeKind::If, properties);
        stage.doc.Connect(port, "Output", branch, "Value if True");
        stage.doc.SetValue(branch, "Value if False", FloatBytes({1.0f}));
        PortValueDetachScale(stage);
        stage.doc.Connect(branch, "Value", stage.set, "Particles.X");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }

    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        PlumeConvertNodeProperties properties(env.allocator);
        env.Pins(properties.inputs, {{"In", "PlumeFixturePort"}});
        env.Pins(properties.outputs, {{"Out", "float"}});
        PlumeConvertConnection connection;
        connection.fromPin = env.Intern("In");
        connection.toPin = env.Intern("Out");
        Need(properties.connections.TryPushBack(connection).IsOk(), "connection failed");
        const Guid convert = stage.doc.Add(PlumeNodeKind::Convert, properties);
        stage.doc.Connect(port, "Output", convert, "In");
        PortValueDetachScale(stage);
        stage.doc.Connect(convert, "Out", stage.set, "Particles.X");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }

    // 포트 타입 Assignment 대상은 UnsupportedType이다.
    {
        PortValueStage stage(env);
        PlumeAssignmentNodeProperties properties(env.allocator);
        properties.name = env.Intern("Assign");
        env.Pins(properties.targets, {{"Local.Fx", "PlumeFixturePort"}});
        PlumeAssignmentDefault entry(env.allocator);
        Need(properties.defaults.TryPushBack(Move(entry)).IsOk(), "assignment default failed");
        const Guid assign = stage.doc.Add(PlumeNodeKind::Assignment, properties);
        stage.doc.Connect(stage.map, "Output", assign, "Source");
        for (nodegraph::GraphEdge& edge : stage.doc.Main().edges) {
            if (edge.toNode == stage.set && env.Text(edge.toPin) == "Source") {
                edge.fromNode = assign;
                edge.fromPin = env.Intern("Dest");
            }
        }

        const Guid port = PortInput(stage.doc, "Port");
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::UnsupportedType) == 1 && !compiled.succeeded);
    }

    // 코드 노드의 포트 이름 맵 읽기도 UnsupportedType이다(모은 표의 타입이 포트).
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        const Guid write = stage.doc.MapSet({{"Local.Fx", "PlumeFixturePort"}});
        stage.doc.Connect(stage.map, "Output", write, "Source");
        stage.doc.Connect(port, "Output", write, "Local.Fx");
        const Guid code = ScriptCodeNode(env, stage.doc, "Out = Map.Local.Fx;", "float", "Map");
        stage.doc.Connect(write, "Dest", code, "Map");
        PortValueDetachScale(stage);
        stage.doc.Connect(code, "Out", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::UnsupportedType) == 1 && !compiled.succeeded);
    }

    // 연결 없는 MapSet 포트 핀은 PortValueMissing(핀 이름)이다.
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        const Guid write = stage.doc.MapSet({{"Local.Fx", "PlumeFixturePort"}});
        stage.doc.Connect(stage.set, "Dest", write, "Source");
        for (nodegraph::GraphEdge& edge : stage.doc.Main().edges) {
            if (edge.toNode == stage.output) {
                edge.fromNode = write;
            }
        }

        CHECK(OnlyMessage(stage.Compile(), Code::PortValueMissing, "Local.Fx"));
    }

    // 함수가 포트를 돌려준다 → 부른 쪽 호출에 그 원소. 연결 없는 함수 출력 포트 핀은
    // PortValueMissing이다.
    for (const bool linked : {true, false}) {
        ScriptDoc callee(env);
        const Guid parameter = PortInput(callee, "P");
        const Guid out =
            FunctionOutput(callee, PlumeScriptRole::Function, {{"Out", "PlumeFixturePort"}});
        if (linked) {
            callee.Connect(parameter, "Output", out, "Out");
        }

        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        PortValueStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid port = PortInput(stage.doc, "Port");
        const Guid call = CallNode(stage.doc, "Pass", CallScriptId(1), {{"P", "PlumeFixturePort"}},
                                   {{"Out", "PlumeFixturePort"}});
        stage.doc.Connect(port, "Output", call, "P");
        stage.doc.Connect(call, "Out", stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        if (linked) {
            CHECK(compiled.succeeded);
            REQUIRE(compiled.ports.Size() == 1);
            CHECK(compiled.ports[0].node == port);
            CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Request);
        } else {
            CHECK(OnlyMessage(compiled, Code::PortValueMissing, "Out"));
        }
    }

    // 동적 입력(DynamicInput 출력 노드)이 포트를 돌려줘도 부른 쪽 호출에 그 원소다.
    {
        ScriptDoc dynamic(env);
        const Guid parameter = PortInput(dynamic, "P");
        const Guid out = FunctionOutput(dynamic, PlumeScriptRole::DynamicInput,
                                        {{"Output", "PlumeFixturePort"}});
        dynamic.Connect(parameter, "Output", out, "Output");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(2), dynamic);
        PortValueStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid port = PortInput(stage.doc, "Port");
        const Guid call = CallNode(stage.doc, "Pick", CallScriptId(2), {{"P", "PlumeFixturePort"}},
                                   {{"Output", "PlumeFixturePort"}});
        stage.doc.Connect(port, "Output", call, "P");
        stage.doc.Connect(call, "Output", stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded && compiled.messages.IsEmpty());
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].node == port);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Request);
        CHECK(compiled.externals.Size() == 1);
    }
}

TEST(PlumeCompiler_PortMapReads) {
    PortScriptEnv env;
    // User.Fx 읽기 → Parameter 원소 하나(두 MapGet이 읽어도).
    {
        PortValueStage stage(env);
        const Guid first = stage.Get("User.Fx");
        const Guid second = stage.Get("User.Fx");
        const Guid inner = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(first, "User.Fx", inner, "Fixture");
        stage.doc.Connect(second, "User.Fx", stage.scale, "Fixture");
        stage.doc.Connect(inner, "result", stage.scale, "value");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].kind == PlumeCompiledPortKind::Parameter);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::None);
        CHECK(env.Text(compiled.ports[0].mapRead) == "User.Fx");
        CHECK(env.Text(compiled.ports[0].name) == "User.Fx");
        CHECK(compiled.ports[0].node == Guid());
        CHECK(compiled.externals.Size() == 1);
    }

    // 같은 이름을 다른 포트 타입으로·숫자로 읽으면 TypeMismatch다.
    {
        PortValueStage stage(env);
        const Guid first = stage.Get("User.Fx");
        const Guid second = stage.Get("User.Fx", "PlumeFixtureOtherPort");
        const Guid value = PortCall(stage.doc, env.ports.other, "Value");
        stage.doc.Connect(first, "User.Fx", stage.scale, "Fixture");
        stage.doc.Connect(second, "User.Fx", value, "Other");
        stage.doc.Connect(value, "result", stage.scale, "value");
        CHECK(OnlyMessage(stage.Compile(), Code::TypeMismatch, "User.Fx"));
    }

    {
        PortValueStage stage(env);
        const Guid first = stage.Get("User.Fx");
        const Guid second = stage.Get("User.Fx", "float");
        stage.doc.Connect(first, "User.Fx", stage.scale, "Fixture");
        stage.doc.Connect(second, "User.Fx", stage.scale, "value");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::TypeMismatch) == 1 && !compiled.succeeded);
    }

    // 숫자로 먼저 읽고(uniform) 뒤에 포트로 읽어도 TypeMismatch다(포트 읽기가 uniform 테이블을
    // 따로 본다). 앞 MapSet이 사슬에서 먼저 낮춰져 숫자 읽기가 앞선다.
    {
        PortValueStage stage(env);
        const Guid before = stage.doc.MapSet({{"Particles.X", "float"}});
        stage.doc.Connect(stage.map, "Output", before, "Source");
        for (nodegraph::GraphEdge& edge : stage.doc.Main().edges) {
            if (edge.toNode == stage.set && edge.fromNode == stage.map) {
                edge.fromNode = before;
                edge.fromPin = env.Intern("Dest");
            }
        }

        const Guid numeric = stage.Get("User.Fx", "float");
        stage.doc.Connect(numeric, "User.Fx", before, "Particles.X");
        const Guid port = stage.Get("User.Fx");
        stage.doc.Connect(port, "User.Fx", stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::TypeMismatch) == 1 && !compiled.succeeded);
        CHECK(compiled.ports.IsEmpty());
    }

    // 사슬에 쓴 포트를 다른 포트 타입으로 읽으면 TypeMismatch(subject 이름)다.
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        const Guid write = stage.doc.MapSet({{"Local.Fx", "PlumeFixturePort"}});
        stage.doc.Connect(stage.map, "Output", write, "Source");
        stage.doc.Connect(port, "Output", write, "Local.Fx");
        const Guid get = stage.doc.MapGet({{"Local.Fx", "PlumeFixtureOtherPort"}});
        stage.doc.Connect(write, "Dest", get, "Source");
        const Guid value = PortCall(stage.doc, env.ports.other, "Value");
        stage.doc.Connect(get, "Local.Fx", value, "Other");
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        stage.doc.Connect(value, "result", stage.scale, "value");
        CHECK(OnlyMessage(stage.Compile(), Code::TypeMismatch, "Local.Fx"));
    }

    // 같은 근원은 mapRead 글이 byte로 같을 때다: User.Fx와 User.FX는 원소 둘이고 뒤 이름은
    // 대소문자 무시 이름 겹침이라 User.FX#2다(9.8.3절). 원소는 MapGet을 낮출 때 생기고 그 차례는
    // 호출의 입력 받기(RequireInputs) 핀 차례다 — 멤버 핀(Fixture)이 서명 입력(value)보다 먼저다
    // (9.7.4절 핀 차례). 먼저 낮아지는 쪽에 User.Fx를 잇는다.
    {
        PortValueStage stage(env);
        const Guid first = stage.Get("User.Fx");
        const Guid second = stage.Get("User.FX");
        const Guid inner = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(first, "User.Fx", stage.scale, "Fixture");
        stage.doc.Connect(second, "User.FX", inner, "Fixture");
        stage.doc.Connect(inner, "result", stage.scale, "value");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 2);
        CHECK(env.Text(compiled.ports[0].mapRead) != env.Text(compiled.ports[1].mapRead));
        CHECK(PortNamed(env, compiled, "User.Fx") != nullptr);
        CHECK(PortNamed(env, compiled, "User.FX#2") != nullptr);
    }

    // 입자 스크립트의 System.Fx·Emitter.Fx → Parameter(이미터 별칭을 푼 이름).
    for (const StringView name : {StringView("System.Fx"), StringView("Emitter.Fx")}) {
        PortValueStage stage(env);
        stage.doc.emitterName = "Fire";
        const Guid get = stage.Get(name);
        stage.doc.Connect(get, name, stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].kind == PlumeCompiledPortKind::Parameter);
        CHECK(env.Text(compiled.ports[0].mapRead) ==
              (name == "System.Fx" ? "System.Fx" : "Fire.Fx"));
        CHECK(env.Text(compiled.ports[0].sourceEmitter) == "Fire");
    }

    // Engine.Fx → UnsupportedType, Array.Fx → UnsupportedFeature(PU8f 몫). NPC.C.Fx는 User 포트와
    // 같은 Parameter다(12.11.6절 — 컬렉션 풀이는 시스템 포트 근원 단계가 한다).
    {
        PortValueStage stage(env);
        const Guid get = stage.Get("Engine.Fx");
        stage.doc.Connect(get, "Engine.Fx", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }

    {
        PortValueStage stage(env);
        const Guid get = stage.Get("Array.Fx");
        stage.doc.Connect(get, "Array.Fx", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedFeature, "Array.Fx"));
    }

    {
        PortValueStage stage(env);
        const Guid get = stage.Get("NPC.Wind.Fx");
        stage.doc.Connect(get, "NPC.Wind.Fx", stage.scale, "Fixture");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].kind == PlumeCompiledPortKind::Parameter);
        CHECK(env.Text(compiled.ports[0].mapRead) == "NPC.Wind.Fx");
    }

    // 외부 이름 + Custom 연결 기본값 → DefaultPinLinkIgnored(Warning)와 Parameter. Engine.Fx +
    // 연결 기본값 → Warning과 UnsupportedType 둘.
    for (const StringView name : {StringView("User.Fx"), StringView("Engine.Fx")}) {
        PortValueStage stage(env);
        const Guid get = stage.Get(name);
        const Guid fallback = PortInput(stage.doc, "Fallback");
        StringBuilder<> defaultPin(env.allocator);
        Need(defaultPin.TryAppend(name) && defaultPin.TryAppend(PlumeDefaultPinSuffix),
             "default pin failed");
        stage.doc.Connect(fallback, "Output", get, defaultPin.View());
        stage.doc.Connect(get, name, stage.scale, "Fixture");
        const PlumeCompileVariable variables[] = {
            {env.Intern(name), env.ports.port, PlumeDefaultMode::Custom, Name()}};
        stage.doc.variables = variables;
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::DefaultPinLinkIgnored) == 1);
        if (name == "User.Fx") {
            CHECK(compiled.succeeded && compiled.messages.Size() == 1);
            REQUIRE(compiled.ports.Size() == 1);
            CHECK(compiled.ports[0].kind == PlumeCompiledPortKind::Parameter);
        } else {
            CHECK(CountMessages(compiled, Code::UnsupportedType) == 1 &&
                  compiled.messages.Size() == 2);
        }
    }

    // 변수 항목 없는 MapGet의 연결 기본값 → Needed로 그 Input 원소(조용히 버리지 않는다).
    // Custom 연결 기본값도 그 Input 원소이고, 같은 이름을 다시 읽는 둘째 MapGet의 다른 Input
    // 연결은 둘째 원소다.
    for (const bool custom : {false, true}) {
        PortValueStage stage(env);
        const Guid first = stage.Get("Local.Fx");
        const Guid second = stage.Get("Local.Fx");
        const Guid a = PortInput(stage.doc, "A");
        const Guid b = PortInput(stage.doc, "B");
        const Guid inner = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(a, "Output", first, "Local.Fx Default");
        stage.doc.Connect(b, "Output", second, "Local.Fx Default");
        stage.doc.Connect(first, "Local.Fx", inner, "Fixture");
        stage.doc.Connect(second, "Local.Fx", stage.scale, "Fixture");
        stage.doc.Connect(inner, "result", stage.scale, "value");
        const PlumeCompileVariable variables[] = {
            {env.Intern("Local.Fx"), env.ports.port, PlumeDefaultMode::Custom, Name()}};
        if (custom) {
            stage.doc.variables = variables;
        }

        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        CHECK(compiled.ports.Size() == 2);
        CHECK(PortNamed(env, compiled, "A") != nullptr && PortNamed(env, compiled, "B") != nullptr);
    }

    // 포트 Needed 연결 기본값도 숫자처럼 맵 근원을 본다: 단계 맵(Begin Defaults 아님)에서 읽는
    // 기본값 사슬은 InvalidDefaultPinMapSource다.
    {
        PortValueStage stage(env);
        const Guid get = stage.Get("Local.Fx");
        const Guid inner = stage.Get("Local.Y");
        stage.doc.Connect(inner, "Local.Y", get, "Local.Fx Default");
        stage.doc.Connect(get, "Local.Fx", stage.scale, "Fixture");
        CHECK(OnlyMessage(stage.Compile(), Code::InvalidDefaultPinMapSource, "Local.Fx"));
    }

    // Begin Defaults 하나를 두 자리가 함께 쓰면 단계 틀에서 맵 머리가 다를 때(사이에 Local.Q
    // 쓰기) BeginDefaultsShared 하나, 같으면 허용한다(안쪽 Local.Z 읽기는 Fallback 기본값).
    // 메시지는 나중에 낮춘 자리다: scale의 입력 받기 핀 차례(9.7.4절 — 멤버 핀 → 서명 입력)로
    // 멤버 핀 쪽 Local.W가 value 쪽(inner의 Local.X)보다 먼저 낮아진다.
    for (const bool between : {false, true}) {
        PortValueStage stage(env);
        const Guid begin =
            stage.doc.Input("Begin Defaults", "parameterMap", PlumeInputUsage::TranslatorConstant);
        const Guid fallback = PortInput(stage.doc, "Fallback");
        const Guid getX = stage.Get("Local.X");
        const Guid innerX = stage.doc.MapGet({{"Local.Z", "PlumeFixturePort"}});
        const Guid innerW = stage.doc.MapGet({{"Local.Z", "PlumeFixturePort"}});
        const Guid write = stage.doc.MapSet({{"Local.Q", "PlumeFixturePort"}});
        const Guid getW = stage.doc.MapGet({{"Local.W", "PlumeFixturePort"}});
        const Guid inner = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(begin, "Output", innerX, "Source");
        stage.doc.Connect(begin, "Output", innerW, "Source");
        stage.doc.Connect(fallback, "Output", innerX, "Local.Z Default");
        stage.doc.Connect(fallback, "Output", innerW, "Local.Z Default");
        stage.doc.Connect(innerX, "Local.Z", getX, "Local.X Default");
        stage.doc.Connect(innerW, "Local.Z", getW, "Local.W Default");
        stage.doc.Connect(stage.map, "Output", write, "Source");
        stage.doc.Connect(fallback, "Output", write, "Local.Q");
        stage.doc.Connect(between ? write : stage.map, between ? "Dest" : "Output", getW, "Source");
        stage.doc.Connect(getX, "Local.X", inner, "Fixture");
        stage.doc.Connect(getW, "Local.W", stage.scale, "Fixture");
        stage.doc.Connect(inner, "result", stage.scale, "value");
        const PlumeCompiledScript compiled = stage.Compile();
        if (between) {
            CHECK(OnlyMessage(compiled, Code::BeginDefaultsShared, "Local.X"));
        } else {
            CHECK(compiled.succeeded && compiled.messages.IsEmpty());
            REQUIRE(compiled.ports.Size() == 1);
            CHECK(compiled.ports[0].node == fallback);
        }
    }

    // 깊이 2 함수 자기 표의 별칭 없는 이름(Transient.Fx)의 포트 연결 기본값은 PU17까지
    // UnsupportedFeature다(숫자 분류와 같다 — 9.8.4절 기본값 분류).
    {
        ScriptDoc inner(env);
        {
            const ModuleShell shell = MakeModuleShell(inner);
            const Guid get = inner.MapGet({{"Transient.Fx", "PlumeFixturePort"}});
            const Guid scale = PortCall(inner, env.ports.port, "Scale");
            const Guid set = inner.MapSet({{"Particles.X", "float"}});
            inner.Connect(PortInput(inner, "Fallback"), "Output", get, "Transient.Fx Default");
            inner.Connect(shell.map, "Output", get, "Source");
            inner.Connect(shell.map, "Output", set, "Source");
            inner.Connect(get, "Transient.Fx", scale, "Fixture");
            inner.Connect(scale, "result", set, "Particles.X");
            inner.Connect(set, "Dest", shell.output, "Source");
        }

        ScriptDoc outer(env);
        {
            const ModuleShell shell = MakeModuleShell(outer);
            const Guid call = ModuleCall(outer, "Inner", CallScriptId(2));
            outer.Connect(shell.map, "Output", call, "Source");
            outer.Connect(call, "Dest", shell.output, "Source");
        }

        const PlumeCompileVariable custom[] = {
            {env.Intern("Transient.Fx"), env.ports.port, PlumeDefaultMode::Custom, Name()}};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), outer, Span<const PlumeCompileVariable>());
        scripts.Add(CallScriptId(2), inner, custom);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = ModuleCall(doc, "Mod", CallScriptId(1));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float}};
        CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes),
                          Code::UnsupportedFeature, "Transient.Fx"));
    }

    // Binding 모드 → 묶은 이름 읽기, 묶은 이름이 없으면 CannotFindBinding 하나.
    for (const bool written : {true, false}) {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        const Guid write = stage.doc.MapSet({{"Local.Bound", "PlumeFixturePort"}});
        stage.doc.Connect(stage.map, "Output", write, "Source");
        stage.doc.Connect(port, "Output", write, "Local.Bound");
        const Guid get = stage.doc.MapGet({{"Local.Fx", "PlumeFixturePort"}});
        stage.doc.Connect(written ? write : stage.map, written ? "Dest" : "Output", get, "Source");
        stage.doc.Connect(get, "Local.Fx", stage.scale, "Fixture");
        const PlumeCompileVariable variables[] = {{env.Intern("Local.Fx"), env.ports.port,
                                                   PlumeDefaultMode::Binding,
                                                   env.Intern("Local.Bound")}};
        stage.doc.variables = variables;
        const PlumeCompiledScript compiled = stage.Compile();
        if (written) {
            CHECK(compiled.succeeded);
            REQUIRE(compiled.ports.Size() == 1);
            CHECK(compiled.ports[0].node == port);
        } else {
            CHECK(OnlyMessage(compiled, Code::CannotFindBinding, "Local.Bound"));
        }
    }

    // Value 모드·쓰기 없음 → 소비할 때만 PortValueMissing(쓰지 않는 출력은 메시지 없음).
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        const Guid unused =
            stage.doc.MapGet({{"Local.Fx", "PlumeFixturePort"}, {"Particles.X", "float"}});
        stage.doc.Connect(stage.map, "Output", unused, "Source");
        stage.doc.Connect(unused, "Particles.X", stage.scale, "value");
        CHECK(stage.Compile().succeeded);
    }

    // override MapSet <호출>.Curve ← Input → 모듈 안 Module.Curve → 호출: 원소 하나·mapWrites 0.
    {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.Curve", "PlumeFixturePort"}});
        const Guid scale = PortCall(callee, env.ports.port, "Scale");
        const Guid set = callee.MapSet({{"Particles.X", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(get, "Module.Curve", scale, "Fixture");
        callee.Connect(scale, "result", set, "Particles.X");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid port = PortInput(doc, "Curve");
        const Guid override = doc.MapSet({{"Mover.Curve", "PlumeFixturePort"}});
        const Guid call = ModuleCall(doc, "Mover", CallScriptId(1));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", override, "Source");
        doc.Connect(port, "Output", override, "Mover.Curve");
        doc.Connect(override, "Dest", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].node == port && compiled.ports[0].mapWrites.IsEmpty());
    }

    // 시스템 갱신의 System.Fx 쓰기 → mapWrites 하나, System.A·System.B → 둘(쓴 차례), Local.Fx는 0.
    // 포트 쓰기는 인스턴스 layout 열이 아니다. 외부 이름 쓰기는 ExternalConstantWrite다.
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid first = PortInput(doc, "First");
        const Guid second = PortInput(doc, "Second");
        const Guid set = doc.MapSet({{"System.Fx", "PlumeFixturePort"},
                                     {"System.B", "PlumeFixturePort"},
                                     {"System.A", "PlumeFixturePort"},
                                     {"Local.Fx", "PlumeFixturePort"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(first, "Output", set, "System.Fx");
        doc.Connect(second, "Output", set, "System.B");
        doc.Connect(second, "Output", set, "System.A");
        doc.Connect(first, "Output", set, "Local.Fx");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 2);
        const PlumeCompiledPort* firstPort = PortNamed(env, compiled, "First");
        const PlumeCompiledPort* secondPort = PortNamed(env, compiled, "Second");
        REQUIRE(firstPort != nullptr && secondPort != nullptr);
        REQUIRE(firstPort->mapWrites.Size() == 1);
        CHECK(env.Text(firstPort->mapWrites[0]) == "System.Fx");
        REQUIRE(secondPort->mapWrites.Size() == 2);
        CHECK(env.Text(secondPort->mapWrites[0]) == "System.B");
        CHECK(env.Text(secondPort->mapWrites[1]) == "System.A");
        CHECK(compiled.attributesWritten.IsEmpty());
    }

    // 같은 이름을 다시 써도 차례는 처음 쓴 차례다: System.A → System.B → System.A는 [A, B].
    // 마지막 쓰기가 다른 포트면 앞 포트의 mapWrites에서 빠진다(이름마다 가장 늦은 쓰기만 본다).
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid first = PortInput(doc, "First");
        const Guid second = PortInput(doc, "Second");
        const Guid writeA = doc.MapSet({{"System.A", "PlumeFixturePort"}});
        const Guid writeB = doc.MapSet({{"System.B", "PlumeFixturePort"}});
        const Guid writeAgain = doc.MapSet({{"System.A", "PlumeFixturePort"}});
        const Guid writeC = doc.MapSet({{"System.C", "PlumeFixturePort"}});
        const Guid replaceC = doc.MapSet({{"System.C", "PlumeFixturePort"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", writeA, "Source");
        doc.Connect(writeA, "Dest", writeB, "Source");
        doc.Connect(writeB, "Dest", writeAgain, "Source");
        doc.Connect(writeAgain, "Dest", writeC, "Source");
        doc.Connect(writeC, "Dest", replaceC, "Source");
        doc.Connect(replaceC, "Dest", output, "Source");
        doc.Connect(first, "Output", writeA, "System.A");
        doc.Connect(first, "Output", writeB, "System.B");
        doc.Connect(first, "Output", writeAgain, "System.A");
        doc.Connect(first, "Output", writeC, "System.C");
        doc.Connect(second, "Output", replaceC, "System.C");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        CHECK(compiled.succeeded);
        const PlumeCompiledPort* firstPort = PortNamed(env, compiled, "First");
        const PlumeCompiledPort* secondPort = PortNamed(env, compiled, "Second");
        REQUIRE(firstPort != nullptr && secondPort != nullptr);
        REQUIRE(firstPort->mapWrites.Size() == 2);
        CHECK(env.Text(firstPort->mapWrites[0]) == "System.A");
        CHECK(env.Text(firstPort->mapWrites[1]) == "System.B");
        REQUIRE(secondPort->mapWrites.Size() == 1);
        CHECK(env.Text(secondPort->mapWrites[0]) == "System.C");
    }

    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid port = PortInput(doc, "Port");
        const Guid set = doc.MapSet({{"User.Fx", "PlumeFixturePort"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(port, "Output", set, "User.Fx");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::SystemUpdate),
                          Code::ExternalConstantWrite, "User.Fx"));
    }

    // 입자 스크립트의 Particles.Fx 포트 쓰기는 UnsupportedType이다(PUD256).
    {
        PortValueStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        stage.doc.Connect(port, "Output", stage.scale, "Fixture");
        const Guid write = stage.doc.MapSet({{"Particles.Fx", "PlumeFixturePort"}});
        stage.doc.Connect(stage.set, "Dest", write, "Source");
        stage.doc.Connect(port, "Output", write, "Particles.Fx");
        for (nodegraph::GraphEdge& edge : stage.doc.Main().edges) {
            if (edge.toNode == stage.output) {
                edge.fromNode = write;
            }
        }

        CHECK(OnlyMessage(stage.Compile(), Code::UnsupportedType, "PlumeFixturePort"));
    }
}

} // namespace rocks::plume_value_port_test
