#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeMissingAttribute.h>
#include <TestSupport/Test.h>

// PU4f3a 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md
// PUD116): 미룬 속성의 즉시·미룸 묶음과 핀마다 그래프 모드로 정하는 기본값(UE
// InitializeParameterMapDefaults·HandleReadUnknownMissingDefault), 입자 생성 커밋의 binding 풀기
// (즉시 묶음 속성의 생성 커밋 값·외부 상수·다음 이름), 핀 없는 첫 접촉의 UE 타입 기본값, 갱신
// 단계 FailIfPreviouslyNotSet 속성 읽기와 합성의 생성 사슬 쓰기 이름. PUD409(24.168절): 수식
// 속성은 원본 이름으로 찾고, 생성 단계 속성도 앞선 사슬 쓰기가 있으면 보통 읽기다.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize MissingModeRows = 2;
constexpr uint64 MissingModeModule = 1;
constexpr uint64 MissingModeInnerModule = 2;
constexpr float MissingModeStored = 1.0f;
constexpr float MissingModeInner = 3.0f;
constexpr float MissingModeOwn = 5.0f;
constexpr float MissingModeSpawnRead = 4.0f;
constexpr float MissingModeSpawnMass = 2.0f;
constexpr float MissingModeDeltaTime = 0.25f;
constexpr float MissingModeOwner[] = {10.0f, 20.0f, 30.0f};
constexpr uint32 MissingModeVec4 = 4;
constexpr uint32 MissingModePositionComponents = 3;
constexpr StringView MissingModeMass = "Particles.Mass";
constexpr StringView MissingModeMassPin = "Particles.Mass Default";
constexpr StringView MissingModeInertia = "Particles.RotationalInertia";
constexpr StringView MissingModeDeltaTimeName = "Engine.DeltaTime";
constexpr StringView MissingModeSimulationPosition = "Engine.Emitter.SimulationPosition";

PlumeCompileVariable MissingModeVariable(ScriptEnv& env, StringView name, PlumeDefaultMode mode,
                                         StringView binding = StringView(),
                                         PlumeTypeId type = PlumeTypes::Float) noexcept {
    return PlumeCompileVariable{env.Intern(name), type, mode,
                                binding.IsEmpty() ? Name() : env.Intern(binding)};
}

bool MissingModeBytesAre(const Array<uint8>& actual, const Array<uint8>& expected) noexcept {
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

bool MissingModeBindingsAre(ScriptEnv& env, const PlumeMissingAttribute& missing,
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

// 갱신 단계: map → get{Mass(저장 기본값 1)} → set{Age} → output이다(미루기 참).
struct MissingModeStage {
    Guid map;
    Guid get;
    Guid output;
};

MissingModeStage MissingModeUpdate(ScriptDoc& doc) noexcept {
    MissingModeStage stage;
    doc.deferMissingAttributes = true;
    stage.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    stage.get = doc.MapGet({{MissingModeMass, "float"}});
    doc.SetValue(stage.get, MissingModeMassPin, FloatBytes({MissingModeStored}));
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    stage.output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(stage.map, "Output", stage.get, "Source");
    doc.Connect(stage.map, "Output", set, "Source");
    doc.Connect(stage.get, MissingModeMass, set, "Particles.Age");
    doc.Connect(set, "Dest", stage.output, "Source");
    return stage;
}

// 기본값 사슬의 맵 뿌리다(06.12.17 PU4f2d1a).
Guid MissingModeBeginDefaults(ScriptDoc& doc) noexcept {
    return doc.Input("Begin Defaults", "parameterMap", PlumeInputUsage::TranslatorConstant);
}

// 갱신 단계 단일 컴파일의 미룬 원소 하나다(없으면 실패).
const PlumeMissingAttribute& MissingModeOnly(const PlumeCompiledScript& compiled) noexcept {
    Need(compiled.succeeded && compiled.attributesMissing.Size() == 1, "one missing attribute");
    return compiled.attributesMissing[0];
}

// 입자 생성 커밋 시험 원소다(핀 있는 첫 접촉이 기본).
PlumeMissingAttribute MissingModeEntry(ScriptEnv& env, StringView name, PlumeTypeId type,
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
        const PlumeTypeId bindingType =
            binding == MissingModeSimulationPosition ? PlumeTypes::Position : type;
        Need(static_cast<bool>(missing.bindings.TryPushBack(
                 PlumeMissingBinding{env.Intern(binding), bindingType})),
             "missing binding failed");
    }

    return missing;
}

// 이름이 name인 uniform이 있는가.
bool MissingModeHasUniform(const PlumeCompiledScript& compiled, StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return true;
        }
    }

    return false;
}

// 입자 생성이 Mass를 어떻게 다루는가(binding 대상 풀기 시험).
enum class MissingModeSpawn : uint8 {
    // 닿지 않음.
    None,
    // 사슬 쓰기(2).
    Writes,
    // Value 모드 읽기(저장 기본값 4 — 떨어진 값 기록).
    ReadsValue,
    // Binding 모드 읽기(Engine.DeltaTime — 미룸 묶음, PUD108 입구 길).
    ReadsBinding
};

// 생성 단계: Mass를 spawn대로 다루고 Inertia는 쓰지 않는다(커밋이 missingDefaults로 정한다).
PlumeCompiledScript MissingModeSpawnCommit(ScriptEnv& env, MissingModeSpawn spawn,
                                           Span<const PlumeMissingAttribute> missing,
                                           bool localSpace = false) noexcept {
    ScriptDoc doc(env);
    doc.missingDefaults = missing;
    doc.localSpace = localSpace;
    const PlumeCompileVariable binding[] = {MissingModeVariable(
        env, MissingModeMass, PlumeDefaultMode::Binding, MissingModeDeltaTimeName)};
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    if (spawn == MissingModeSpawn::Writes) {
        const Guid set = doc.MapSet({{MissingModeMass, "float"}});
        doc.SetValue(set, MissingModeMass, FloatBytes({MissingModeSpawnMass}));
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
    } else if (spawn == MissingModeSpawn::None) {
        doc.Connect(map, "Output", output, "Source");
    } else {
        if (spawn == MissingModeSpawn::ReadsBinding) {
            doc.variables = binding;
        }

        const Guid get = doc.MapGet({{MissingModeMass, "float"}});
        doc.SetValue(get, MissingModeMassPin, FloatBytes({MissingModeSpawnRead}));
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, MissingModeMass, set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
    }

    const PlumeScriptAttribute attributes[] = {
        {env.Intern(MissingModeMass), PlumeTypes::Float},
        {env.Intern(MissingModeInertia), PlumeTypes::Float},
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Where"), PlumeTypes::Position}};
    return doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
}

// 생성 실행의 float 출력이다(Engine.DeltaTime·시뮬레이션 위치 uniform이 있으면 채운다).
float MissingModeRunSpawn(const PlumeCompiledScript& compiled, StringView out,
                          uint32 component = 0) noexcept {
    ScriptRun run(compiled, MissingModeRows);
    if (MissingModeHasUniform(compiled, MissingModeDeltaTimeName)) {
        run.SetUniform(MissingModeDeltaTimeName, 0, FloatBits(MissingModeDeltaTime));
    }

    if (MissingModeHasUniform(compiled, MissingModeSimulationPosition)) {
        for (uint32 index = 0; index < MissingModePositionComponents; ++index) {
            run.SetUniform(MissingModeSimulationPosition, index,
                           FloatBits(MissingModeOwner[index]));
        }
    }

    run.Execute();
    return run.OutFloat(out, component, 0);
}

// 갱신 모듈이다: name(type)을 읽어 target에 쓴다(stored면 name 기본값 핀 저장 값).
void MissingModeReadModule(ScriptDoc& module, StringView name, StringView type, StringView target,
                           const Array<uint8>* stored = nullptr) noexcept {
    const ModuleShell shell = MakeModuleShell(module);
    const Guid get = module.MapGet({{name, type}});
    const Guid set = module.MapSet({{target, type}});
    module.Connect(shell.map, "Output", get, "Source");
    module.Connect(shell.map, "Output", set, "Source");
    module.Connect(get, name, set, target);
    module.Connect(set, "Dest", shell.output, "Source");
    if (stored != nullptr) {
        StringBuilder<> pin(TestAllocator());
        Need(static_cast<bool>(pin.TryAppend(name)) && static_cast<bool>(pin.TryAppend(" Default")),
             "pin name failed");
        module.SetValue(get, pin.View(), *stored);
    }
}

// 입자 생성 출력 열을 갱신 입력 열로 옮겨 두 단계를 돈다.
void MissingModeRunEmitter(const PlumeCompiledEmitter& slot, ScriptRun& particleSpawn,
                           ScriptRun& particleUpdate) noexcept {
    particleSpawn.Execute();
    const PlumeDataSetLayout& layout = slot.particleUpdate.particleLayout;
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        for (usize row = 0; row < MissingModeRows; ++row) {
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                particleUpdate.SetFloat(variable.name, component, row,
                                        particleSpawn.OutFloat(variable.name, component, row));
            }
        }
    }

    particleUpdate.Execute();
}

} // namespace

TEST(PlumeCompiler_MissingModeBuckets) {
    // 첫 접촉 핀의 묶음(UE InitializeParameterMapDefaults): 연결 없고 모드가 Binding·
    // FailIfPreviouslyNotSet이 아니면 즉시다. 기본값은 핀부터 그 그래프 모드로 정한다: Binding은
    // binding 이름에서 멈추고(빈 binding은 이름 없음), Value·연결 없는 Custom은 이름이 없다. byte는
    // 핀 자신의 저장 값이다(06.12.20절 PUD116 규칙 3·4).
    ScriptEnv env;
    const Array<uint8> stored = FloatBytes({MissingModeStored});
    struct Case {
        PlumeDefaultMode mode;
        bool hasVariable;
        StringView binding;
        bool immediate;
    };

    const Case cases[] = {
        {PlumeDefaultMode::Value, false, StringView(), true},
        {PlumeDefaultMode::Value, true, StringView(), true},
        {PlumeDefaultMode::Custom, true, StringView(), true},
        {PlumeDefaultMode::Binding, true, "Particles.Other", false},
        {PlumeDefaultMode::Binding, true, StringView(), false},
    };
    for (const Case& entry : cases) {
        ScriptDoc doc(env);
        const PlumeCompileVariable variables[] = {
            MissingModeVariable(env, MissingModeMass, entry.mode, entry.binding)};
        if (entry.hasVariable) {
            doc.variables = variables;
        }

        const MissingModeStage stage = MissingModeUpdate(doc);
        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeMissingAttribute& missing = MissingModeOnly(compiled);
        CHECK(missing.immediate == entry.immediate);
        CHECK(missing.hasPin);
        CHECK(MissingModeBytesAre(missing.defaultValue, stored));
        if (entry.binding.IsEmpty()) {
            CHECK(missing.bindings.IsEmpty());
        } else {
            CHECK(MissingModeBindingsAre(env, missing, {entry.binding}));
        }
    }

    // FailIfPreviouslyNotSet: 합성 밖(생성 사슬 쓰기 이름 없음)은 UnsupportedFeature, 이름이
    // 있으면 미룸 원소다.
    for (const bool spawnWritten : {false, true}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable fail[] = {
            MissingModeVariable(env, MissingModeMass, PlumeDefaultMode::FailIfPreviouslyNotSet)};
        doc.variables = fail;
        const Name written[] = {env.Intern(MissingModeMass)};
        if (spawnWritten) {
            doc.spawnWrittenAttributes = written;
        }

        const MissingModeStage stage = MissingModeUpdate(doc);
        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate);
        if (!spawnWritten) {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                              MissingModeMass));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(!MissingModeOnly(compiled).immediate);
    }

    // 연결된 Custom은 미룸이다(연결 값은 커밋이 이름으로 푼다).
    {
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {
            MissingModeVariable(env, MissingModeMass, PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const MissingModeStage stage = MissingModeUpdate(doc);
        const Guid engine = doc.MapGet({{MissingModeDeltaTimeName, "float"}});
        doc.Connect(MissingModeBeginDefaults(doc), "Output", engine, "Source");
        doc.Connect(engine, MissingModeDeltaTimeName, stage.get, MissingModeMassPin);
        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        const PlumeMissingAttribute& missing = MissingModeOnly(compiled);
        CHECK(!missing.immediate);
        CHECK(MissingModeBindingsAre(env, missing, {MissingModeDeltaTimeName}));
    }
}

TEST(PlumeCompiler_MissingModeCustomTraversal) {
    // Custom 되풀이는 안쪽 변수의 모드를 안쪽 그래프에서 다시 찾는다: 안쪽이 Binding이면 그
    // binding 이름을 더하고 멈추고(안쪽 핀의 저장 값이 바깥보다 먼저), 안쪽이 테이블에 없으면
    // 연결을 따라가지 않는다(안쪽 핀 자신의 저장 값 — UE HandleReadUnknownMissingDefault).
    ScriptEnv env;
    for (const bool innerBinding : {true, false}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable variables[] = {
            MissingModeVariable(env, MissingModeMass, PlumeDefaultMode::Custom),
            MissingModeVariable(env, "Local.X", PlumeDefaultMode::Binding,
                                MissingModeDeltaTimeName)};
        doc.variables = innerBinding ? Span<const PlumeCompileVariable>(variables)
                                     : Span<const PlumeCompileVariable>(variables, 1);
        const MissingModeStage stage = MissingModeUpdate(doc);
        const Guid begin = MissingModeBeginDefaults(doc);
        const Guid outer = doc.MapGet({{"Local.X", "float"}});
        doc.SetValue(outer, "Local.X Default", FloatBytes({MissingModeInner}));
        doc.Connect(begin, "Output", outer, "Source");
        doc.Connect(outer, "Local.X", stage.get, MissingModeMassPin);
        if (!innerBinding) {
            // 테이블에 없는 이름은 연결을 받는다(분류 규칙 4) — 그래도 따라가지 않는다.
            const Guid inner = doc.MapGet({{"Local.Y", "float"}});
            doc.SetValue(inner, "Local.Y Default", FloatBytes({MissingModeOwn}));
            doc.Connect(begin, "Output", inner, "Source");
            doc.Connect(inner, "Local.Y", outer, "Local.X Default");
        }

        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeMissingAttribute& missing = MissingModeOnly(compiled);
        CHECK(!missing.immediate);
        if (innerBinding) {
            CHECK(MissingModeBindingsAre(env, missing, {"Local.X", MissingModeDeltaTimeName}));
        } else {
            CHECK(MissingModeBindingsAre(env, missing, {"Local.X"}));
        }

        CHECK(MissingModeBytesAre(missing.defaultValue, FloatBytes({MissingModeInner})));
    }
}

TEST(PlumeCompiler_MissingModeBindingInnerContact) {
    // binding 안쪽 읽기(Module.Turn이 Particles.Turn에 묶임)로 처음 닿은 속성은 핀 없는 즉시
    // 원소다(규칙 2). 입자 생성 커밋은 그 원소를 UE 타입 기본값으로 쓴다(quat 항등 — 테이블에
    // 없는 이름이라 핀 있는 원소면 0이다, 규칙 6).
    ScriptEnv env;
    ScriptDoc module(env);
    MissingModeReadModule(module, "Module.Turn", "quat", "Particles.Copy");
    const PlumeCompileVariable bound[] = {MissingModeVariable(
        env, "Module.Turn", PlumeDefaultMode::Binding, "Particles.Turn", PlumeTypes::Quat)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(MissingModeModule), module, bound);
    ScriptDoc doc(env);
    doc.deferMissingAttributes = true;
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = ModuleCall(doc, "Mod", CallScriptId(MissingModeModule));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    const PlumeMissingAttribute& missing = MissingModeOnly(compiled);
    CHECK(missing.name == env.Intern("Particles.Turn"));
    CHECK(!missing.hasPin);
    CHECK(missing.immediate);
    CHECK(missing.bindings.IsEmpty());
    CHECK(missing.defaultValue.IsEmpty());

    // 생성 커밋의 타입 기본값: quat (0,0,0,1)·색 (1,1,1,1)·위치 0(핀 없음 — 근원 값이 아니다).
    // 핀 있는 원소는 읽기 규칙 5(테이블에 없는 quat·색 0, 위치는 시뮬레이션 위치).
    for (const bool hasPin : {false, true}) {
        const Array<uint8> none(TestAllocator());
        const PlumeMissingAttribute given[] = {
            MissingModeEntry(env, "Particles.Turn", PlumeTypes::Quat, none, {}, true, hasPin),
            MissingModeEntry(env, "Particles.Tint", PlumeTypes::Color, none, {}, true, hasPin),
            MissingModeEntry(env, "Particles.Position", PlumeTypes::Position, none, {}, true,
                             hasPin)};
        ScriptDoc spawn(env);
        spawn.missingDefaults = given;
        const Guid spawnMap = spawn.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid spawnOutput = spawn.Output(PlumeScriptRole::ParticleSpawn);
        spawn.Connect(spawnMap, "Output", spawnOutput, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Turn"), PlumeTypes::Quat},
            {env.Intern("Particles.Tint"), PlumeTypes::Color},
            {env.Intern("Particles.Position"), PlumeTypes::Position}};
        const PlumeCompiledScript committed =
            spawn.Compile(spawnOutput, PlumeScriptRole::ParticleSpawn, attributes);
        REQUIRE(committed.succeeded);
        for (uint32 component = 0; component < MissingModeVec4; ++component) {
            const float identity = component + 1 == MissingModeVec4 ? 1.0f : 0.0f;
            CHECK(MissingModeRunSpawn(committed, "Particles.Turn", component) ==
                  (hasPin ? 0.0f : identity));
            CHECK(MissingModeRunSpawn(committed, "Particles.Tint", component) ==
                  (hasPin ? 0.0f : 1.0f));
        }

        for (uint32 component = 0; component < MissingModePositionComponents; ++component) {
            CHECK(MissingModeRunSpawn(committed, "Particles.Position", component) ==
                  (hasPin ? MissingModeOwner[component] : 0.0f));
        }
    }
}

TEST(PlumeCompiler_MissingModeResolvesImmediate) {
    // 생성 커밋의 binding 풀기(규칙 5): Inertia의 binding Mass가 즉시 묶음 속성이면 그 생성 커밋
    // 값(생성 쓰기·떨어진 값 기록·즉시 원소 값·속성 기본값)이고, 미룸이면(생성 첫 읽기가 Binding
    // — PUD108 입구 길, 미룸 원소) 다음(Inertia byte)이다.
    ScriptEnv env;
    const Array<uint8> own = FloatBytes({MissingModeOwn});
    const auto inertia = [&](MissingModeSpawn spawn, const PlumeMissingAttribute* mass) noexcept {
        Array<PlumeMissingAttribute> given(TestAllocator());
        Need(static_cast<bool>(given.TryPushBack(MissingModeEntry(
                 env, MissingModeInertia, PlumeTypes::Float, own, {MissingModeMass}))),
             "given failed");
        if (mass != nullptr) {
            Need(static_cast<bool>(given.TryPushBack(
                     MissingModeEntry(env, MissingModeMass, PlumeTypes::Float, mass->defaultValue,
                                      {}, mass->immediate, mass->hasPin))),
                 "given failed");
        }

        const PlumeCompiledScript compiled = MissingModeSpawnCommit(env, spawn, given.View());
        Need(compiled.succeeded, "spawn commit failed");
        return MissingModeRunSpawn(compiled, MissingModeInertia);
    };

    CHECK(inertia(MissingModeSpawn::Writes, nullptr) == MissingModeSpawnMass);
    CHECK(inertia(MissingModeSpawn::ReadsValue, nullptr) == MissingModeSpawnRead);
    CHECK(inertia(MissingModeSpawn::ReadsBinding, nullptr) == MissingModeOwn);
    // 생성이 닿지 않은 Mass: 즉시 원소면 그 값, 미룸 원소면 다음, 원소가 없으면(갱신이 쓰기만
    // 함) 속성 기본값(Mass 테이블 1).
    const PlumeMissingAttribute immediate = MissingModeEntry(
        env, MissingModeMass, PlumeTypes::Float, FloatBytes({MissingModeStored}), {}, true, true);
    const PlumeMissingAttribute deferred = MissingModeEntry(
        env, MissingModeMass, PlumeTypes::Float, FloatBytes({MissingModeStored}), {}, false, true);
    CHECK(inertia(MissingModeSpawn::None, &immediate) == MissingModeStored);
    CHECK(inertia(MissingModeSpawn::None, &deferred) == MissingModeOwn);
    CHECK(inertia(MissingModeSpawn::None, nullptr) ==
          MissingModeRunSpawn(MissingModeSpawnCommit(env, MissingModeSpawn::None, {}),
                              MissingModeMass));

    // 타입이 다른 binding 대상(position Particles.Where)은 건너뛰고 다음 이름이다(UE
    // FNiagaraVariable(DefaultVar.GetType(), 이름) 조회 1223–1224).
    const PlumeMissingAttribute typed[] = {MissingModeEntry(
        env, MissingModeInertia, PlumeTypes::Float, own, {"Particles.Where", MissingModeMass})};
    const PlumeCompiledScript typedCompiled =
        MissingModeSpawnCommit(env, MissingModeSpawn::Writes, typed);
    REQUIRE(typedCompiled.succeeded);
    CHECK(MissingModeRunSpawn(typedCompiled, MissingModeInertia) == MissingModeSpawnMass);

    // 외부 상수 시뮬레이션 위치 binding은 로컬 공간이면 0, 아니면 그 uniform이다.
    for (const bool localSpace : {false, true}) {
        const Array<uint8> none(TestAllocator());
        const PlumeMissingAttribute given[] = {MissingModeEntry(
            env, "Particles.Where", PlumeTypes::Position, none, {MissingModeSimulationPosition})};
        const PlumeCompiledScript compiled =
            MissingModeSpawnCommit(env, MissingModeSpawn::None, given, localSpace);
        REQUIRE(compiled.succeeded);
        for (uint32 component = 0; component < MissingModePositionComponents; ++component) {
            CHECK(MissingModeRunSpawn(compiled, "Particles.Where", component) ==
                  (localSpace ? 0.0f : MissingModeOwner[component]));
        }
    }
}

TEST(PlumeCompiler_MissingModeEntryDeepTouch) {
    // 깊이 1 입구가 푸는 깊이 2 첫 접촉(별칭 없는 Particles.Mass — 입구 길 EntryReadWithoutNode)도
    // 첫 접촉 모드로 묶음을 정한다: 깊이 1 표가 Binding이면 미룸이라 Inertia의 binding Mass는
    // 다음(Inertia byte)이고, 표가 없으면 즉시라 Mass의 생성 커밋 값(핀 저장 값)이다(UE 6058 — 리뷰
    // M1).
    for (const bool bound : {true, false}) {
        ScriptEnv env;
        ScriptDoc inner(env);
        const Array<uint8> read = FloatBytes({MissingModeSpawnRead});
        MissingModeReadModule(inner, MissingModeMass, "float", "Particles.Age", &read);
        ScriptDoc outer(env);
        {
            const ModuleShell shell = MakeModuleShell(outer);
            const Guid call = ModuleCall(outer, "Inner", CallScriptId(MissingModeInnerModule));
            outer.Connect(shell.map, "Output", call, "Source");
            outer.Connect(call, "Dest", shell.output, "Source");
        }

        const PlumeCompileVariable binding[] = {MissingModeVariable(
            env, MissingModeMass, PlumeDefaultMode::Binding, MissingModeDeltaTimeName)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(MissingModeModule), outer,
                    bound ? Span<const PlumeCompileVariable>(binding)
                          : Span<const PlumeCompileVariable>());
        scripts.Add(CallScriptId(MissingModeInnerModule), inner,
                    Span<const PlumeCompileVariable>());
        const Array<uint8> own = FloatBytes({MissingModeOwn});
        const PlumeMissingAttribute given[] = {
            MissingModeEntry(env, MissingModeInertia, PlumeTypes::Float, own, {MissingModeMass})};
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.missingDefaults = given;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = ModuleCall(doc, "Outer", CallScriptId(MissingModeModule));
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern(MissingModeMass), PlumeTypes::Float},
            {env.Intern(MissingModeInertia), PlumeTypes::Float},
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(MissingModeRunSpawn(compiled, MissingModeInertia) ==
              (bound ? MissingModeOwn : MissingModeSpawnRead));
    }
}

TEST(PlumeCompiler_SystemMissingBindingSpawnWritten) {
    // 합성(Solve 관성 꼴): 갱신 모듈이 RotationalInertia를 Binding(Particles.Mass)으로 읽는다.
    // 입자 생성이 Mass를 쓰면 관성은 생성이 쓴 질량이고, 아무도 Mass에 닿지 않으면 관성 핀 저장
    // 값이다(UE BuildMissingDefaults — 06.12.20절 PUD116 예).
    for (const bool spawnWrites : {true, false}) {
        ScriptEnv env;
        ScriptDoc module(env);
        const Array<uint8> own = FloatBytes({MissingModeOwn});
        MissingModeReadModule(module, MissingModeInertia, "float", "Particles.Age", &own);
        const PlumeCompileVariable bound[] = {MissingModeVariable(
            env, MissingModeInertia, PlumeDefaultMode::Binding, MissingModeMass)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(MissingModeModule), module, bound);
        SystemEmitterDoc emitter(env);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        if (spawnWrites) {
            emitter.WriteFloat(emitter.particleSpawn, MissingModeMass, MissingModeSpawnMass);
        } else {
            emitter.Pass(emitter.particleSpawn);
        }

        const Guid call = ModuleCall(emitter.doc, "Solve", CallScriptId(MissingModeModule));
        emitter.doc.Connect(emitter.map, "Output", call, "Source");
        emitter.doc.Connect(call, "Dest", emitter.particleUpdate, "Source");
        SystemDoc system(env);
        system.scripts = &scripts;
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        ScriptRun particleSpawn(slot.particleSpawn, MissingModeRows);
        ScriptRun particleUpdate(slot.particleUpdate, MissingModeRows);
        MissingModeRunEmitter(slot, particleSpawn, particleUpdate);
        const float expected = spawnWrites ? MissingModeSpawnMass : MissingModeOwn;
        for (usize row = 0; row < MissingModeRows; ++row) {
            CHECK(particleSpawn.OutFloat(MissingModeInertia, 0, row) == expected);
            CHECK(particleUpdate.OutFloat("Particles.Age", 0, row) == expected);
        }
    }
}

TEST(PlumeCompiler_SystemUpdateFailIfPreviouslyNotSet) {
    // 갱신 단계 FailIfPreviouslyNotSet 속성 읽기(Particles.Lifetime): 입자 생성이 사슬 쓰기로
    // 썼으면 데이터셋 입력이고(생성 결과 attributesChainWritten → 갱신 요청), 아니면
    // UnsupportedFeature다(진단은 PU17 — 06.12.20절 PUD116 규칙 7).
    for (const bool spawnWrites : {true, false}) {
        ScriptEnv env;
        ScriptDoc module(env);
        MissingModeReadModule(module, "Particles.Lifetime", "float", "Particles.Age");
        const PlumeCompileVariable fail[] = {MissingModeVariable(
            env, "Particles.Lifetime", PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(MissingModeModule), module, fail);
        SystemEmitterDoc emitter(env);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        if (spawnWrites) {
            emitter.WriteFloat(emitter.particleSpawn, "Particles.Lifetime", MissingModeSpawnMass);
        } else {
            emitter.Pass(emitter.particleSpawn);
        }

        const Guid call = ModuleCall(emitter.doc, "Read", CallScriptId(MissingModeModule));
        emitter.doc.Connect(emitter.map, "Output", call, "Source");
        emitter.doc.Connect(call, "Dest", emitter.particleUpdate, "Source");
        SystemDoc system(env);
        system.scripts = &scripts;
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        if (!spawnWrites) {
            CHECK(!compiled.succeeded);
            CHECK(CountMessages(slot.particleUpdate, PlumeCompileMessageCode::UnsupportedFeature) ==
                  1);
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(slot.particleSpawn.attributesChainWritten.Size() == 1);
        CHECK(slot.particleSpawn.attributesChainWritten[0] == env.Intern("Particles.Lifetime"));
        CHECK(slot.particleUpdate.attributesChainWritten.IsEmpty());
        ScriptRun particleSpawn(slot.particleSpawn, MissingModeRows);
        ScriptRun particleUpdate(slot.particleUpdate, MissingModeRows);
        MissingModeRunEmitter(slot, particleSpawn, particleUpdate);
        for (usize row = 0; row < MissingModeRows; ++row) {
            CHECK(particleUpdate.OutFloat("Particles.Age", 0, row) == MissingModeSpawnMass);
        }
    }
}

TEST(PlumeCompiler_SystemUpdateFailIfPreviousSource) {
    // 갱신 단계 FailIfPreviouslyNotSet 수식 속성 읽기(Particles.Previous.Lifetime)는 원본
    // Particles.Lifetime의 앞선 설정을 찾는다(UE ValidateFailIfPreviouslyNotSet —
    // GetSourceForPreviousValue, PUD409): 입자 생성이 원본을 썼으면 데이터셋 입력이고, 아니면
    // UnsupportedFeature다.
    for (const bool spawnWrites : {true, false}) {
        ScriptEnv env;
        ScriptDoc module(env);
        MissingModeReadModule(module, "Particles.Previous.Lifetime", "float", "Particles.Age");
        const PlumeCompileVariable fail[] = {MissingModeVariable(
            env, "Particles.Previous.Lifetime", PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(MissingModeModule), module, fail);
        SystemEmitterDoc emitter(env);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        if (spawnWrites) {
            emitter.WriteFloat(emitter.particleSpawn, "Particles.Lifetime", MissingModeSpawnMass);
        } else {
            emitter.Pass(emitter.particleSpawn);
        }

        const Guid call = ModuleCall(emitter.doc, "Read", CallScriptId(MissingModeModule));
        emitter.doc.Connect(emitter.map, "Output", call, "Source");
        emitter.doc.Connect(call, "Dest", emitter.particleUpdate, "Source");
        SystemDoc system(env);
        system.scripts = &scripts;
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        if (!spawnWrites) {
            CHECK(!compiled.succeeded);
            CHECK(CountMessages(slot.particleUpdate, PlumeCompileMessageCode::UnsupportedFeature) ==
                  1);
            continue;
        }

        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }
}

TEST(PlumeCompiler_SpawnFailIfPreviouslyNotSetAttribute) {
    // 입자 생성 단계 FailIfPreviouslyNotSet 속성 읽기(Particles.Lifetime — PUD409): 앞선 사슬
    // 쓰기가 있으면 보통 속성 읽기라 그 값이고(UE는 모드를 읽기에 쓰지 않고 진단만 한다), 없으면
    // UnsupportedFeature다(UE UsedBeforeSet 진단 — PU17).
    for (const bool chainWrites : {true, false}) {
        ScriptEnv env;
        ScriptDoc module(env);
        MissingModeReadModule(module, "Particles.Lifetime", "float", "Particles.Age");
        const PlumeCompileVariable fail[] = {MissingModeVariable(
            env, "Particles.Lifetime", PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(MissingModeModule), module, fail);
        SystemEmitterDoc emitter(env);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        emitter.Pass(emitter.particleUpdate);
        const Guid call = ModuleCall(emitter.doc, "Read", CallScriptId(MissingModeModule));
        if (chainWrites) {
            const Guid set = emitter.doc.MapSet({{"Particles.Lifetime", "float"}});
            emitter.doc.SetValue(set, "Particles.Lifetime", FloatBytes({MissingModeSpawnMass}));
            emitter.doc.Connect(emitter.map, "Output", set, "Source");
            emitter.doc.Connect(set, "Dest", call, "Source");
        } else {
            emitter.doc.Connect(emitter.map, "Output", call, "Source");
        }

        emitter.doc.Connect(call, "Dest", emitter.particleSpawn, "Source");
        SystemDoc system(env);
        system.scripts = &scripts;
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        if (!chainWrites) {
            CHECK(!compiled.succeeded);
            CHECK(CountMessages(slot.particleSpawn, PlumeCompileMessageCode::UnsupportedFeature) ==
                  1);
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun particleSpawn(slot.particleSpawn, MissingModeRows);
        particleSpawn.Execute();
        for (usize row = 0; row < MissingModeRows; ++row) {
            CHECK(particleSpawn.OutFloat("Particles.Age", 0, row) == MissingModeSpawnMass);
        }
    }
}

TEST(PlumeCompiler_FailIfPreviouslyNotSetModifierChain) {
    // 수식 속성 Particles.Previous.Lifetime(FailIfPreviouslyNotSet)은 같은 단계 앞선 사슬 쓰기의
    // 원본 Particles.Lifetime도 찾는다(PUD409): 입자 생성 단계와, 생성이 쓰지 않은 갱신 단계 둘
    // 다 받는다. 사슬 쓰기가 없는 쪽은 UnsupportedFeature다.
    for (const bool spawnStage : {true, false}) {
        for (const bool chainWrites : {true, false}) {
            ScriptEnv env;
            ScriptDoc module(env);
            MissingModeReadModule(module, "Particles.Previous.Lifetime", "float", "Particles.Age");
            const PlumeCompileVariable fail[] = {MissingModeVariable(
                env, "Particles.Previous.Lifetime", PlumeDefaultMode::FailIfPreviouslyNotSet)};
            ScriptLibrary scripts;
            scripts.Add(CallScriptId(MissingModeModule), module, fail);
            SystemEmitterDoc emitter(env);
            emitter.Pass(emitter.emitterSpawn);
            emitter.Pass(emitter.emitterUpdate);
            emitter.Pass(spawnStage ? emitter.particleUpdate : emitter.particleSpawn);
            const Guid call = ModuleCall(emitter.doc, "Read", CallScriptId(MissingModeModule));
            if (chainWrites) {
                const Guid set = emitter.doc.MapSet({{"Particles.Lifetime", "float"}});
                emitter.doc.SetValue(set, "Particles.Lifetime", FloatBytes({MissingModeSpawnMass}));
                emitter.doc.Connect(emitter.map, "Output", set, "Source");
                emitter.doc.Connect(set, "Dest", call, "Source");
            } else {
                emitter.doc.Connect(emitter.map, "Output", call, "Source");
            }

            emitter.doc.Connect(call, "Dest",
                                spawnStage ? emitter.particleSpawn : emitter.particleUpdate,
                                "Source");
            SystemDoc system(env);
            system.scripts = &scripts;
            PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
            const PlumeCompiledSystem compiled = system.Compile(env, emitters);
            const PlumeCompiledEmitter& slot = compiled.emitters[0];
            const PlumeCompiledScript& stage =
                spawnStage ? slot.particleSpawn : slot.particleUpdate;
            if (!chainWrites) {
                CHECK(!compiled.succeeded);
                CHECK(CountMessages(stage, PlumeCompileMessageCode::UnsupportedFeature) == 1);
                continue;
            }

            CHECK(compiled.succeeded);
            CHECK(compiled.messages.IsEmpty());
        }
    }
}

} // namespace rocks::plume_compiler_test
