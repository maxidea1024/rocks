#include "../Private/PlumeSystemCompileKeyBytes.h"
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <TestSupport/Test.h>

// PU4e4a 컴파일 키 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e4, 시험 목록 06.12.12절): 같은 요청·목록 순서만 다름·uniform 때 즉시 상수 값·다듬기 끔일 때
// 보존 목록·비활성 이미터 변경은 같은 키, 마커·문서 의미·출력 노드·이미터 slot·static 값·굽기 때
// 값· User 매개변수·부른 스크립트(두 단계 아래·출력에 닿지 않는 호출·해석 실패 → 성공)는 다른 키,
// 쓰는 타입 정의와 엔진 상수 표가 키 byte에 있음, 해석기 할당 실패는 OutOfMemory.
namespace rocks::plume_compiler_test {

namespace {

constexpr float KeyValueOne = 1.0f;
constexpr float KeyValueTwo = 2.0f;
constexpr int32 KeyStaticOne = 1;
constexpr int32 KeyStaticTwo = 2;
constexpr uint64 KeyOuterScript = 1;
constexpr uint64 KeyInnerScript = 2;
constexpr uint64 KeyLooseScript = 3;
constexpr uint64 KeyOtherOutput = 99;
constexpr uint64 KeyEventFirst = 101;
constexpr uint64 KeyEventSecond = 102;
constexpr uint64 KeyEventOutput = 103;
constexpr uint64 KeyEventOther = 104;
constexpr int32 KeyEventCount = 1;

// 이미터 그래프 네 단계를 쓰기 없이 잇는다.
void KeyChains(SystemEmitterDoc& emitter) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    emitter.Pass(emitter.particleSpawn);
    emitter.Pass(emitter.particleUpdate);
}

ContentHash KeyOf(ScriptEnv& env, SystemDoc& system,
                  Span<const PlumeSystemCompileEmitter> emitters) noexcept {
    auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    Need(static_cast<bool>(key), "compile key failed");
    return key.Value();
}

bool KeySame(const ContentHash& left, const ContentHash& right) noexcept {
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        if (left.bytes[index] != right.bytes[index]) {
            return false;
        }
    }

    return true;
}

// 키 byte의 at 자리 uint32(little endian)다.
uint32 KeyU32At(const Array<uint8>& bytes, usize at) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < sizeof(uint32); ++index) {
        value |= static_cast<uint32>(bytes[at + index]) << (8 * index);
    }

    return value;
}

// 키 byte에 text가 있는가.
bool KeyBytesHold(const Array<uint8>& bytes, StringView text) noexcept {
    if (text.ByteCount() > bytes.Size()) {
        return false;
    }

    for (usize start = 0; start + text.ByteCount() <= bytes.Size(); ++start) {
        bool same = true;
        for (usize index = 0; index < text.ByteCount() && same; ++index) {
            same = bytes[start + index] == static_cast<uint8>(text.Data()[index]);
        }

        if (same) {
            return true;
        }
    }

    return false;
}

// 키 byte에서 text가 처음 놓인 자리다(없으면 시험 준비 실패).
usize KeyBytesFind(const Array<uint8>& bytes, StringView text) noexcept {
    for (usize start = 0; start + text.ByteCount() <= bytes.Size(); ++start) {
        bool same = true;
        for (usize index = 0; index < text.ByteCount() && same; ++index) {
            same = bytes[start + index] == static_cast<uint8>(text.Data()[index]);
        }

        if (same) {
            return start;
        }
    }

    platform::Fatal("compile key text is missing");
}

// 구조체 record의 마지막 member 이름 member 다음(member 타입 글 — 길이 + byte) 마커 값이다.
uint32 KeyFlagAfterMember(const Array<uint8>& bytes, StringView member) noexcept {
    const usize typeAt = KeyBytesFind(bytes, member) + member.ByteCount();
    const usize flagAt = typeAt + sizeof(uint32) + KeyU32At(bytes, typeAt);
    Need(flagAt + sizeof(uint32) <= bytes.Size(), "compile key record is short");
    return KeyU32At(bytes, flagAt);
}

// 바깥 모듈 문서(안쪽 모듈을 부른다)다.
void KeyOuterModule(ScriptDoc& outer) noexcept {
    const ModuleShell shell = MakeModuleShell(outer);
    const Guid call = ModuleCall(outer, "Inner", CallScriptId(KeyInnerScript));
    outer.Connect(shell.map, "Output", call, "Source");
    outer.Connect(call, "Dest", shell.output, "Source");
}

// 입자 생성이 바깥 모듈을 부르는 이미터다(출력에 닿지 않는 호출 하나도 둔다).
void KeyCallingEmitter(SystemEmitterDoc& emitter) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    ScriptDoc& doc = emitter.doc;
    const Guid call = ModuleCall(doc, "Outer", CallScriptId(KeyOuterScript));
    doc.Connect(emitter.map, "Output", call, "Source");
    doc.Connect(call, "Dest", emitter.particleSpawn, "Source");
    (void)ModuleCall(doc, "Loose", CallScriptId(KeyLooseScript));
    emitter.Pass(emitter.particleUpdate);
}

} // namespace

TEST(PlumeCompiler_CompileKeyStable) {
    // 같은 요청 두 번, 보존 목록·User 매개변수·static 값의 입력 순서만 다름, 다듬기를 끈 보존 목록,
    // uniform 때(rapidIteration) 즉시 상수 값, 비활성 이미터의 문서·마커 변경은 같은 키다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    KeyChains(emitterA);
    SystemEmitterDoc disabledOne(env);
    KeyChains(disabledOne);
    SystemEmitterDoc disabledTwo(env);
    disabledTwo.Pass(disabledTwo.emitterSpawn);
    disabledTwo.Pass(disabledTwo.emitterUpdate);
    disabledTwo.WriteFloat(disabledTwo.particleSpawn, "Particles.Other", KeyValueOne);
    disabledTwo.Pass(disabledTwo.particleUpdate);
    SystemDoc system(env);

    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            disabledOne.Entry(1, SystemEmitterB)};
    emitters[1].enabled = false;
    const ContentHash base = KeyOf(env, system, emitters);
    CHECK(KeySame(base, KeyOf(env, system, emitters)));

    // 다듬기 끔: 보존 목록은 키에 없다.
    const Name preserve[] = {env.Intern("Particles.B"), env.Intern("Particles.A")};
    emitters[0].attributesToPreserve = preserve;
    CHECK(KeySame(base, KeyOf(env, system, emitters)));
    emitters[0].attributesToPreserve = Span<const Name>();

    // 비활성 이미터: 문서·마커가 바뀌어도 같다.
    PlumeSystemCompileEmitter swapped[] = {emitterA.Entry(0, SystemEmitterA),
                                           disabledTwo.Entry(1, SystemEmitterB)};
    swapped[1].enabled = false;
    swapped[1].persistentIds = true;
    swapped[1].localSpace = true;
    CHECK(KeySame(base, KeyOf(env, system, swapped)));

    // 즉시 상수 값: uniform 때는 값도 값의 타입(문서가 쓰지 않는 int 포함)도 키에 없다.
    const Array<uint8> one = FloatBytes({KeyValueOne});
    const Array<uint8> two = FloatBytes({KeyValueTwo});
    const Array<uint8> integer = IntBytes({KeyStaticOne});
    const PlumeCompileConstant valuesOne[] = {{"Constants.A.X", PlumeTypes::Float, one.View()}};
    const PlumeCompileConstant valuesTwo[] = {{"Constants.A.X", PlumeTypes::Float, two.View()},
                                              {"Constants.A.Y", PlumeTypes::Int, integer.View()}};
    system.rapidIterationValues = valuesOne;
    const ContentHash rapidOne = KeyOf(env, system, emitters);
    CHECK(KeySame(base, rapidOne));
    system.rapidIterationValues = valuesTwo;
    CHECK(KeySame(rapidOne, KeyOf(env, system, emitters)));
    system.rapidIterationValues = Span<const PlumeCompileConstant>();

    // 정렬 목록: 입력 순서만 다르면 같다.
    const PlumeUserParameterDecl usersAb[] = {{env.Intern("User.A"), PlumeTypes::Float},
                                              {env.Intern("User.B"), PlumeTypes::Int}};
    const PlumeUserParameterDecl usersBa[] = {{env.Intern("User.B"), PlumeTypes::Int},
                                              {env.Intern("User.A"), PlumeTypes::Float}};
    system.userParameters = usersAb;
    const ContentHash usersFirst = KeyOf(env, system, emitters);
    system.userParameters = usersBa;
    CHECK(KeySame(usersFirst, KeyOf(env, system, emitters)));

    const PlumeStaticValue staticsAb[] = {{env.Intern("A.SwitchA"), KeyStaticOne},
                                          {env.Intern("A.SwitchB"), KeyStaticTwo}};
    const PlumeStaticValue staticsBa[] = {{env.Intern("A.SwitchB"), KeyStaticTwo},
                                          {env.Intern("A.SwitchA"), KeyStaticOne}};
    system.staticValues = staticsAb;
    const ContentHash staticFirst = KeyOf(env, system, emitters);
    system.staticValues = staticsBa;
    CHECK(KeySame(staticFirst, KeyOf(env, system, emitters)));

    system.trim = true;
    const Name preserveAb[] = {env.Intern("Particles.A"), env.Intern("Particles.B")};
    const Name preserveBa[] = {env.Intern("Particles.B"), env.Intern("Particles.A")};
    emitters[0].attributesToPreserve = preserveAb;
    const ContentHash preserveFirst = KeyOf(env, system, emitters);
    emitters[0].attributesToPreserve = preserveBa;
    CHECK(KeySame(preserveFirst, KeyOf(env, system, emitters)));
}

TEST(PlumeCompiler_CompileKeyFlagsAndValues) {
    // 마커(optimize·rapidIteration·다듬기·압축), 굽기 때 즉시 상수 값, static 값, User 매개변수,
    // 다듬기를 켠 보존·렌더러 목록, 시스템 문서 의미·출력 노드는 키를 바꾼다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    KeyChains(emitterA);
    SystemDoc system(env);
    SystemDoc probed(env, true, "Engine.DeltaTime");
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const ContentHash base = KeyOf(env, system, emitters);

    system.optimize = false;
    CHECK(!KeySame(base, KeyOf(env, system, emitters)));
    system.optimize = true;
    system.compress = true;
    CHECK(!KeySame(base, KeyOf(env, system, emitters)));
    system.compress = false;
    system.trim = true;
    const ContentHash trimmed = KeyOf(env, system, emitters);
    CHECK(!KeySame(base, trimmed));
    const Name preserve[] = {env.Intern("Particles.Age")};
    emitters[0].attributesToPreserve = preserve;
    CHECK(!KeySame(trimmed, KeyOf(env, system, emitters)));
    emitters[0].attributesToPreserve = Span<const Name>();
    emitters[0].rendererAttributes = preserve;
    CHECK(!KeySame(trimmed, KeyOf(env, system, emitters)));
    emitters[0].rendererAttributes = Span<const Name>();
    // 입자 읽기 무시(UE bIgnoreParticleReadsForAttributeTrim)는 다듬기를 켰을 때만 키를 바꾼다
    // (09.15.6절).
    system.ignoreParticleReads = true;
    CHECK(!KeySame(trimmed, KeyOf(env, system, emitters)));
    system.trim = false;
    CHECK(KeySame(base, KeyOf(env, system, emitters)));
    system.ignoreParticleReads = false;
    // 렌더러 이전 값 목록은 다듬기를 끈 채로도 키를 바꾼다(layout을 바꾸므로 — 10.12.4절).
    const Name previous[] = {env.Intern("Particles.Previous.Age")};
    emitters[0].rendererPreviousAttributes = previous;
    CHECK(!KeySame(base, KeyOf(env, system, emitters)));
    emitters[0].rendererPreviousAttributes = Span<const Name>();
    CHECK(KeySame(base, KeyOf(env, system, emitters)));

    const Array<uint8> one = FloatBytes({KeyValueOne});
    const Array<uint8> two = FloatBytes({KeyValueTwo});
    const PlumeCompileConstant valuesOne[] = {{"Constants.A.X", PlumeTypes::Float, one.View()}};
    const PlumeCompileConstant valuesTwo[] = {{"Constants.A.X", PlumeTypes::Float, two.View()}};
    system.rapidIteration = false;
    const ContentHash baked = KeyOf(env, system, emitters);
    CHECK(!KeySame(base, baked));
    system.rapidIterationValues = valuesOne;
    const ContentHash bakedOne = KeyOf(env, system, emitters);
    system.rapidIterationValues = valuesTwo;
    CHECK(!KeySame(bakedOne, KeyOf(env, system, emitters)));
    system.rapidIterationValues = Span<const PlumeCompileConstant>();
    system.rapidIteration = true;

    const PlumeStaticValue staticOne[] = {{env.Intern("A.Switch"), KeyStaticOne}};
    const PlumeStaticValue staticTwo[] = {{env.Intern("A.Switch"), KeyStaticTwo}};
    system.staticValues = staticOne;
    const ContentHash withStatic = KeyOf(env, system, emitters);
    system.staticValues = staticTwo;
    CHECK(!KeySame(withStatic, KeyOf(env, system, emitters)));
    system.staticValues = Span<const PlumeStaticValue>();

    const PlumeUserParameterDecl users[] = {{env.Intern("User.Scale"), PlumeTypes::Float}};
    system.userParameters = users;
    CHECK(!KeySame(base, KeyOf(env, system, emitters)));
    system.userParameters = Span<const PlumeUserParameterDecl>();
    CHECK(KeySame(base, KeyOf(env, system, emitters)));

    // 시스템 문서 의미(시스템 생성 읽기가 있는 다른 그래프)·출력 노드.
    CHECK(!KeySame(base, KeyOf(env, probed, emitters)));
    const Guid spawn = system.spawn;
    system.spawn = Guid{0, KeyOtherOutput};
    CHECK(!KeySame(base, KeyOf(env, system, emitters)));
    system.spawn = spawn;
}

TEST(PlumeCompiler_CompileKeyEmitters) {
    // 이미터 이름·활성·순서·마커(영속 ID·localSpace·determinism·보간 생성·대상), 문서 의미, 출력
    // 노드, 활성 이미터 문서 없음 → 있음은 키를 바꾼다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    KeyChains(emitterA);
    SystemEmitterDoc emitterB(env);
    KeyChains(emitterB);
    SystemEmitterDoc written(env);
    written.Pass(written.emitterSpawn);
    written.Pass(written.emitterUpdate);
    written.WriteFloat(written.particleSpawn, "Particles.Size", KeyValueOne);
    written.Pass(written.particleUpdate);
    SystemDoc system(env);

    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            emitterB.Entry(1, SystemEmitterB)};
    const ContentHash base = KeyOf(env, system, emitters);
    PlumeSystemCompileEmitter reversed[] = {emitterB.Entry(1, SystemEmitterB),
                                            emitterA.Entry(0, SystemEmitterA)};
    CHECK(!KeySame(base, KeyOf(env, system, reversed)));

    const auto changed = [&](auto mutate) noexcept {
        PlumeSystemCompileEmitter copy[] = {emitters[0], emitters[1]};
        mutate(copy[0]);
        return !KeySame(base, KeyOf(env, system, copy));
    };
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept { e.name = "C"; }));
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept { e.enabled = false; }));
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept { e.persistentIds = true; }));
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept { e.localSpace = true; }));
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept { e.determinism = true; }));
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept {
        e.interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    }));
    CHECK(
        changed([](PlumeSystemCompileEmitter& e) noexcept { e.simTarget = PlumeSimTarget::Gpu; }));
    CHECK(changed([](PlumeSystemCompileEmitter& e) noexcept {
        e.particleSpawnOutput = Guid{0, KeyOtherOutput};
    }));
    CHECK(changed(
        [&](PlumeSystemCompileEmitter& e) noexcept { e.document = &written.doc.document; }));

    const ContentHash missing = [&]() noexcept {
        PlumeSystemCompileEmitter copy[] = {emitters[0], emitters[1]};
        copy[0].document = nullptr;
        return KeyOf(env, system, copy);
    }();
    CHECK(!KeySame(base, missing));
}

TEST(PlumeCompiler_CompileKeyEventHandlers) {
    // 처리기 수·처리기마다 모든 필드·처리기 차례, emitterDependencies(값·차례)는 키를 바꾼다
    // (08.21.2절). 같은 입력은 같은 키다. 다른 pool의 이벤트 이름은 InvalidArgument다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    KeyChains(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEventHandler first;
    first.id = Guid{0, KeyEventFirst};
    first.output = Guid{0, KeyEventOutput};
    first.sourceEventName = env.Intern("LocationEvent");
    PlumeSystemCompileEventHandler second = first;
    second.id = Guid{0, KeyEventSecond};
    const PlumeSystemCompileEventHandler handlers[] = {first, second};
    const Guid dependencies[] = {Guid{0, KeyEventFirst}, Guid{0, KeyEventSecond}};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const ContentHash none = KeyOf(env, system, emitters);
    emitters[0].eventHandlers = handlers;
    emitters[0].emitterDependencies = dependencies;
    const ContentHash base = KeyOf(env, system, emitters);
    CHECK(!KeySame(none, base));
    CHECK(KeySame(base, KeyOf(env, system, emitters)));

    const auto changed = [&](auto mutate) noexcept {
        PlumeSystemCompileEventHandler copy[] = {first, second};
        mutate(copy[0]);
        PlumeSystemCompileEmitter entry[] = {emitters[0]};
        entry[0].eventHandlers = copy;
        return !KeySame(base, KeyOf(env, system, entry));
    };
    using Handler = PlumeSystemCompileEventHandler;
    CHECK(changed([](Handler& h) noexcept { h.id = Guid{0, KeyEventOther}; }));
    CHECK(changed([](Handler& h) noexcept { h.output = Guid{0, KeyEventOther}; }));
    CHECK(
        changed([](Handler& h) noexcept { h.mode = PlumeScriptExecutionMode::SpawnedParticles; }));
    CHECK(changed([](Handler& h) noexcept { h.updateInitialValues = false; }));
    CHECK(changed([](Handler& h) noexcept { h.sourceEmitterId = Guid{0, KeyEventOther}; }));
    CHECK(changed([&](Handler& h) noexcept { h.sourceEventName = env.Intern("OtherEvent"); }));
    CHECK(changed([](Handler& h) noexcept { h.sourceEventName = Name(); }));
    CHECK(changed([](Handler& h) noexcept { h.spawnNumber = KeyEventCount; }));
    CHECK(changed([](Handler& h) noexcept { h.maxEventsPerFrame = KeyEventCount; }));
    CHECK(changed([](Handler& h) noexcept { h.randomSpawnNumber = true; }));
    CHECK(changed([](Handler& h) noexcept { h.minSpawnNumber = KeyEventCount; }));

    {
        const PlumeSystemCompileEventHandler reversed[] = {second, first};
        PlumeSystemCompileEmitter entry[] = {emitters[0]};
        entry[0].eventHandlers = reversed;
        CHECK(!KeySame(base, KeyOf(env, system, entry)));
        entry[0].eventHandlers = Span<const PlumeSystemCompileEventHandler>(handlers, 1);
        CHECK(!KeySame(base, KeyOf(env, system, entry)));
    }

    {
        const Guid reversed[] = {dependencies[1], dependencies[0]};
        PlumeSystemCompileEmitter entry[] = {emitters[0]};
        entry[0].emitterDependencies = reversed;
        CHECK(!KeySame(base, KeyOf(env, system, entry)));
        entry[0].emitterDependencies = Span<const Guid>();
        CHECK(!KeySame(base, KeyOf(env, system, entry)));
    }

    // 비활성 이미터의 처리기·의존은 키에 들지 않는다(컴파일하지 않는다).
    {
        PlumeSystemCompileEmitter disabled[] = {emitters[0]};
        disabled[0].enabled = false;
        const ContentHash withHandlers = KeyOf(env, system, disabled);
        disabled[0].eventHandlers = Span<const PlumeSystemCompileEventHandler>();
        disabled[0].emitterDependencies = Span<const Guid>();
        CHECK(KeySame(withHandlers, KeyOf(env, system, disabled)));
    }

    ScriptEnv other;
    PlumeSystemCompileEventHandler foreign[] = {first};
    foreign[0].sourceEventName = other.Intern("LocationEvent");
    emitters[0].eventHandlers = foreign;
    auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    REQUIRE(!key);
    CHECK(key.Error() == ErrorCode::InvalidArgument);
}

TEST(PlumeCompiler_CompileKeyCalledScripts) {
    // 부른 스크립트: 두 단계 아래 문서가 바뀜, 출력에 닿지 않는 호출의 문서가 바뀜, 해석 실패 →
    // 성공은 키를 바꾼다. 해석기 할당 실패는 OutOfMemory다.
    ScriptEnv env;
    ScriptDoc outer(env);
    KeyOuterModule(outer);
    ScriptDoc innerAge(env);
    SystemAccelModule(innerAge, "float", "Particles.Age");
    ScriptDoc innerSize(env);
    SystemAccelModule(innerSize, "float", "Particles.Size");
    ScriptDoc looseAge(env);
    SystemAccelModule(looseAge, "float", "Particles.Age");
    ScriptDoc looseSize(env);
    SystemAccelModule(looseSize, "float", "Particles.Size");
    SystemEmitterDoc emitterA(env);
    KeyCallingEmitter(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};

    ScriptLibrary base;
    base.Add(CallScriptId(KeyOuterScript), outer);
    base.Add(CallScriptId(KeyInnerScript), innerAge);
    base.Add(CallScriptId(KeyLooseScript), looseAge);
    system.scripts = &base;
    const ContentHash baseKey = KeyOf(env, system, emitters);
    CHECK(KeySame(baseKey, KeyOf(env, system, emitters)));

    ScriptLibrary deeper;
    deeper.Add(CallScriptId(KeyOuterScript), outer);
    deeper.Add(CallScriptId(KeyInnerScript), innerSize);
    deeper.Add(CallScriptId(KeyLooseScript), looseAge);
    system.scripts = &deeper;
    CHECK(!KeySame(baseKey, KeyOf(env, system, emitters)));

    ScriptLibrary loose;
    loose.Add(CallScriptId(KeyOuterScript), outer);
    loose.Add(CallScriptId(KeyInnerScript), innerAge);
    loose.Add(CallScriptId(KeyLooseScript), looseSize);
    system.scripts = &loose;
    CHECK(!KeySame(baseKey, KeyOf(env, system, emitters)));

    ScriptLibrary missing;
    missing.Add(CallScriptId(KeyOuterScript), outer);
    missing.Add(CallScriptId(KeyLooseScript), looseAge);
    system.scripts = &missing;
    CHECK(!KeySame(baseKey, KeyOf(env, system, emitters)));

    ScriptLibrary failing;
    failing.outOfMemory = true;
    system.scripts = &failing;
    auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    REQUIRE(!key);
    CHECK(key.Error() == ErrorCode::OutOfMemory);
}

TEST(PlumeCompiler_CompileKeyEmptyScriptNotResolved) {
    // 빈 script의 호출(포트 함수 호출 자리 — 9.8.5절)은 해석기에 묻지 않는다: 할당에 실패하는
    // 해석기여도 키는 나온다(전에는 쿠킹 해석기가 "script 0 not a cook dependency" 헛경고를 냈다).
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    (void)ModuleCall(emitter.doc, "Empty", AssetId{});
    emitter.Pass(emitter.particleSpawn);
    emitter.Pass(emitter.particleUpdate);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};

    ScriptLibrary failing;
    failing.outOfMemory = true;
    system.scripts = &failing;
    auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    CHECK(static_cast<bool>(key));

    // 빈 script가 아닌 호출은 그대로 묻는다(할당 실패가 키 실패다).
    (void)ModuleCall(emitter.doc, "Named", CallScriptId(KeyLooseScript));
    auto named = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    REQUIRE(!named);
    CHECK(named.Error() == ErrorCode::OutOfMemory);
}

TEST(PlumeCompiler_CompileKeyBytesHoldTypesAndTables) {
    // 키 byte에 쓰는 사용자 struct의 정의(성분 이름)와 엔진 상수 표가 있고, 쓰지 않는 사용자
    // struct는 없다. 타입 번호가 아니라 이름이라 등록 순서와 무관하다.
    const PlumeStructMember used[] = {{"KeyTestAlpha", PlumeTypes::Float},
                                      {"KeyTestBeta", PlumeTypes::Int}};
    const PlumeStructMember unused[] = {{"KeyTestGamma", PlumeTypes::Float}};
    REQUIRE(static_cast<bool>(PlumeTypeRegistry::RegisterStruct("KeyTestUsed", used)));
    REQUIRE(static_cast<bool>(PlumeTypeRegistry::RegisterStruct("KeyTestUnused", unused)));

    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    ScriptDoc& doc = emitterA.doc;
    const Guid set = doc.MapSet({{"Particles.Hit", "KeyTestUsed"}});
    doc.Connect(emitterA.map, "Output", set, "Source");
    doc.Connect(set, "Dest", emitterA.particleSpawn, "Source");
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(plume_compiler_detail::WritePlumeSystemCompileKeyBytes(
        system.Request(env, emitters), bytes)));
    // 키 byte는 머리 문자열(길이 + byte) 다음에 컴파일러 버전이다(버전을 올리면 키가 바뀐다).
    const StringView magic = "PlumeSystemCompileKey";
    const usize versionAt = sizeof(uint32) + magic.ByteCount();
    REQUIRE(bytes.Size() >= versionAt + sizeof(uint32));
    CHECK(KeyBytesHold(bytes, magic));
    CHECK(KeyU32At(bytes, 0) == magic.ByteCount());
    CHECK(KeyU32At(bytes, versionAt) == PlumeCompilerVersion);
    CHECK(KeyBytesHold(bytes, "KeyTestUsed"));
    CHECK(KeyBytesHold(bytes, "KeyTestAlpha"));
    CHECK(KeyBytesHold(bytes, "KeyTestBeta"));
    CHECK(!KeyBytesHold(bytes, "KeyTestUnused"));
    CHECK(!KeyBytesHold(bytes, "KeyTestGamma"));
    CHECK(KeyBytesHold(bytes, "Engine.DeltaTime"));
    CHECK(KeyBytesHold(bytes, PlumeExecutionStateTypeName));
}

TEST(PlumeCompiler_CompileKeyHoldsClearEachFrame) {
    // 구조체 정의 record는 member 목록 다음에 clearEachFrame 마커(uint32)를 둔다: 마커만 다른
    // 정의(다른 프로세스의 같은 이름)는 다른 키다(06.12.23절 PUD124).
    const PlumeStructMember cleared[] = {{"KeyClearOnly", PlumeTypes::Float}};
    const PlumeStructMember kept[] = {{"KeyKeepOnly", PlumeTypes::Float}};
    REQUIRE(static_cast<bool>(PlumeTypeRegistry::RegisterStruct(
        "KeyTestCleared", cleared, PlumeStructOptions{.clearEachFrame = true})));
    REQUIRE(static_cast<bool>(PlumeTypeRegistry::RegisterStruct("KeyTestKept", kept)));

    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    ScriptDoc& doc = emitterA.doc;
    const Guid set =
        doc.MapSet({{"Particles.Cleared", "KeyTestCleared"}, {"Particles.Kept", "KeyTestKept"}});
    doc.Connect(emitterA.map, "Output", set, "Source");
    doc.Connect(set, "Dest", emitterA.particleSpawn, "Source");
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(plume_compiler_detail::WritePlumeSystemCompileKeyBytes(
        system.Request(env, emitters), bytes)));
    CHECK(KeyFlagAfterMember(bytes, "KeyClearOnly") == 1);
    CHECK(KeyFlagAfterMember(bytes, "KeyKeepOnly") == 0);
}

TEST(PlumeCompiler_CompileKeyNameFailures) {
    // 요청 이름이 등록표 pool의 이름이 아니거나(다른 pool의 Name) 모르는 타입이면 빈 글로 쓰지 않고
    // InvalidArgument다(빈 글이면 다른 입력이 같은 키가 된다).
    ScriptEnv env;
    ScriptEnv other;
    SystemEmitterDoc emitterA(env);
    KeyChains(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    system.trim = true;
    const Name foreign[] = {other.Intern("Particles.Foreign")};
    emitters[0].attributesToPreserve = foreign;
    auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    REQUIRE(!key);
    CHECK(key.Error() == ErrorCode::InvalidArgument);
    emitters[0].attributesToPreserve = Span<const Name>();

    const PlumeUserParameterDecl users[] = {{env.Intern("User.Unknown"), PlumeTypeId()}};
    system.userParameters = users;
    key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    REQUIRE(!key);
    CHECK(key.Error() == ErrorCode::InvalidArgument);
}

TEST(PlumeCompiler_CompileKeyCalledVariables) {
    // 부른 스크립트의 변수 기본값 모드(06.12.16 PU4f2c1): 같은 목록은 같은 키, 모드·binding·차례가
    // 바뀌면 다른 키, Binding이 아닌 모드에 남은 binding은 키에 없다(컴파일이 보지 않는다).
    ScriptEnv env;
    ScriptDoc outer(env);
    KeyOuterModule(outer);
    ScriptDoc inner(env);
    SystemAccelModule(inner, "float", "Particles.Age");
    ScriptDoc loose(env);
    SystemAccelModule(loose, "float", "Particles.Age");
    SystemEmitterDoc emitterA(env);
    KeyCallingEmitter(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const auto keyWith = [&](Span<const PlumeCompileVariable> variables) noexcept {
        ScriptLibrary library;
        library.Add(CallScriptId(KeyOuterScript), outer);
        library.Add(CallScriptId(KeyInnerScript), inner, variables);
        library.Add(CallScriptId(KeyLooseScript), loose);
        system.scripts = &library;
        const ContentHash key = KeyOf(env, system, emitters);
        system.scripts = nullptr;
        return key;
    };

    const Name accel = env.Intern("Module.Accel");
    const Name deltaTime = env.Intern("Engine.DeltaTime");
    const Name owner = env.Intern("Engine.Owner.Position");
    const Name other = env.Intern("Transient.Other");
    const PlumeCompileVariable bound[] = {
        {accel, PlumeTypes::Float, PlumeDefaultMode::Binding, deltaTime}};
    const PlumeCompileVariable reboundTo[] = {
        {accel, PlumeTypes::Float, PlumeDefaultMode::Binding, owner}};
    const PlumeCompileVariable failing[] = {
        {accel, PlumeTypes::Float, PlumeDefaultMode::FailIfPreviouslyNotSet, Name()}};
    const PlumeCompileVariable failingLeftover[] = {
        {accel, PlumeTypes::Float, PlumeDefaultMode::FailIfPreviouslyNotSet, deltaTime}};
    const PlumeCompileVariable pair[] = {
        {accel, PlumeTypes::Float, PlumeDefaultMode::Binding, deltaTime},
        {other, PlumeTypes::Float, PlumeDefaultMode::Value, Name()}};
    const PlumeCompileVariable swapped[] = {
        {other, PlumeTypes::Float, PlumeDefaultMode::Value, Name()},
        {accel, PlumeTypes::Float, PlumeDefaultMode::Binding, deltaTime}};

    const ContentHash none = keyWith(Span<const PlumeCompileVariable>());
    const ContentHash boundKey = keyWith(bound);
    CHECK(KeySame(boundKey, keyWith(bound)));
    CHECK(!KeySame(none, boundKey));
    CHECK(!KeySame(boundKey, keyWith(reboundTo)));
    CHECK(!KeySame(boundKey, keyWith(failing)));
    CHECK(KeySame(keyWith(failing), keyWith(failingLeftover)));
    CHECK(!KeySame(keyWith(pair), keyWith(swapped)));
}

} // namespace rocks::plume_compiler_test
