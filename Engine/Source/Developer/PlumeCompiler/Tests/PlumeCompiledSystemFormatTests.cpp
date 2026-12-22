#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteReader.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU4e3a 결과 형식 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e3, 시험 목록 06.12.12절): 컴파일 결과 → byte → PlumeCompiledSystemData 왕복(바이트 코드·
// layout 배치·uniform 근원·User 이름·즉시 상수·통계·비활성 이미터), 읽은 바이트 코드 Load, 같은
// 입력 같은 byte·형식 버전 2·빈 즉시 상수 구역 없음·실패 결과 쓰기, 타입 칸은 이름 문자열, 엔진
// 근원은 이름으로 결합, 읽기 실패면 out 그대로.
namespace rocks::plume_compiler_test {

namespace {

constexpr float FormatGravity = 3.0f;
constexpr usize FormatVersionOffset = 4;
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

// 읽은 스크립트가 쓴 스크립트와 같은가(바이트 코드·통계·uniform, User는 userNames로 이름 비교).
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
        const PlumeUniformSource& source = written.uniformSources[index];
        if (left.name.View() != right.name.View() || left.type != right.type ||
            left.firstSlot != right.firstSlot || left.slotCount != right.slotCount ||
            left.source.kind != source.kind || left.source.emitter != source.emitter) {
            return false;
        }

        if (source.kind == PlumeUniformSourceKind::User) {
            if (left.source.index < 0 ||
                static_cast<usize>(left.source.index) >= data.userNames.Size() ||
                data.userNames[left.source.index].View() != right.name.View()) {
                return false;
            }
        } else if (left.source.index != source.index) {
            return false;
        }
    }

    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    return static_cast<bool>(PlumeVmProgram::Load(read.bytecode.View(), program, rejection));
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
    // 결합된다.
    bool aliasFound = false;
    for (const PlumeCompiledUniformData& uniform : data.systemSpawn.uniforms) {
        if (uniform.name.View() == "Engine.A.NumParticles") {
            aliasFound = true;
            CHECK(uniform.source.kind == PlumeUniformSourceKind::Engine);
            CHECK(uniform.source.emitter == 0);
            CHECK(PlumeEngineConstants()[uniform.source.index].name ==
                  "Engine.Emitter.NumParticles");
        }
    }

    CHECK(aliasFound);
}

TEST(PlumeCompiler_CompiledFormatDeterministic) {
    // 두 번 컴파일·두 번 쓰면 같은 byte, 형식 버전 2, 굽기(즉시 상수 없음)면 LiveConstants 구역이
    // 없다. 타입 칸은 등록표 이름 문자열이다(타입 번호가 아님).
    ScriptEnv env;
    FormatScene scene(env);
    const Array<uint8> first = FormatWrite(scene.Compile(true));
    const Array<uint8> second = FormatWrite(scene.Compile(true));
    CHECK(SystemSameBytes(first, second));
    ByteReader version(first.View());
    REQUIRE(version.Skip(FormatVersionOffset));
    CHECK(version.ReadU32LE() == PlumeCompiledFormatVersion);
    CHECK(PlumeCompiledFormatVersion == 3);

    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(first.View(), sections)));
    CHECK(!sections.Get(PlumeCompiledSection::LiveConstants).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::PortBindings).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::RendererBindings).IsEmpty());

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
