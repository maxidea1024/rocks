#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteReader.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU4e3a 결과 형식 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e3, 시험 목록 06.12.12절): 컴파일 결과 → byte → PlumeCompiledSystemData 왕복(바이트 코드·
// layout 배치·uniform 근원·User 이름·즉시 상수·통계·비활성 이미터), 읽은 바이트 코드 Load, 같은
// 입력 같은 byte·형식 버전 5·빈 즉시 상수 구역 없음·실패 결과 쓰기, 타입 칸은 이름 문자열, 엔진
// 근원은 이름으로 결합, 읽기 실패면 out 그대로. 보간 생성 역할·이전 값 근원 왕복은 PU5d1이다
// (08.18.3절).
namespace rocks::plume_compiler_test {

namespace {

constexpr float FormatGravity = 3.0f;
constexpr usize FormatVersionOffset = 4;
// 지금 형식 버전이다(PU8c1 원소 source·PortSources 구역 — 09.9.4절).
constexpr uint32 FormatCurrentVersion = 9;
constexpr usize FormatTextAlignment = 4;
constexpr StringView FormatEmitterB = "B";
constexpr StringView FormatNotWritten = "Plume compiled system was not written: {Cause}";

// 이미터 A(활성 — 엔진·User·인스턴스·근원 없음·즉시 상수 근원)와 B(비활성)의 시스템이다.
struct FormatScene {
    explicit FormatScene(ScriptEnv& envIn) noexcept
        : env(envIn), accel(envIn), emitterA(envIn), emitterB(envIn), system(envIn) {
        SystemAccelModule(accel, "float", "Particles.Age");
        scripts.Add(CallScriptId(1), accel);
        SystemReads(emitterA, emitterA.emitterSpawn,
                    {{"Engine.DeltaTime", "float", "Emitter.P1"},
                     {"Engine.Emitter.NumParticles", "int", "Emitter.P2"},
                     {"User.Scale", "float", "Emitter.P4"},
                     {"User.Missing", "float", "Emitter.P5"}});
        emitterA.Pass(emitterA.emitterUpdate);
        ScriptDoc& doc = emitterA.doc;
        const Guid gravity = ModuleCall(doc, "Gravity", CallScriptId(1));
        doc.Connect(emitterA.map, "Output", gravity, "Source");
        doc.Connect(gravity, "Dest", emitterA.particleSpawn, "Source");
        SystemReads(emitterA, emitterA.particleUpdate,
                    {{"Emitter.P1", "float", "Particles.Q2"},
                     {"User.Scale", "float", "Particles.Q3"},
                     {"Engine.DeltaTime", "float", "Particles.Q4"}});
        emitterB.Pass(emitterB.emitterSpawn);
        emitterB.Pass(emitterB.emitterUpdate);
        emitterB.Pass(emitterB.particleSpawn);
        emitterB.Pass(emitterB.particleUpdate);
        gravityValue = FloatBytes({FormatGravity});
        constants[0] = {"Constants.A.Gravity.Accel", PlumeTypes::Float, gravityValue.View()};
        users[0] = {env.Intern("User.Scale"), PlumeTypes::Float};
        system.scripts = &scripts;
        system.rapidIterationValues = constants;
        system.userParameters = users;
    }

    PlumeCompiledSystem Compile(bool rapid) noexcept {
        system.rapidIteration = rapid;
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                emitterB.Entry(1, FormatEmitterB)};
        emitters[0].persistentIds = true;
        emitters[1].enabled = false;
        PlumeCompiledSystem compiled = system.Compile(env, emitters);
        Need(compiled.succeeded, "format test compile failed");
        return compiled;
    }

    ScriptEnv& env;
    ScriptDoc accel;
    ScriptLibrary scripts;
    SystemEmitterDoc emitterA;
    SystemEmitterDoc emitterB;
    SystemDoc system;
    Array<uint8> gravityValue{TestAllocator()};
    PlumeCompileConstant constants[1];
    PlumeUserParameterDecl users[1];
};

Array<uint8> FormatWrite(const PlumeCompiledSystem& compiled) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)), "format write failed");
    return bytes;
}

bool FormatSameLayout(const PlumeDataSetLayout& read, const PlumeDataSetLayout& written) noexcept {
    if (read.VariableCount() != written.VariableCount() ||
        read.RequiresPersistentIds() != written.RequiresPersistentIds()) {
        return false;
    }

    for (int32 index = 0; index < read.VariableCount(); ++index) {
        const PlumeDataSetVariable left = read.Variable(index);
        const PlumeDataSetVariable right = written.Variable(index);
        if (left.name != right.name || left.type != right.type ||
            left.floatStart != right.floatStart || left.int32Start != right.int32Start ||
            left.halfStart != right.halfStart || left.floatCount != right.floatCount ||
            left.int32Count != right.int32Count || left.halfCount != right.halfCount) {
            return false;
        }
    }

    return true;
}

// 읽은 근원 하나가 쓴 근원과 같은가(이름·타입·종류·이미터 — User 번호는 userNames로 이름 비교).
bool FormatSameSource(const PlumeCompiledSystemData& data, StringView readName,
                      PlumeTypeId readType, const PlumeUniformSource& read, StringView writtenName,
                      PlumeTypeId writtenType, const PlumeUniformSource& written) noexcept {
    if (readName != writtenName || readType != writtenType || read.kind != written.kind ||
        read.emitter != written.emitter || read.previous != written.previous) {
        return false;
    }

    if (written.kind != PlumeUniformSourceKind::User) {
        return read.index == written.index;
    }

    // 이전 값(PREV_User.X)의 userNames 이름은 접두사를 뗀 근원 이름(User.X)이다.
    StringView userName = writtenName;
    if (written.previous) {
        if (!userName.StartsWith(PlumePreviousUniformPrefix, StringComparison::CaseSensitive)) {
            return false;
        }

        const usize prefix = PlumePreviousUniformPrefix.ByteCount();
        userName = userName.SliceBytes(prefix, userName.ByteCount() - prefix);
    }

    return read.index >= 0 && static_cast<usize>(read.index) < data.userNames.Size() &&
           data.userNames[read.index].View() == userName;
}

// 읽은 스크립트가 쓴 스크립트와 같은가(바이트 코드·통계·uniform·매개변수, User는 userNames로 이름
// 비교).
bool FormatSameScript(const PlumeCompiledSystemData& data, const PlumeCompiledScriptData& read,
                      const PlumeCompiledScript& written, PlumeScriptRole role) noexcept {
    if (read.role != role || !SystemSameBytes(read.bytecode, written.vm.bytecode) ||
        read.stats.instructionCount != written.vm.instructionCount ||
        read.stats.registerCount != written.vm.registerCount ||
        read.stats.literalCount != written.vm.literalCount ||
        read.stats.uniformCount != written.vm.uniformCount ||
        read.stats.bytecodeBytes != written.vm.bytecode.Size() ||
        read.uniforms.Size() != written.uniforms.Size()) {
        return false;
    }

    for (usize index = 0; index < read.uniforms.Size(); ++index) {
        const PlumeCompiledUniformData& left = read.uniforms[index];
        const PlumeCompiledUniform& right = written.uniforms[index];
        if (left.firstSlot != right.firstSlot || left.slotCount != right.slotCount ||
            !FormatSameSource(data, left.name.View(), left.type, left.source, right.name.View(),
                              right.type, written.uniformSources[index])) {
            return false;
        }
    }

    // 인스턴스 매개변수(PU5a — 8.15.4절): 목록·근원이 같고, 읽은 layout은 목록 차례 열이며
    // 프로그램 데이터셋 1 입력 수가 그 layout과 같다(매개변수가 없으면 데이터셋 하나).
    if (read.parameters.Size() != written.parameters.Size() ||
        read.parameterLayout.VariableCount() != static_cast<int32>(written.parameters.Size())) {
        return false;
    }

    for (usize index = 0; index < read.parameters.Size(); ++index) {
        const PlumeCompiledParameterData& left = read.parameters[index];
        const PlumeCompiledParameter& right = written.parameters[index];
        const PlumeDataSetVariable column =
            read.parameterLayout.Variable(static_cast<int32>(index));
        if (column.name != right.name.View() || column.type != right.type ||
            !FormatSameSource(data, left.name.View(), left.type, left.source, right.name.View(),
                              right.type, written.parameterSources[index])) {
            return false;
        }
    }

    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!PlumeVmProgram::Load(read.bytecode.View(), program, rejection)) {
        return false;
    }

    return ParameterProgramFits(program, read.parameterLayout);
}

// SystemLayout 구역의 변수 타입 칸이 타입 등록표 이름 문자열인가.
bool FormatLayoutTypesAreNames(Span<const uint8> section,
                               const PlumeDataSetLayout& layout) noexcept {
    ByteReader reader(section);
    if (reader.ReadU32LE() != static_cast<uint32>(layout.VariableCount())) {
        return false;
    }

    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        for (usize text = 0; text < 2; ++text) {
            const uint32 length = reader.ReadU32LE();
            const Span<const uint8> bytes = reader.Take(length);
            const usize rest = reader.Position() % FormatTextAlignment;
            reader.Skip(rest == 0 ? 0 : FormatTextAlignment - rest);
            const StringView value(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
            const PlumeDataSetVariable variable = layout.Variable(index);
            const StringView expected =
                text == 0 ? variable.name : PlumeTypeRegistry::Name(variable.type);
            if (reader.Failed() || value != expected) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(PlumeCompiler_CompiledFormatRoundTrip) {
    // 쓴 결과를 읽으면 스크립트(바이트 코드·통계·uniform 근원)·layout 배치·실행 상태 열·이미터
    // 마커·User 이름·즉시 상수가 같고, 바이트 코드는 PlumeVmProgram::Load를 통과한다. 엔진 근원은
    // 이름으로 다시 찾은 엔진 상수 표 번호다. 비활성 이미터는 스크립트·layout이 비어 있다.
    ScriptEnv env;
    FormatScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile(true);
    REQUIRE(compiled.liveConstants.Size() == 1);
    const Array<uint8> bytes = FormatWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));

    CHECK(FormatSameScript(data, data.systemSpawn, compiled.systemSpawn,
                           PlumeScriptRole::SystemSpawn));
    CHECK(FormatSameScript(data, data.systemUpdate, compiled.systemUpdate,
                           PlumeScriptRole::SystemUpdate));
    CHECK(FormatSameLayout(data.instanceLayout, compiled.instanceLayout));
    CHECK(data.systemExecutionState == compiled.systemExecutionState);
    CHECK(data.systemExecutionState >= 0);
    REQUIRE(data.emitters.Size() == 2);
    const PlumeCompiledEmitterData& a = data.emitters[0];
    const PlumeCompiledEmitter& writtenA = compiled.emitters[0];
    CHECK(a.id == StageEmitterId(0));
    CHECK(a.name.View() == SystemEmitterA);
    CHECK(a.enabled && a.persistentIds);
    CHECK(FormatSameScript(data, a.particleSpawn, writtenA.particleSpawn,
                           PlumeScriptRole::ParticleSpawn));
    CHECK(FormatSameScript(data, a.particleUpdate, writtenA.particleUpdate,
                           PlumeScriptRole::ParticleUpdate));
    CHECK(FormatSameLayout(a.particleLayout, writtenA.particleLayout));
    CHECK(a.particleLayout.RequiresPersistentIds());
    CHECK(a.executionState == writtenA.executionState);
    CHECK(a.executionState >= 0);
    CHECK(a.spawnInfos.Size() == writtenA.spawnInfos.Size());

    const PlumeCompiledEmitterData& b = data.emitters[1];
    CHECK(b.id == StageEmitterId(1));
    CHECK(b.name.View() == FormatEmitterB);
    CHECK(!b.enabled);
    CHECK(b.particleSpawn.bytecode.IsEmpty() && b.particleUpdate.bytecode.IsEmpty());
    CHECK(b.particleLayout.VariableCount() == 0);

    REQUIRE(data.userNames.Size() == 1);
    CHECK(data.userNames[0].View() == "User.Scale");
    REQUIRE(data.liveConstants.Size() == 1);
    CHECK(data.liveConstants[0].name.View() == "Constants.A.Gravity.Accel");
    CHECK(data.liveConstants[0].type == PlumeTypes::Float);
    CHECK(SystemSameBytes(data.liveConstants[0].defaultValue,
                          compiled.liveConstants[0].defaultValue));
    CHECK(SystemSameBytes(data.liveConstants[0].value, scene.gravityValue));

    // 엔진 근원: 이미터 별칭(Engine.A.NumParticles)은 표 이름 Engine.Emitter.NumParticles로
    // 결합된다. 시스템 단계라 인스턴스 매개변수다(PU5a). User 값도 매개변수다.
    bool aliasFound = false;
    for (const PlumeCompiledParameterData& parameter : data.systemSpawn.parameters) {
        if (parameter.name.View() == "Engine.A.NumParticles") {
            aliasFound = true;
            CHECK(parameter.source.kind == PlumeUniformSourceKind::Engine);
            CHECK(parameter.source.emitter == 0);
            CHECK(PlumeEngineConstants()[parameter.source.index].name ==
                  "Engine.Emitter.NumParticles");
        }
    }

    CHECK(aliasFound);
    CHECK(data.systemSpawn.parameters.Size() == 3);
    const PlumeCompiledParameterData* scale = FindParameter(data.systemSpawn, "User.Scale");
    const PlumeCompiledParameterData* missing = FindParameter(data.systemSpawn, "User.Missing");
    REQUIRE(scale != nullptr && missing != nullptr);
    CHECK(scale->source.kind == PlumeUniformSourceKind::User);
    CHECK(missing->source.kind == PlumeUniformSourceKind::Unbound);
    CHECK(data.systemSpawn.parameterLayout.FloatComponentCount() == 2);
    CHECK(data.systemSpawn.parameterLayout.Int32ComponentCount() == 1);
    CHECK(data.systemUpdate.parameters.IsEmpty());
    CHECK(a.particleUpdate.parameters.IsEmpty());
}

TEST(PlumeCompiler_CompiledFormatInterpolatedSpawn) {
    // 보간 생성 이미터(08.18.3절): 입자 생성은 역할 ParticleSpawnInterpolated로 쓰고 읽으며, 이전
    // 값 uniform의 근원은 짝 이름으로 결합한 값 + previous다 — 엔진 값(PREV_Engine.Time), User
    // 값(PREV_User.Speed — userNames에는 User.Speed), 인스턴스 속성(PREV_A.Rate — 이미터 A의
    // Emitter.Rate).
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    const Guid get = emitter.doc.MapGet(
        {{"Engine.Time", "float"}, {"User.Speed", "float"}, {"Emitter.Rate", "float"}});
    const Guid set = emitter.doc.MapSet(
        {{"Particles.Age", "float"}, {"Particles.Speed", "float"}, {"Particles.Mass", "float"}});
    emitter.doc.Connect(emitter.map, "Output", get, "Source");
    emitter.doc.Connect(emitter.map, "Output", set, "Source");
    emitter.doc.Connect(get, "Engine.Time", set, "Particles.Age");
    emitter.doc.Connect(get, "User.Speed", set, "Particles.Speed");
    emitter.doc.Connect(get, "Emitter.Rate", set, "Particles.Mass");
    emitter.doc.Connect(set, "Dest", emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    SystemDoc system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Speed"), PlumeTypes::Float}};
    system.userParameters = Span<const PlumeUserParameterDecl>(users);
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    const Array<uint8> bytes = FormatWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 1);
    const PlumeCompiledScriptData& spawn = data.emitters[0].particleSpawn;
    CHECK(FormatSameScript(data, spawn, compiled.emitters[0].particleSpawn,
                           PlumeScriptRole::ParticleSpawnInterpolated));
    CHECK(FormatSameScript(data, data.emitters[0].particleUpdate,
                           compiled.emitters[0].particleUpdate, PlumeScriptRole::ParticleUpdate));
    usize previousFound = 0;
    for (const PlumeCompiledUniformData& uniform : spawn.uniforms) {
        if (uniform.name.View() == "PREV_Engine.Time") {
            ++previousFound;
            CHECK(uniform.source.previous);
            CHECK(uniform.source.kind == PlumeUniformSourceKind::Engine);
            CHECK(PlumeEngineConstants()[static_cast<usize>(uniform.source.index)].name ==
                  "Engine.Time");
        }

        if (uniform.name.View() == "PREV_User.Speed") {
            ++previousFound;
            CHECK(uniform.source.previous);
            REQUIRE(uniform.source.kind == PlumeUniformSourceKind::User);
            REQUIRE(uniform.source.index >= 0 &&
                    static_cast<usize>(uniform.source.index) < data.userNames.Size());
            CHECK(data.userNames[static_cast<usize>(uniform.source.index)].View() == "User.Speed");
        }

        if (uniform.name.View() == "PREV_A.Rate") {
            ++previousFound;
            CHECK(uniform.source.previous);
            CHECK(uniform.source.kind == PlumeUniformSourceKind::InstanceAttribute);
        }
    }

    CHECK(previousFound == 3);
}

TEST(PlumeCompiler_CompiledFormatDeterministic) {
    // 두 번 컴파일·두 번 쓰면 같은 byte, 형식 버전 7, 굽기(즉시 상수 없음)면 LiveConstants 구역이
    // 없다. 이벤트가 없어도 이벤트 구역 셋은 있다(08.21.4절). 타입 칸은 등록표 이름 문자열이다(타입
    // 번호가 아님).
    ScriptEnv env;
    FormatScene scene(env);
    const Array<uint8> first = FormatWrite(scene.Compile(true));
    const Array<uint8> second = FormatWrite(scene.Compile(true));
    CHECK(SystemSameBytes(first, second));
    ByteReader version(first.View());
    REQUIRE(version.Skip(FormatVersionOffset));
    CHECK(version.ReadU32LE() == PlumeCompiledFormatVersion);
    CHECK(PlumeCompiledFormatVersion == FormatCurrentVersion);

    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(first.View(), sections)));
    CHECK(!sections.Get(PlumeCompiledSection::LiveConstants).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::PortBindings).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::PortSources).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::RendererBindings).IsEmpty());
    CHECK(!sections.Get(PlumeCompiledSection::EventGenerators).IsEmpty());
    CHECK(!sections.Get(PlumeCompiledSection::EventHandlers).IsEmpty());
    CHECK(!sections.Get(PlumeCompiledSection::EmitterOrder).IsEmpty());

    const PlumeCompiledSystem baked = scene.Compile(false);
    CHECK(baked.liveConstants.IsEmpty());
    const Array<uint8> bakedBytes = FormatWrite(baked);
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bakedBytes.View(), sections)));
    CHECK(sections.Get(PlumeCompiledSection::LiveConstants).IsEmpty());
    CHECK(FormatLayoutTypesAreNames(sections.Get(PlumeCompiledSection::SystemLayout),
                                    baked.instanceLayout));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bakedBytes.View(), data)));
    CHECK(data.liveConstants.IsEmpty());
}

TEST(PlumeCompiler_CompiledFormatRejects) {
    // 실패 결과 쓰기는 InvalidArgument와 Error 로그다. 읽기가 실패하면 out은 그대로다.
    ScriptEnv env;
    FormatScene scene(env);
    PlumeCompiledSystem compiled = scene.Compile(true);
    const Array<uint8> bytes = FormatWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));

    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    compiled.succeeded = false;
    Array<uint8> failed(TestAllocator());
    auto written = WritePlumeCompiledSystemData(compiled, failed);
    REQUIRE(!written);
    CHECK(written.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, FormatNotWritten) == 1);

    Array<uint8> truncated(TestAllocator());
    REQUIRE(static_cast<bool>(truncated.TryAppend(bytes.View())));
    truncated[truncated.Size() - 1] ^= 0xFF;
    auto read = ReadPlumeCompiledSystemData(truncated.View(), data);
    REQUIRE(!read);
    CHECK(read.Error() == ErrorCode::CorruptData);
    CHECK(data.emitters.Size() == 2);
    CHECK(data.userNames.Size() == 1);
}

} // namespace rocks::plume_compiler_test
