#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeCompiler/PlumeMissingAttribute.h>
#include <TestSupport/Test.h>

// PU4f1b 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.14-Pu4fTests.ko.md): 갱신이
// 쓰기보다 먼저 읽는 입자 속성(UE BuildMissingDefaults·HandleReadUnknownMissingDefault) — 단일
// 컴파일의 미루기(attributesMissing·bindings·기본값 byte), 기본값 규칙(저장 값·지역 맵 읽기
// 따라가기·외부 상수 binding·연산 연결은 핀 자신의 값·처음 읽기·타입 다름), 읽기 길(Input 노드·코드
// 노드·수식 음성·먼저 읽고 나중에 씀), 입자 생성 커밋의 missingDefaults, 합성 golden과 다듬기
// 재컴파일, 컴파일러 버전.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize MissingRows = 2;
constexpr float MissingMassDefault = 1.0f;
constexpr float MissingOtherDefault = 3.0f;
constexpr float MissingSpawnReadDefault = 4.0f;
constexpr float MissingSpawnMass = 2.0f;
constexpr float MissingGivenMass = 7.0f;
constexpr float MissingSpriteSize = 50.0f;
constexpr float MissingCounterDefault = 5.0f;
constexpr float MissingCounterStep = 1.0f;
constexpr float MissingCounterIn = 10.0f;
constexpr float MissingDeltaTime = 0.25f;
constexpr float MissingLocalWritten = 8.0f;
constexpr float MissingOpOwn = 6.0f;
constexpr uint32 MissingVec2Components = 2;
constexpr uint32 MissingPositionComponents = 3;
constexpr float MissingOwner[MissingPositionComponents] = {10.0f, 20.0f, 30.0f};
// PU4f3a(06.12.20절 PUD116)가 올린 컴파일러 판이다(합성 결과가 바뀜 — 캐시·쿠킹 키가 옛
// 결과를 쓰지 않는다).
constexpr uint32 MissingCompilerVersion = 13;
constexpr StringView MissingMass = "Particles.Mass";
constexpr StringView MissingMassDefaultPin = "Particles.Mass Default";
constexpr StringView MissingCounter = "Particles.Counter";
constexpr StringView MissingDeltaTimeName = "Engine.DeltaTime";
constexpr StringView MissingLinked = "Particles.Linked";
constexpr StringView MissingLinkedDefaultPin = "Particles.Linked Default";
constexpr StringView MissingPositionSuffix = ".SimulationPosition";

// map → get{name} → set{target} → output 그래프다(stored면 get 기본값 핀 저장 값).
struct MissingGraph {
    Guid map;
    Guid get;
    Guid set;
    Guid output;
};

MissingGraph MissingReadInto(ScriptDoc& doc, StringView name, StringView type, StringView target,
                             PlumeScriptRole role, StringView defaultPin = StringView(),
                             const Array<uint8>* stored = nullptr) noexcept {
    MissingGraph graph;
    graph.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    graph.get = doc.MapGet({{name, type}});
    graph.set = doc.MapSet({{target, type}});
    graph.output = doc.Output(role);
    doc.Connect(graph.map, "Output", graph.get, "Source");
    doc.Connect(graph.map, "Output", graph.set, "Source");
    doc.Connect(graph.get, name, graph.set, target);
    doc.Connect(graph.set, "Dest", graph.output, "Source");
    if (stored != nullptr) {
        doc.SetValue(graph.get, defaultPin, *stored);
    }

    return graph;
}

// 기본값 핀 연결 사슬의 맵 뿌리다(06.12.17 PU4f2d1a — 기본값 사슬은 Begin Defaults에서 읽는다).
Guid MissingBeginDefaults(ScriptDoc& doc) noexcept {
    return doc.Input("Begin Defaults", "parameterMap", PlumeInputUsage::TranslatorConstant);
}

// 기본값 핀을 잇는 변수의 Custom 모드 항목이다(06.12.17 규칙 4).
PlumeCompileVariable MissingCustom(ScriptEnv& env, StringView name) noexcept {
    return PlumeCompileVariable{env.Intern(name), PlumeTypes::Float, PlumeDefaultMode::Custom,
                                Name()};
}

bool MissingBytesAre(const Array<uint8>& actual, const Array<uint8>& expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// 원소의 bindings 이름이 names 차례와 같은가.
bool MissingBindingsAre(ScriptEnv& env, const PlumeMissingAttribute& missing,
                        std::initializer_list<StringView> names) noexcept {
    if (missing.bindings.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        if (missing.bindings[index++].name != env.Intern(name)) {
            return false;
        }
    }

    return true;
}

// 이름·타입·byte로 기본값 원소를 만든다(bindings는 binding 이름과 타입 float, 핀 있는 첫
// 접촉 — immediate·hasPin을 고르면 그 묶음).
PlumeMissingAttribute MissingEntry(ScriptEnv& env, StringView name, PlumeTypeId type,
                                   const Array<uint8>& bytes,
                                   std::initializer_list<StringView> bindings = {},
                                   bool immediate = true, bool hasPin = true) noexcept {
    PlumeMissingAttribute missing(TestAllocator());
    missing.name = env.Intern(name);
    missing.type = type;
    missing.immediate = immediate;
    missing.hasPin = hasPin;
    Need(static_cast<bool>(missing.defaultValue.TryAppend(bytes.View())), "missing bytes failed");
    for (const StringView binding : bindings) {
        Need(static_cast<bool>(missing.bindings.TryPushBack(
                 PlumeMissingBinding{env.Intern(binding), PlumeTypes::Float})),
             "missing binding failed");
    }

    return missing;
}

// 이름이 suffix로 끝나는 uniform 이름이다(없으면 빈 값).
StringView MissingUniform(const PlumeCompiledScript& compiled, StringView suffix) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View().EndsWith(suffix)) {
            return uniform.name.View();
        }
    }

    return StringView();
}

// 입자 생성 실행 출력 열을 갱신 실행 입력 열로 옮긴다(갱신 layout의 float·int 변수마다).
void MissingCarry(ScriptRun& from, ScriptRun& to, const PlumeDataSetLayout& layout) noexcept {
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        for (usize row = 0; row < MissingRows; ++row) {
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                to.SetFloat(variable.name, component, row,
                            from.OutFloat(variable.name, component, row));
            }

            for (uint32 component = 0; component < variable.int32Count; ++component) {
                to.SetInt(variable.name, component, row,
                          from.OutInt(variable.name, component, row));
            }
        }
    }
}

// map → get{Counter 저장 기본값 5, Local.Step 저장 기본값 1} → Add → set{Counter} → output
// 사슬이다(갱신이 먼저 읽고 나중에 쓰는 속성).
void MissingCounterChain(ScriptDoc& doc, Guid map, Guid output) noexcept {
    const Guid get = doc.MapGet({{MissingCounter, "float"}, {"Local.Step", "float"}});
    doc.SetValue(get, "Particles.Counter Default", FloatBytes({MissingCounterDefault}));
    doc.SetValue(get, "Local.Step Default", FloatBytes({MissingCounterStep}));
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{MissingCounter, "float"}});
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, MissingCounter, add, "A");
    doc.Connect(get, "Local.Step", add, "B");
    doc.Connect(add, "Result", set, MissingCounter);
    doc.Connect(set, "Dest", output, "Source");
}

// 합성 시험 이미터다: 이미터 단계·입자 생성은 통과(spawnMass면 입자 생성이 Mass를 씀,
// spawnRead면 입자 생성이 Mass를 기본값 4로 읽어 Particles.Seen에 씀), 입자 갱신은 Mass(저장
// 기본값 1)·SpriteSize(기본값 없음)·Custom(기본값 없음, 테이블에도 없음)·Position(근원 값)을 읽어
// Age·Probe·Copy·Where에 쓴다. 갱신 get 노드 id다.
// 입자 생성이 지역 이름 Local.Value를 어떻게 다루는가(binding 풀기 시험).
enum class MissingLocal : uint8 {
    Reads,
    Writes,
    None
};

enum class MissingSpawn : uint8 {
    Pass,
    WritesMass,
    ReadsMass
};

Guid MissingEmitter(SystemEmitterDoc& emitter, MissingSpawn spawn) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    ScriptDoc& doc = emitter.doc;
    if (spawn == MissingSpawn::WritesMass) {
        emitter.WriteFloat(emitter.particleSpawn, MissingMass, MissingSpawnMass);
    } else if (spawn == MissingSpawn::ReadsMass) {
        const Guid read = doc.MapGet({{MissingMass, "float"}});
        doc.SetValue(read, MissingMassDefaultPin, FloatBytes({MissingSpawnReadDefault}));
        const Guid seen = doc.MapSet({{"Particles.Seen", "float"}});
        doc.Connect(emitter.map, "Output", read, "Source");
        doc.Connect(emitter.map, "Output", seen, "Source");
        doc.Connect(read, MissingMass, seen, "Particles.Seen");
        doc.Connect(seen, "Dest", emitter.particleSpawn, "Source");
    } else {
        emitter.Pass(emitter.particleSpawn);
    }

    const Guid get = doc.MapGet({{MissingMass, "float"},
                                 {"Particles.SpriteSize", "vec2"},
                                 {"Particles.Custom", "float"},
                                 {"Particles.Position", "position"}});
    doc.SetValue(get, MissingMassDefaultPin, FloatBytes({MissingMassDefault}));

    const Guid set = doc.MapSet({{"Particles.Age", "float"},
                                 {"Particles.Probe", "vec2"},
                                 {"Particles.Copy", "float"},
                                 {"Particles.Where", "position"}});
    doc.Connect(emitter.map, "Output", get, "Source");
    doc.Connect(emitter.map, "Output", set, "Source");
    doc.Connect(get, MissingMass, set, "Particles.Age");
    doc.Connect(get, "Particles.SpriteSize", set, "Particles.Probe");
    doc.Connect(get, "Particles.Custom", set, "Particles.Copy");
    doc.Connect(get, "Particles.Position", set, "Particles.Where");
    doc.Connect(set, "Dest", emitter.particleUpdate, "Source");
    return get;
}

// 합성한 이미터의 입자 생성을 돌리고(Position 근원 uniform은 MissingOwner, DeltaTime은
// MissingDeltaTime) 갱신 입력으로 옮겨 갱신을 돈다.
void MissingRunEmitter(const PlumeCompiledEmitter& slot, ScriptRun& particleSpawn,
                       ScriptRun& particleUpdate) noexcept {
    const StringView owner = MissingUniform(slot.particleSpawn, MissingPositionSuffix);
    if (!owner.IsEmpty()) {
        for (uint32 component = 0; component < MissingPositionComponents; ++component) {
            particleSpawn.SetUniform(owner, component, FloatBits(MissingOwner[component]));
        }
    }

    if (!MissingUniform(slot.particleSpawn, MissingDeltaTimeName).IsEmpty()) {
        particleSpawn.SetUniform(MissingDeltaTimeName, 0, FloatBits(MissingDeltaTime));
    }

    particleSpawn.Execute();
    MissingCarry(particleSpawn, particleUpdate, slot.particleUpdate.particleLayout);
    particleUpdate.Execute();
}

} // namespace

TEST(PlumeCompiler_ScriptDefersMissingAttribute) {
    // 미루지 않으면 지금 규칙(AttributeNotWritten), 미루면 attributesMissing에 이름·타입·저장
    // 기본값 byte를 남기고 읽기는 그 기본값이다. 핀 기본값이 없으면 빈 byte이고 읽기는 테이블
    // 기본값(SpriteSize (50,50))이다. 생성 단계는 미루기 요청을 쓰지 않는다.
    ScriptEnv env;
    const Array<uint8> mass = FloatBytes({MissingMassDefault});
    {
        ScriptDoc doc(env);
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleUpdate, MissingMassDefaultPin, &mass);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::AttributeNotWritten) == 1);
        CHECK(!compiled.succeeded);
        CHECK(compiled.attributesMissing.IsEmpty());
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleUpdate, MissingMassDefaultPin, &mass);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].name == env.Intern(MissingMass));
        CHECK(compiled.attributesMissing[0].type == PlumeTypes::Float);
        CHECK(compiled.attributesMissing[0].bindings.IsEmpty());
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue, mass));
        CHECK(!compiled.particleLayout.FindVariable(MissingMass));
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == MissingMassDefault);
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, "Particles.SpriteSize", "vec2", "Particles.Probe",
                            PlumeScriptRole::ParticleUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].type == PlumeTypes::Vec2);
        CHECK(compiled.attributesMissing[0].defaultValue.IsEmpty());
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        for (uint32 component = 0; component < MissingVec2Components; ++component) {
            CHECK(run.OutFloat("Particles.Probe", component, 0) == MissingSpriteSize);
        }
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleSpawn, MissingMassDefaultPin, &mass);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.attributesMissing.IsEmpty());
    }
}

TEST(PlumeCompiler_ScriptMissingDefaultRules) {
    // UE HandleReadUnknownMissingDefault 순회: 지역 맵 읽기 연결은 그 이름을 binding으로 두고 그
    // 기본값 핀을 따라간다(안쪽 핀부터 저장 값), 외부 상수 연결은 binding에서 멈추고(byte 없음 —
    // 읽기 값은 그 외부 값), 연산 노드 연결은 핀 자신의 저장 값(없으면 빈 byte)이다. 메시지는
    // 없다. 같은 이름 두 읽기는 처음 낮춘 읽기, 타입이 다른 두 읽기는 TypeMismatch다. 근원이
    // 있는 속성(Position)도 모드가 없으면 핀 저장 값이다(06.12.20절 PUD116 규칙 6 — 근원 특례
    // 없음).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const Array<uint8> stored = FloatBytes({MissingOwner[0], MissingOwner[1], MissingOwner[2]});
        const MissingGraph graph =
            MissingReadInto(doc, "Particles.Position", "position", "Particles.Where",
                            PlumeScriptRole::ParticleUpdate, "Particles.Position Default", &stored);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].bindings.IsEmpty());
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue, stored));
        CHECK(compiled.attributesMissing[0].immediate);
        CHECK(compiled.attributesMissing[0].hasPin);
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph = MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                                                   PlumeScriptRole::ParticleUpdate);
        const PlumeCompileVariable custom[] = {MissingCustom(env, MissingMass)};
        doc.variables = custom;
        const Guid local = doc.MapGet({{"Local.Value", "float"}});
        doc.SetValue(local, "Local.Value Default", FloatBytes({MissingOtherDefault}));
        doc.Connect(MissingBeginDefaults(doc), "Output", local, "Source");
        doc.Connect(local, "Local.Value", graph.get, MissingMassDefaultPin);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBindingsAre(env, compiled.attributesMissing[0], {"Local.Value"}));
        CHECK(compiled.attributesMissing[0].bindings[0].type == PlumeTypes::Float);
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                              FloatBytes({MissingOtherDefault})));
    }

    {
        // 두 단계: Mass ← Local.A ← Local.B(저장 값 없음). Local.A 기본값 핀 자신의 저장 값이
        // 안쪽에서 처음 찾은 값이다(바깥 Mass 핀의 저장 값보다 먼저).
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph = MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                                                   PlumeScriptRole::ParticleUpdate);
        doc.SetValue(graph.get, MissingMassDefaultPin, FloatBytes({MissingMassDefault}));
        const PlumeCompileVariable custom[] = {MissingCustom(env, MissingMass),
                                               MissingCustom(env, "Local.A")};
        doc.variables = custom;
        const Guid begin = MissingBeginDefaults(doc);
        const Guid outer = doc.MapGet({{"Local.A", "float"}});
        const Guid inner = doc.MapGet({{"Local.B", "float"}});
        doc.SetValue(outer, "Local.A Default", FloatBytes({MissingOtherDefault}));
        doc.Connect(begin, "Output", outer, "Source");
        doc.Connect(begin, "Output", inner, "Source");
        doc.Connect(inner, "Local.B", outer, "Local.A Default");
        doc.Connect(outer, "Local.A", graph.get, MissingMassDefaultPin);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBindingsAre(env, compiled.attributesMissing[0], {"Local.A", "Local.B"}));
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                              FloatBytes({MissingOtherDefault})));
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph = MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                                                   PlumeScriptRole::ParticleUpdate);
        doc.SetValue(graph.get, MissingMassDefaultPin, FloatBytes({MissingMassDefault}));
        const PlumeCompileVariable custom[] = {MissingCustom(env, MissingMass)};
        doc.variables = custom;
        const Guid engine = doc.MapGet({{MissingDeltaTimeName, "float"}});
        doc.Connect(MissingBeginDefaults(doc), "Output", engine, "Source");
        doc.Connect(engine, MissingDeltaTimeName, graph.get, MissingMassDefaultPin);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBindingsAre(env, compiled.attributesMissing[0], {MissingDeltaTimeName}));
        CHECK(compiled.attributesMissing[0].defaultValue.IsEmpty());
        ScriptRun run(compiled, MissingRows);
        run.SetUniform(MissingDeltaTimeName, 0, FloatBits(MissingDeltaTime));
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == MissingDeltaTime);
    }

    for (const bool own : {true, false}) {
        // 연산 노드 연결: binding 없음, 핀 자신의 저장 값(없으면 빈 byte).
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph = MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                                                   PlumeScriptRole::ParticleUpdate);
        const PlumeCompileVariable custom[] = {MissingCustom(env, MissingMass)};
        doc.variables = custom;
        const Guid local = doc.MapGet({{"Local.Value", "float"}});
        const Guid add = doc.Op("Numeric::Add");
        doc.Connect(MissingBeginDefaults(doc), "Output", local, "Source");
        doc.Connect(local, "Local.Value", add, "A");
        doc.Connect(local, "Local.Value", add, "B");
        doc.Connect(add, "Result", graph.get, MissingMassDefaultPin);
        if (own) {
            doc.SetValue(graph.get, MissingMassDefaultPin, FloatBytes({MissingOpOwn}));
        }

        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].bindings.IsEmpty());
        if (own) {
            CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                                  FloatBytes({MissingOpOwn})));
        } else {
            CHECK(compiled.attributesMissing[0].defaultValue.IsEmpty());
        }
    }

    // first → set1(Age) → second(같은 이름, 다른 기본값) → set2(Size): first가 먼저 낮춰진다
    // (second의 맵 입력이 set1이다).
    const auto twoReads = [&](StringView secondType) noexcept {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid first = doc.MapGet({{MissingMass, "float"}});
        doc.SetValue(first, MissingMassDefaultPin, FloatBytes({MissingMassDefault}));
        const Guid age = doc.MapSet({{"Particles.Age", "float"}});
        const Guid second = doc.MapGet({{MissingMass, secondType}});
        const Guid size = doc.MapSet({{"Particles.Size", secondType}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(map, "Output", age, "Source");
        doc.Connect(first, MissingMass, age, "Particles.Age");
        doc.Connect(age, "Dest", second, "Source");
        doc.Connect(age, "Dest", size, "Source");
        doc.Connect(second, MissingMass, size, "Particles.Size");
        doc.Connect(size, "Dest", output, "Source");
        if (secondType == "float") {
            doc.SetValue(second, MissingMassDefaultPin, FloatBytes({MissingOtherDefault}));
        }

        return doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    };

    {
        const PlumeCompiledScript compiled = twoReads("float");
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                              FloatBytes({MissingMassDefault})));
    }

    {
        const PlumeCompiledScript compiled = twoReads("int");
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::TypeMismatch) >= 1);
    }
}

TEST(PlumeCompiler_ScriptMissingReadPaths) {
    // Input 노드 Attribute 용도(노드 저장 기본값)와 코드 노드 맵 읽기(모은 테이블의 저장 기본값)도
    // attributesMissing에 남는다. 수식 읽기(Particles.Previous.X)는 미루기 참이어도
    // AttributeNotWritten이다. 갱신이 먼저 읽고 나중에 쓰는 속성은 속성이 있든 없든 그 읽기
    // 기본값을 남기고 읽기는 데이터셋 입력이다(나중에 쓰므로 속성이다).
    ScriptEnv env;
    const Array<uint8> other = FloatBytes({MissingOtherDefault});
    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid input =
            doc.Input(MissingMass, "float", PlumeInputUsage::Attribute, false, &other);
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(input, "Output", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].name == env.Intern(MissingMass));
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue, other));
    }

    {
        // 코드 노드가 먼저 낮춰진다(맵 읽기의 Source가 코드 노드의 맵 출력이다) — 그 기록이 남는다.
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid code =
            ScriptCodeNode(env, doc, "Out = Particles.Mass;", "float", "Map", false, "MapOut");
        const Guid get = doc.MapGet({{MissingMass, "float"}});
        doc.SetValue(get, MissingMassDefaultPin, other);
        const Guid set = doc.MapSet({{"Particles.Age", "float"}, {"Particles.Copy", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", code, "Map");
        doc.Connect(code, "MapOut", get, "Source");
        doc.Connect(code, "MapOut", set, "Source");
        doc.Connect(code, "Out", set, "Particles.Age");
        doc.Connect(get, MissingMass, set, "Particles.Copy");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue, other));
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == MissingOtherDefault);
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, "Particles.Previous.Mass", "float", "Particles.Age",
                            PlumeScriptRole::ParticleUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::AttributeNotWritten) == 1);
        CHECK(compiled.attributesMissing.IsEmpty());
    }

    for (const bool known : {false, true}) {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        MissingCounterChain(doc, map, output);
        const PlumeScriptAttribute attributes[] = {{env.Intern(MissingCounter), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate,
                        known ? Span<const PlumeScriptAttribute>(attributes)
                              : Span<const PlumeScriptAttribute>());
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].name == env.Intern(MissingCounter));
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                              FloatBytes({MissingCounterDefault})));
        ScriptRun run(compiled, MissingRows);
        // 나중에 쓰는 속성은 첫 번역이 속성으로 알므로 읽기는 두 경우 모두 데이터셋 입력이다
        // (ScriptMapReadsAttributeWrittenLater).
        run.SetFloat(MissingCounter, 0, 0, MissingCounterIn);
        run.Execute();
        CHECK(run.OutFloat(MissingCounter, 0, 0) == MissingCounterIn + MissingCounterStep);
    }
}

TEST(PlumeCompiler_ScriptSpawnCommitsMissingDefaults) {
    // 입자 생성 커밋: 쓰지 않은 속성은 missingDefaults의 bindings(생성 사슬 쓰기·외부 상수) →
    // byte → 읽기 규칙 5 기본값(Mass 0·SpriteSize (50,50)) 차례, 떨어진 값 기록(앞선 읽기)이
    // 먼저, 타입 다름 TypeMismatch, 크기 다름 InvalidPinValue다.
    ScriptEnv env;
    const PlumeScriptAttribute attributes[] = {
        {env.Intern(MissingMass), PlumeTypes::Float},
        {env.Intern("Particles.SpriteSize"), PlumeTypes::Vec2}};
    const auto pass = [&](Span<const PlumeMissingAttribute> missing) noexcept {
        ScriptDoc doc(env);
        doc.missingDefaults = missing;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", output, "Source");
        return doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    };

    {
        const PlumeMissingAttribute given[] = {
            MissingEntry(env, MissingMass, PlumeTypes::Float, FloatBytes({MissingGivenMass})),
            MissingEntry(env, "Particles.SpriteSize", PlumeTypes::Vec2,
                         Array<uint8>(TestAllocator()))};
        const PlumeCompiledScript compiled = pass(given);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == MissingGivenMass);
        CHECK(run.OutFloat("Particles.SpriteSize", 1, 0) == MissingSpriteSize);
    }

    {
        const PlumeCompiledScript compiled = pass(Span<const PlumeMissingAttribute>());
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == 0.0f);
    }

    {
        // 외부 상수 binding: 입자 생성이 그 외부 값을 읽는다(byte보다 먼저).
        const PlumeMissingAttribute given[] = {MissingEntry(env, MissingMass, PlumeTypes::Float,
                                                            FloatBytes({MissingGivenMass}),
                                                            {MissingDeltaTimeName})};
        const PlumeCompiledScript compiled = pass(given);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.SetUniform(MissingDeltaTimeName, 0, FloatBits(MissingDeltaTime));
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == MissingDeltaTime);
    }

    for (const MissingLocal local :
         {MissingLocal::Reads, MissingLocal::Writes, MissingLocal::None}) {
        // 지역 binding은 읽었든 썼든 다음 이름(byte)이다(UE UniqueVarToChunk는 1차 데이터셋
        // 속성만 — 06.12.20절 PUD116 규칙 5).
        const PlumeMissingAttribute given[] = {MissingEntry(env, MissingMass, PlumeTypes::Float,
                                                            FloatBytes({MissingOtherDefault}),
                                                            {"Local.Value"})};
        ScriptDoc doc(env);
        doc.missingDefaults = given;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        if (local == MissingLocal::Writes) {
            const Guid set = doc.MapSet({{"Local.Value", "float"}});
            doc.SetValue(set, "Local.Value", FloatBytes({MissingLocalWritten}));
            doc.Connect(map, "Output", set, "Source");
            doc.Connect(set, "Dest", output, "Source");
        } else if (local == MissingLocal::Reads) {
            const Guid get = doc.MapGet({{"Local.Value", "float"}});
            doc.SetValue(get, "Local.Value Default", FloatBytes({MissingLocalWritten}));
            const Guid set = doc.MapSet({{"Local.Other", "float"}});
            doc.Connect(map, "Output", get, "Source");
            doc.Connect(map, "Output", set, "Source");
            doc.Connect(get, "Local.Value", set, "Local.Other");
            doc.Connect(set, "Dest", output, "Source");
        } else {
            doc.Connect(map, "Output", output, "Source");
        }

        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == MissingOtherDefault);
    }

    {
        const PlumeMissingAttribute given[] = {
            MissingEntry(env, MissingMass, PlumeTypes::Float, FloatBytes({MissingGivenMass}))};
        ScriptDoc doc(env);
        doc.missingDefaults = given;
        const Array<uint8> stored = FloatBytes({MissingSpawnReadDefault});
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleSpawn, MissingMassDefaultPin, &stored);
        const PlumeScriptAttribute withAge[] = {{env.Intern(MissingMass), PlumeTypes::Float},
                                                {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn, withAge);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == MissingSpawnReadDefault);
        CHECK(run.OutFloat("Particles.Age", 0, 0) == MissingSpawnReadDefault);
    }

    {
        const PlumeMissingAttribute given[] = {
            MissingEntry(env, MissingMass, PlumeTypes::Int, IntBytes({1}))};
        const PlumeCompiledScript compiled = pass(given);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::TypeMismatch) == 1);
    }

    {
        const PlumeMissingAttribute given[] = {MissingEntry(
            env, MissingMass, PlumeTypes::Float, FloatBytes({MissingGivenMass, MissingGivenMass}))};
        const PlumeCompiledScript compiled = pass(given);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::InvalidPinValue) == 1);
    }
}

TEST(PlumeCompiler_SystemGathersUpdateOnlyAttributes) {
    // 합성 golden: 갱신만 읽는 Mass(저장 기본값 1)·SpriteSize(테이블
    // (50,50))·Custom(0)·Position(근원 값 — 시뮬레이션 위치)이 속성이 되고 입자 생성이 그 값을 쓰며
    // 갱신이 데이터셋에서 읽는다(갱신 쓰기 Age·Probe·Copy·Where도 같은 바퀴에 모인다). 입자 생성이
    // Mass를 쓰면 생성 값, 입자 생성이 Mass를 읽으면(기본값 4) 떨어진 값 기록이 먼저다.
    const auto run = [](MissingSpawn spawn, float expectedMass) noexcept {
        ScriptEnv env;
        SystemEmitterDoc emitter(env);
        MissingEmitter(emitter, spawn);
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        for (const StringView name :
             {MissingMass, StringView("Particles.SpriteSize"), StringView("Particles.Custom"),
              StringView("Particles.Position")}) {
            CHECK(static_cast<bool>(slot.particleSpawn.particleLayout.FindVariable(name)));
            CHECK(static_cast<bool>(slot.particleUpdate.particleLayout.FindVariable(name)));
        }

        CHECK(slot.particleUpdate.attributesMissing.IsEmpty());
        REQUIRE(!MissingUniform(slot.particleSpawn, MissingPositionSuffix).IsEmpty());
        ScriptRun particleSpawn(slot.particleSpawn, MissingRows);
        ScriptRun particleUpdate(slot.particleUpdate, MissingRows);
        MissingRunEmitter(slot, particleSpawn, particleUpdate);
        for (usize row = 0; row < MissingRows; ++row) {
            CHECK(particleSpawn.OutFloat(MissingMass, 0, row) == expectedMass);
            CHECK(particleUpdate.OutFloat("Particles.Age", 0, row) == expectedMass);
            for (uint32 component = 0; component < MissingVec2Components; ++component) {
                CHECK(particleUpdate.OutFloat("Particles.Probe", component, row) ==
                      MissingSpriteSize);
            }

            for (uint32 component = 0; component < MissingPositionComponents; ++component) {
                CHECK(particleUpdate.OutFloat("Particles.Where", component, row) ==
                      MissingOwner[component]);
            }

            CHECK(particleUpdate.OutFloat("Particles.Copy", 0, row) == 0.0f);
        }
    };

    run(MissingSpawn::Pass, MissingMassDefault);
    run(MissingSpawn::WritesMass, MissingSpawnMass);
    run(MissingSpawn::ReadsMass, MissingSpawnReadDefault);
}

TEST(PlumeCompiler_SystemMissingReadBeforeWrite) {
    // 갱신이 Counter를 기본값 5로 먼저 읽고 +1을 쓴다: 입자 생성이 5를 쓰고 갱신 결과는 6이다
    // (쓴 속성이어도 그 읽기 기본값을 쓴다 — UE GetDefaultValuePin).
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    emitter.Pass(emitter.particleSpawn);
    MissingCounterChain(emitter.doc, emitter.map, emitter.particleUpdate);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& slot = compiled.emitters[0];
    ScriptRun particleSpawn(slot.particleSpawn, MissingRows);
    ScriptRun particleUpdate(slot.particleUpdate, MissingRows);
    MissingRunEmitter(slot, particleSpawn, particleUpdate);
    for (usize row = 0; row < MissingRows; ++row) {
        CHECK(particleSpawn.OutFloat(MissingCounter, 0, row) == MissingCounterDefault);
        CHECK(particleUpdate.OutFloat(MissingCounter, 0, row) ==
              MissingCounterDefault + MissingCounterStep);
    }
}

TEST(PlumeCompiler_SystemMissingDefaultsSurviveTrim) {
    // 다듬기 재컴파일(남길 Age가 Mass를 읽음)도 같은 기본값을 입자 생성에 넘긴다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    MissingEmitter(emitter, MissingSpawn::Pass);
    SystemDoc system(env);
    system.trim = true;
    const Name preserve[] = {env.Intern("Particles.Age")};
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    emitters[0].attributesToPreserve = preserve;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& slot = compiled.emitters[0];
    CHECK(!slot.trimmedAttributes.IsEmpty());
    REQUIRE(static_cast<bool>(slot.particleSpawn.particleLayout.FindVariable(MissingMass)));
    ScriptRun particleSpawn(slot.particleSpawn, MissingRows);
    ScriptRun particleUpdate(slot.particleUpdate, MissingRows);
    MissingRunEmitter(slot, particleSpawn, particleUpdate);
    for (usize row = 0; row < MissingRows; ++row) {
        CHECK(particleSpawn.OutFloat(MissingMass, 0, row) == MissingMassDefault);
        CHECK(particleUpdate.OutFloat("Particles.Age", 0, row) == MissingMassDefault);
    }
}

TEST(PlumeCompiler_SystemMissingExternalBinding) {
    // 갱신만 읽는 Mass의 기본값 입력이 Engine.DeltaTime 연결(Custom 모드)이면 입자 생성이 그 외부
    // 값을 쓴다(경고 없음 — UE와 같다). 속성 이름 연결은 Custom 항목만 받고 단계 그래프에는 변수
    // 테이블이 없으므로(DefaultPinLinkNotCustom) 갱신 모듈 안에서 읽는다.
    ScriptEnv env;
    ScriptDoc module(env);
    {
        const ModuleShell shell = MakeModuleShell(module);
        const Guid get = module.MapGet({{MissingMass, "float"}});
        const Guid engine = module.MapGet({{MissingDeltaTimeName, "float"}});
        const Guid set = module.MapSet({{"Particles.Age", "float"}});
        module.Connect(shell.map, "Output", get, "Source");
        module.Connect(MissingBeginDefaults(module), "Output", engine, "Source");
        module.Connect(shell.map, "Output", set, "Source");
        module.Connect(engine, MissingDeltaTimeName, get, MissingMassDefaultPin);
        module.Connect(get, MissingMass, set, "Particles.Age");
        module.Connect(set, "Dest", shell.output, "Source");
    }

    const PlumeCompileVariable custom[] = {MissingCustom(env, MissingMass)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module, custom);
    SystemEmitterDoc emitter(env);
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    emitter.Pass(emitter.particleSpawn);
    const Guid call = ModuleCall(emitter.doc, "Mass", CallScriptId(1));
    emitter.doc.Connect(emitter.map, "Output", call, "Source");
    emitter.doc.Connect(call, "Dest", emitter.particleUpdate, "Source");
    SystemDoc system(env);
    system.scripts = &scripts;
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& slot = compiled.emitters[0];
    REQUIRE(!MissingUniform(slot.particleSpawn, MissingDeltaTimeName).IsEmpty());
    ScriptRun particleSpawn(slot.particleSpawn, MissingRows);
    ScriptRun particleUpdate(slot.particleUpdate, MissingRows);
    MissingRunEmitter(slot, particleSpawn, particleUpdate);
    for (usize row = 0; row < MissingRows; ++row) {
        CHECK(particleSpawn.OutFloat(MissingMass, 0, row) == MissingDeltaTime);
    }
}

TEST(PlumeCompiler_SystemSpawnLinkedCustomAttribute) {
    // 입자 생성 모듈이 읽기만 하는 속성(Particles.Linked — 아무도 쓰지 않음)의 Custom 연결
    // (Engine.DeltaTime)은 생성 값이라 쓴 속성이다(PUD108): 합성 layout에 들고 데이터셋 값이 연결
    // 값이다(06.12.17 PU4f2d3 — UE 생성 스크립트가 정해진 값을 맵에 쓴다).
    ScriptEnv env;
    ScriptDoc module(env);
    {
        const ModuleShell shell = MakeModuleShell(module);
        const Guid get = module.MapGet({{MissingLinked, "float"}});
        const Guid engine = module.MapGet({{MissingDeltaTimeName, "float"}});
        const Guid set = module.MapSet({{"Particles.Age", "float"}});
        module.Connect(shell.map, "Output", get, "Source");
        module.Connect(MissingBeginDefaults(module), "Output", engine, "Source");
        module.Connect(shell.map, "Output", set, "Source");
        module.Connect(engine, MissingDeltaTimeName, get, MissingLinkedDefaultPin);
        module.Connect(get, MissingLinked, set, "Particles.Age");
        module.Connect(set, "Dest", shell.output, "Source");
    }

    const PlumeCompileVariable custom[] = {MissingCustom(env, MissingLinked)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module, custom);
    SystemEmitterDoc emitter(env);
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    emitter.Pass(emitter.particleUpdate);
    const Guid call = ModuleCall(emitter.doc, "Linked", CallScriptId(1));
    emitter.doc.Connect(emitter.map, "Output", call, "Source");
    emitter.doc.Connect(call, "Dest", emitter.particleSpawn, "Source");
    SystemDoc system(env);
    system.scripts = &scripts;
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& slot = compiled.emitters[0];
    REQUIRE(static_cast<bool>(slot.particleSpawn.particleLayout.FindVariable(MissingLinked)));
    CHECK(static_cast<bool>(slot.particleUpdate.particleLayout.FindVariable(MissingLinked)));
    REQUIRE(!MissingUniform(slot.particleSpawn, MissingDeltaTimeName).IsEmpty());
    ScriptRun particleSpawn(slot.particleSpawn, MissingRows);
    ScriptRun particleUpdate(slot.particleUpdate, MissingRows);
    MissingRunEmitter(slot, particleSpawn, particleUpdate);
    for (usize row = 0; row < MissingRows; ++row) {
        CHECK(particleSpawn.OutFloat(MissingLinked, 0, row) == MissingDeltaTime);
        CHECK(particleSpawn.OutFloat("Particles.Age", 0, row) == MissingDeltaTime);
    }
}

TEST(PlumeCompiler_CompilerVersionFollowsMissingDefaults) {
    // 합성 결과가 바뀌어 컴파일러 판을 올렸다(컴파일 키에 들어간다 — PlumeSystemCompileKeyTests).
    // 뒤 단계가 판을 더 올릴 수 있다.
    CHECK(PlumeCompilerVersion >= MissingCompilerVersion);
}

} // namespace rocks::plume_compiler_test
