#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU11c1a 가변 핀 시험이다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.3절): 가변 입력·출력 컴파일과 실행 값, 선언의 가변 목록(이름·타입·노드 핀 차례, 출력
// "#Out" 뗌), 목록이 다른 호출은 선언 둘·같으면 하나, 흐름 flag 없는 방향·받지 않는 타입·static
// 핀·가변 flag 없는 함수의 남은 핀 거절, optimize 전후 같은 테이블.
namespace rocks::plume_variadic_port_test {

using namespace plume_compiler_test;

namespace {

constexpr usize VariadicRows = 4;
constexpr float VariadicStored = 3.0f;

float VariadicY(usize row) noexcept {
    return static_cast<float>(row) + 1.0f;
}

// 입자 갱신 단계: map → get{Particles.Y} · set{Particles.X} → 출력(PortCallStage와 같은 꼴).
struct VariadicStage {
    explicit VariadicStage(PortScriptEnv& environment) noexcept
        : env(environment), doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        port = PortInput(doc, "Port");
        get = doc.MapGet({{"Particles.Y", "float"}});
        set = doc.MapSet({{"Particles.X", "float"}});
        output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
    }

    // 서술 핀 뒤에 가변 핀을 더한 호출 노드다.
    Guid Call(StringView function, std::initializer_list<ScriptPin> inputs,
              std::initializer_list<ScriptPin> outputs) noexcept {
        const PlumePortFunction* signature =
            PlumePortRegistry::FindFunction(env.ports.port, function);
        Need(signature != nullptr, "Plume variadic test function is missing");
        PlumeCallNodeProperties properties(env.allocator);
        properties.name = env.Intern(function);
        properties.function = env.Intern(function);
        properties.portType = env.Intern(PlumeTypeRegistry::Name(env.ports.port));
        properties.functionVersion = signature->version;
        PlumePortCallPins pins(env.allocator);
        Need(PlumeMakePortCallPins(env.ports.port, function, env.objects, pins).IsOk(),
             "Plume variadic test call pins failed");
        properties.inputs = Move(pins.inputs);
        properties.outputs = Move(pins.outputs);
        env.Pins(properties.inputs, inputs);
        env.Pins(properties.outputs, outputs);
        const Guid id = doc.Add(PlumeNodeKind::Call, properties);
        for (nodegraph::PinValueEntry& entry : pins.inputDefaults) {
            Need(doc.Find(id).inputDefaults.TryPushBack(Move(entry)).IsOk(),
                 "Plume variadic test input default failed");
        }

        doc.Connect(port, "Output", id, "Fixture");
        return id;
    }

    PlumeCompiledScript Compile() noexcept {
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float},
                                                   {env.Intern("Particles.Y"), PlumeTypes::Float}};
        return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    Guid map;
    Guid port;
    Guid get;
    Guid set;
    Guid output;
};

// 선언 가변 목록 pins가 (이름, 타입) 차례로 expected인가다.
bool SameVariadic(PortScriptEnv& env, const Array<PlumeCompiledVariadicName>& pins,
                  std::initializer_list<ScriptPin> expected) noexcept {
    if (pins.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const ScriptPin& pin : expected) {
        if (env.Text(pins[index].name) != pin.name ||
            PlumeTypeRegistry::Name(pins[index].type) != pin.type) {
            return false;
        }

        ++index;
    }

    return true;
}

// 시험 결합: Gather는 입력 0 × (입력 1.. 합), Spread는 출력 0 = 성분 수·출력 1.. = 입력 0. 성분
// 수는 userData다(uint32).
ErrorCode VariadicGather(const PlumeVmExternalContext& context) noexcept {
    const uint32 count = *static_cast<const uint32*>(context.UserData());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        float sum = 0.0f;
        for (uint32 input = 0; input < count; ++input) {
            sum += context.InputFloat(1 + input, row);
        }

        context.SetOutputFloat(0, row, context.InputFloat(0, row) * sum);
    }

    return ErrorCode::None;
}

ErrorCode VariadicSpread(const PlumeVmExternalContext& context) noexcept {
    const uint32 count = *static_cast<const uint32*>(context.UserData());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, static_cast<float>(count));
        for (uint32 output = 0; output < count; ++output) {
            context.SetOutputFloat(1 + output, row, context.InputFloat(0, row));
        }
    }

    return ErrorCode::None;
}

// 선언마다 가변 성분 수(IR 선언의 입력·출력 수에서 고정 인자 하나를 뺀 값)로 결합하고 돌린
// Particles.X다(Particles.Y = VariadicY(row)).
float VariadicRunX(const PlumeCompiledScript& compiled, usize row) noexcept {
    ScriptRun run(compiled, VariadicRows);
    Array<PlumeVmBoundExternal> bound(TestAllocator());
    Array<uint32> counts(TestAllocator());
    Need(counts.TryReserve(compiled.ir.ExternalCount()).IsOk(), "Plume variadic counts failed");
    for (uint32 index = 0; index < compiled.ir.ExternalCount(); ++index) {
        const PlumeIrExternal external = compiled.ir.External(index);
        const bool gather = external.name == "Gather";
        const usize fixed = 1;
        Need(counts
                 .TryPushBack(static_cast<uint32>(
                     (gather ? external.inputs.Size() : external.outputs.Size()) - fixed))
                 .IsOk(),
             "Plume variadic count failed");
        PlumeVmBoundExternal entry;
        entry.function = gather ? &VariadicGather : &VariadicSpread;
        entry.userData = &counts[index];
        Need(bound.TryPushBack(entry).IsOk(), "Plume variadic binding failed");
    }

    run.data.externals = bound.View();
    for (usize index = 0; index < VariadicRows; ++index) {
        run.SetFloat("Particles.Y", 0, index, VariadicY(index));
    }

    run.Execute();
    return run.OutFloat("Particles.X", 0, row);
}

} // namespace

// 가변 입력: Gather(scale = Y, a float = Y, b vec3 저장 값 없음 = 0, c float 저장 값 3) → X =
// Y × (Y + 3). 선언 가변 입력은 노드 핀 차례 (a float, b vec3, c float), IR 입력은 float 1 + 1 + 3
// + 1개, 출력은 sum 하나다. optimize 거짓도 같은 테이블·값이다.
TEST(PlumeCompiler_PortVariadicInputs) {
    PortScriptEnv env;
    VariadicStage stage(env);
    const Guid gather = stage.Call("Gather", {{"a", "float"}, {"b", "vec3"}, {"c", "float"}}, {});
    stage.doc.Connect(stage.get, "Particles.Y", gather, "scale");
    stage.doc.Connect(stage.get, "Particles.Y", gather, "a");
    stage.doc.SetValue(gather, "c", FloatBytes({VariadicStored}));
    stage.doc.Connect(gather, "sum", stage.set, "Particles.X");
    const PlumeCompiledScript compiled = stage.Compile();
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.externals.Size() == 1);
    const PlumeCompiledExternal& external = compiled.externals[0];
    CHECK(SameVariadic(env, external.variadicInputs,
                       {{"a", "float"}, {"b", "vec3"}, {"c", "float"}}));
    CHECK(external.variadicOutputs.IsEmpty());
    REQUIRE(compiled.ir.ExternalCount() == 1);
    const PlumeIrExternal declared = compiled.ir.External(0);
    CHECK(declared.inputs.Size() == 6);
    CHECK(declared.outputs.Size() == 1);
    for (usize row = 0; row < VariadicRows; ++row) {
        CHECK(VariadicRunX(compiled, row) == VariadicY(row) * (VariadicY(row) + VariadicStored));
    }

    stage.doc.optimize = false;
    const PlumeCompiledScript plain = stage.Compile();
    REQUIRE(plain.succeeded);
    CHECK(PortTablesSame(compiled, plain));
    for (usize row = 0; row < VariadicRows; ++row) {
        CHECK(VariadicRunX(plain, row) == VariadicY(row) * (VariadicY(row) + VariadicStored));
    }
}

// 가변 출력: Spread(value = Y) → 가변 출력 (value float — 입력과 같은 이름이라 key "value#Out",
// v vec3). 선언의 가변 출력 이름은 "#Out"을 뗀 (value, v)이고, X = value 출력 = Y, count 출력은
// 성분 수 4다.
TEST(PlumeCompiler_PortVariadicOutputs) {
    PortScriptEnv env;
    for (const bool readCount : {false, true}) {
        VariadicStage stage(env);
        const Guid spread = stage.Call("Spread", {}, {{"value", "float"}, {"v", "vec3"}});
        stage.doc.Connect(stage.get, "Particles.Y", spread, "value");
        stage.doc.Connect(spread, readCount ? "count" : "value#Out", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.externals.Size() == 1);
        CHECK(compiled.externals[0].variadicInputs.IsEmpty());
        CHECK(SameVariadic(env, compiled.externals[0].variadicOutputs,
                           {{"value", "float"}, {"v", "vec3"}}));
        REQUIRE(compiled.ir.ExternalCount() == 1);
        CHECK(compiled.ir.External(0).inputs.Size() == 1);
        CHECK(compiled.ir.External(0).outputs.Size() == 5);
        for (usize row = 0; row < VariadicRows; ++row) {
            CHECK(VariadicRunX(compiled, row) == (readCount ? 4.0f : VariadicY(row)));
        }
    }
}

// 선언 열쇠: 같은 가변 목록 두 호출은 선언 하나, 이름·타입·차례가 다르면 선언 둘이다.
TEST(PlumeCompiler_PortVariadicDeclarations) {
    PortScriptEnv env;
    const auto count = [&](std::initializer_list<ScriptPin> first,
                           std::initializer_list<ScriptPin> second) noexcept {
        VariadicStage stage(env);
        const Guid left = stage.Call("Gather", first, {});
        const Guid right = stage.Call("Gather", second, {});
        const Guid sum = stage.doc.Op("Numeric::Add");
        stage.doc.Connect(left, "sum", sum, "A");
        stage.doc.Connect(right, "sum", sum, "B");
        stage.doc.Connect(sum, "Result", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        Need(compiled.succeeded, "Plume variadic declaration compile failed");
        return compiled.externals.Size();
    };
    CHECK(count({{"a", "float"}}, {{"a", "float"}}) == 1);
    CHECK(count({{"a", "float"}}, {{"b", "float"}}) == 2);
    CHECK(count({{"a", "float"}}, {{"a", "vec3"}}) == 2);
    CHECK(count({{"a", "float"}, {"b", "float"}}, {{"b", "float"}, {"a", "float"}}) == 2);
    CHECK(count({{"a", "float"}}, {}) == 2);
}

// 거절(CallInterfaceMismatch, 포트 원소 없음): 가변 입력만 받는 Gather의 남은 출력, 가변 출력만
// 받는 Spread의 남은 입력, 받지 않는 타입(int·vec2), static 핀, 가변 flag 없는 Scale의 남은 핀.
TEST(PlumeCompiler_PortVariadicErrors) {
    PortScriptEnv env;
    using Code = PlumeCompileMessageCode;
    const auto rejected = [&](StringView function, std::initializer_list<ScriptPin> inputs,
                              std::initializer_list<ScriptPin> outputs,
                              StringView subject) noexcept {
        VariadicStage stage(env);
        const Guid call = stage.Call(function, inputs, outputs);
        stage.doc.Connect(
            call, function == "Spread" ? "count" : (function == "Gather" ? "sum" : "result"),
            stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        return OnlyMessage(compiled, Code::CallInterfaceMismatch, subject) &&
               compiled.ports.IsEmpty();
    };
    CHECK(rejected("Gather", {}, {{"extra", "float"}}, "extra"));
    CHECK(rejected("Spread", {{"extra", "float"}}, {}, "extra"));
    CHECK(rejected("Gather", {{"n", "int"}}, {}, "n"));
    CHECK(rejected("Gather", {{"w", "vec2"}}, {}, "w"));
    CHECK(rejected("Spread", {}, {{"n", "int"}}, "n"));
    CHECK(rejected("Scale", {{"extra", "float"}}, {}, "extra"));
    CHECK(rejected("Scale", {}, {{"extra", "float"}}, "extra"));
    CHECK(rejected("Gather", {{"s", "float", true}}, {}, "s"));
}

} // namespace rocks::plume_variadic_port_test
