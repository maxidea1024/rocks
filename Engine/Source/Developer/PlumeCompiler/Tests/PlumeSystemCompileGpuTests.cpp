#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeGpuThreadValue.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSimulationStage.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUniformSourceKind.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeHlslBackend.h>
#include <TestSupport/Test.h>

// PU9b1 GPU kernel 합성·형식 시험이다(Docs/Design/Plume/08-Simulation/
// 08.27-Pu9b1GpuCompileFormat.ko.md 8.27.5절): 시스템 컴파일러가 Gpu 이미터마다 만든 kernel이 같은
// IR·thread 표로 백엔드를 직접 부른 것과 같은 byte인가, thread 표가 자기 이미터의 다섯 값만 slot
// 오름차순으로 담는가(다른 이미터 이름 값·갱신 쪽 SpawnGroup·일반 엔진 값은 빠짐), 보간 생성은
// link IR의 SpawnInterval·InterpStartDt를 담는가, 영속 ID 표지, GpuSimulationNotAvailable 경고,
// 이벤트 쓰기는 UnsupportedTarget, CPU만인 시스템은 구역 없음, 형식 왕복, 손상 byte 거절.
// PU9g1 포트 GPU 함수(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.7절): 커브·curl noise 호출 kernel의
// include·호출·포트 칸 배치, 보간 생성의 쪽 0 칸, 포트 구역 왕복과 손상 byte 거절.
// PU10a2c(08.32-Pu10aSimulationStages.ko.md 8.32.9절): 단계 포트 칸(쪽 2)의 왕복과 쪽 3 거절, 단계
// 없는 kernel의 단계·묶음 구역.
namespace rocks::plume_compiler_test {

namespace {

constexpr StringView GpuCompileCorrupt =
    "Compiled Plume system data is corrupt in {Section}: {Cause}";
// GpuKernels 구역 안 byte 자리다(8.27.3절 — kernel 하나일 때).
constexpr usize GpuCompileEmitterOffset = 4;
constexpr usize GpuCompileFloatsOffset = 8;
constexpr usize GpuCompileFlagsOffset = 14;
constexpr usize GpuCompileSpawnSlotsOffset = 16;
constexpr usize GpuCompileSpawnCountOffset = 24;
constexpr usize GpuCompileSpawnFirstOffset = 28;
constexpr usize GpuCompileEntrySize = 4;
constexpr usize GpuCompileValueOffset = 2;
constexpr usize GpuCompileReservedOffset = 3;
// 단계 없는 kernel의 단계·묶음 구역 byte다(단계 수·구간 수·{수, 빈 글 길이, 처음, 끝} —
// 08.32.9.3절).
constexpr usize GpuCompileNoStagesSize = 24;
constexpr uint8 GpuCompileUnknownFlag = 1u << 4;
constexpr uint8 GpuCompileIdsFlag = 1u << 0;

// 시험이 따로 적은 엔진 상수 이름 → thread 값이다(8.27.1절 5항 표 — PlumeSelectGpuThreadValue와
// 견주는 독립 기대).
struct GpuCompileExpectedValue {
    StringView name;
    PlumeGpuThreadValue value;
};

constexpr GpuCompileExpectedValue GpuCompileExpectedValues[] = {
    {"Engine.ExecutionCount", PlumeGpuThreadValue::ExecutionCount},
    {"Emitter.SpawnInterval", PlumeGpuThreadValue::SpawnInterval},
    {"Emitter.InterpSpawnStartDt", PlumeGpuThreadValue::InterpStartDt},
    {"Emitter.SpawnGroup", PlumeGpuThreadValue::SpawnGroup},
    {"Engine.Emitter.TotalSpawnedParticles", PlumeGpuThreadValue::TotalSpawnedParticles}};

// 이미터 A(입자 생성이 다섯 값 중 셋·다른 이미터 B의 TotalSpawnedParticles·DeltaTime을 읽고, 입자
// 갱신이 ExecutionCount·SpawnGroup을 읽음)와 B(기본 사슬)의 시스템이다.
struct GpuCompileScene {
    explicit GpuCompileScene(ScriptEnv& envIn) noexcept
        : env(envIn), emitterA(envIn), emitterB(envIn),
          system(envIn, true, StringView(), {}, false, 2) {
        emitterA.WriteFloat(emitterA.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitterA.Pass(emitterA.emitterUpdate);
        SystemReads(emitterA, emitterA.particleSpawn,
                    {{"Engine.ExecutionCount", "int", "Particles.Count"},
                     {"Emitter.SpawnGroup", "int", "Particles.Group"},
                     {"Engine.Emitter.TotalSpawnedParticles", "int", "Particles.Total"},
                     {"Engine.B.TotalSpawnedParticles", "int", "Particles.Other"},
                     {"Engine.DeltaTime", "float", "Particles.Delta"}});
        SystemReads(emitterA, emitterA.particleUpdate,
                    {{"Engine.ExecutionCount", "int", "Particles.UpdateCount"},
                     {"Emitter.SpawnGroup", "int", "Particles.UpdateGroup"}});
        SystemDefaultChains(emitterB);
    }

    PlumeCompiledSystem Compile(PlumeSimTarget target, PlumeInterpolatedSpawnMode mode,
                                bool persistentIds) noexcept {
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                emitterB.Entry(1, SystemEmitterB)};
        emitters[0].simTarget = target;
        emitters[0].interpolatedSpawn = mode;
        emitters[0].persistentIds = persistentIds;
        PlumeCompiledSystem compiled = system.Compile(env, emitters);
        if (!compiled.succeeded) {
            PrintCompileMessages(compiled.messages);
        }

        return compiled;
    }

    ScriptEnv& env;
    SystemEmitterDoc emitterA;
    SystemEmitterDoc emitterB;
    SystemDoc system;
};

// uniform 근원의 엔진 상수 이름이다(엔진 근원이 아니면 빈 글).
StringView GpuCompileEngineName(const PlumeUniformSource& source) noexcept {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    if (source.kind != PlumeUniformSourceKind::Engine || source.index < 0 ||
        static_cast<usize>(source.index) >= constants.Size()) {
        return StringView();
    }

    return constants[static_cast<usize>(source.index)].name;
}

// table이 script uniform 표에서 독립 기대로 고른 칸과 같고 slot 오름차순인가(자기 이미터 own,
// 이전 값 아님, 칸 하나, 갱신 쪽은 ExecutionCount만).
bool GpuCompileTableIs(const PlumeCompiledScript& script, int32 own, bool spawn,
                       Span<const PlumeGpuThreadUniform> table) noexcept {
    usize matched = 0;
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        const PlumeUniformSource& source = script.uniformSources[index];
        const StringView name = GpuCompileEngineName(source);
        bool expected = false;
        PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
        for (const GpuCompileExpectedValue& item : GpuCompileExpectedValues) {
            if (item.name == name) {
                expected = true;
                value = item.value;
            }
        }

        expected = expected && source.emitter == own && !source.previous &&
                   script.uniforms[index].slotCount == 1 &&
                   (spawn || value == PlumeGpuThreadValue::ExecutionCount);
        bool found = false;
        for (const PlumeGpuThreadUniform& entry : table) {
            found = found || entry.slot == script.uniforms[index].firstSlot;
        }

        if (found != expected) {
            return false;
        }

        if (!expected) {
            continue;
        }

        for (const PlumeGpuThreadUniform& entry : table) {
            if (entry.slot == script.uniforms[index].firstSlot && entry.value != value) {
                return false;
            }
        }

        ++matched;
    }

    for (usize index = 1; index < table.Size(); ++index) {
        if (table[index - 1].slot >= table[index].slot) {
            return false;
        }
    }

    return matched == table.Size();
}

// table에 value 칸이 있는가.
bool GpuCompileHas(Span<const PlumeGpuThreadUniform> table, PlumeGpuThreadValue value) noexcept {
    for (const PlumeGpuThreadUniform& entry : table) {
        if (entry.value == value) {
            return true;
        }
    }

    return false;
}

// script에서 emitter 이미터의 TotalSpawnedParticles 엔진 근원 uniform 수다.
usize GpuCompileTotalReads(const PlumeCompiledScript& script, int32 emitter) noexcept {
    usize count = 0;
    for (const PlumeUniformSource& source : script.uniformSources) {
        count += source.emitter == emitter &&
                         GpuCompileEngineName(source) == "Engine.Emitter.TotalSpawnedParticles"
                     ? 1
                     : 0;
    }

    return count;
}

// 이미터 emitter의 kernel이 같은 IR·thread 표로 백엔드를 직접 부른 결과와 같고, 성분 수가 입자
// layout과 같은가.
bool GpuCompileSameAsBackend(const PlumeCompiledEmitter& emitter) noexcept {
    PlumeGpuKernelRequest request;
    request.spawn = &emitter.particleSpawn.ir;
    request.update = &emitter.particleUpdate.ir;
    request.spawnThreadUniforms = emitter.gpuSpawnThreads.View();
    request.updateThreadUniforms = emitter.gpuUpdateThreads.View();
    auto direct = CompilePlumeIrToHlsl(request);
    if (!direct) {
        return false;
    }

    const PlumeGpuKernelInfo& left = emitter.gpuKernel.info;
    const PlumeGpuKernelInfo& right = direct.Value().info;
    return emitter.gpuKernel.source.View() == direct.Value().source.View() &&
           left.floatComponents == right.floatComponents &&
           left.intComponents == right.intComponents &&
           left.halfComponents == right.halfComponents &&
           left.spawnUniformSlots == right.spawnUniformSlots &&
           left.updateUniformSlots == right.updateUniformSlots && left.usesIds == right.usesIds &&
           left.usesCompaction == right.usesCompaction && left.usesNoise == right.usesNoise &&
           left.usesRandom == right.usesRandom &&
           left.floatComponents == emitter.particleLayout.FloatComponentCount() &&
           left.intComponents == emitter.particleLayout.Int32ComponentCount() &&
           left.halfComponents == emitter.particleLayout.HalfComponentCount();
}

Array<uint8> GpuCompileWrite(const PlumeCompiledSystem& compiled) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
         "GPU compile test write failed");
    return bytes;
}

// valid의 GpuKernels 구역 byte다.
Array<uint8> GpuCompileSection(const Array<uint8>& valid) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "GPU compile test bytes did not frame");
    Array<uint8> section(TestAllocator());
    Need(static_cast<bool>(section.TryAppend(sections.Get(PlumeCompiledSection::GpuKernels))),
         "GPU compile test section copy failed");
    return section;
}

// valid의 GpuKernels 구역을 section으로 바꾼 형식 byte다(빈 배열이면 구역이 없다).
Array<uint8> GpuCompileRebuild(const Array<uint8>& valid, const Array<uint8>& section) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "GPU compile test bytes did not frame");
    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 kind = 1; kind <= PlumeCompiledSectionCount; ++kind) {
        const auto sectionKind = static_cast<PlumeCompiledSection>(kind);
        Span<const uint8> bytes = sections.Get(sectionKind);
        if (sectionKind == PlumeCompiledSection::GpuKernels) {
            bytes = section.View();
        }

        if (!bytes.IsEmpty()) {
            views[count++] = PlumeCompiledSectionView{sectionKind, bytes};
        }
    }

    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(
             WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views, count), bytes)),
         "GPU compile test bytes were not framed");
    return bytes;
}

// GpuKernels 구역을 section으로 바꾼 형식 byte가 cause로 거절되고 out이 그대로인가.
bool GpuCompileRejects(const Array<uint8>& valid, const Array<uint8>& section,
                       StringView cause) noexcept {
    const Array<uint8> bytes = GpuCompileRebuild(valid, section);
    PlumeCompiledSystemData data;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=GpuKernels;Cause=") && expected.TryAppend(cause) &&
             expected.TryAppend(";"),
         "GPU compile test text failed");
    return !read && read.Error() == ErrorCode::CorruptData && data.emitters.IsEmpty() &&
           logs.CountWith(LogLevel::Error, GpuCompileCorrupt, expected.View()) == 1;
}

Array<uint8> GpuCompileCopy(const Array<uint8>& bytes) noexcept {
    Array<uint8> copy(TestAllocator());
    Need(static_cast<bool>(copy.TryAppend(bytes.View())), "GPU compile test copy failed");
    return copy;
}

// section의 at 자리 u32를 value로 바꾼다.
void GpuCompilePutU32(Array<uint8>& section, usize at, uint32 value) noexcept {
    Need(at + 4 <= section.Size(), "GPU compile test offset is out of range");
    for (usize index = 0; index < 4; ++index) {
        section[at + index] = static_cast<uint8>(value >> (index * 8));
    }
}

uint32 GpuCompileGetU32(const Array<uint8>& section, usize at) noexcept {
    Need(at + 4 <= section.Size(), "GPU compile test offset is out of range");
    uint32 value = 0;
    for (usize index = 0; index < 4; ++index) {
        value |= static_cast<uint32>(section[at + index]) << (index * 8);
    }

    return value;
}

// 단계 포트 시험의 단계 id다.
constexpr uint64 GpuStagePortIdHigh = 0x51A7;
constexpr uint64 GpuStagePortIdLow = 0x9001;

// 포트 타입 번호다(엔진 포트는 이름으로 찾으면 등록된다).
PlumeTypeId GpuPortType(StringView name) noexcept {
    auto type = PlumeTypeRegistry::Find(name);
    Need(static_cast<bool>(type), "GPU port test type is missing");
    return type.Value();
}

// GPU 이미터 하나: 입자 생성은 색 커브 Tint → Particles.Color, 입자 갱신은 같은 Tint →
// Particles.Color 와 curl noise Noise → Particles.Velocity다(두 쪽이 같은 포트를 부름 — 쪽마다 칸).
struct GpuPortScene {
    explicit GpuPortScene(PortScriptEnv& envIn) noexcept
        : env(envIn), emitter(envIn), system(envIn, true, StringView(), {}, false, 1) {
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        const PlumeTypeId color = GpuPortType("ColorCurvePort");
        const PlumeTypeId curl = GpuPortType("CurlNoisePort");
        ScriptDoc& doc = emitter.doc;
        const Guid tint = PortInput(doc, "Tint", "ColorCurvePort");
        const Guid spawnSample = PortCall(doc, color, "SampleColorCurve");
        const Guid spawnSet = doc.MapSet({{"Particles.Color", "color"}});
        doc.Connect(tint, "Output", spawnSample, "ColorCurve");
        doc.Connect(emitter.map, "Output", spawnSet, "Source");
        doc.Connect(spawnSample, "Value", spawnSet, "Particles.Color");
        doc.Connect(spawnSet, "Dest", emitter.particleSpawn, "Source");

        const Guid noise = PortInput(doc, "Noise", "CurlNoisePort");
        const Guid updateSample = PortCall(doc, color, "SampleColorCurve");
        const Guid curlSample = PortCall(doc, curl, "SampleNoiseField");
        const Guid updateSet =
            doc.MapSet({{"Particles.Color", "color"}, {"Particles.Velocity", "vec3"}});
        doc.Connect(tint, "Output", updateSample, "ColorCurve");
        doc.Connect(noise, "Output", curlSample, "NoiseField");
        doc.Connect(emitter.map, "Output", updateSet, "Source");
        doc.Connect(updateSample, "Value", updateSet, "Particles.Color");
        doc.Connect(curlSample, "Value", updateSet, "Particles.Velocity");
        doc.Connect(updateSet, "Dest", emitter.particleUpdate, "Source");
    }

    PlumeCompiledSystem Compile(PlumeInterpolatedSpawnMode mode) noexcept {
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].simTarget = PlumeSimTarget::Gpu;
        emitters[0].interpolatedSpawn = mode;
        PlumeCompiledSystem compiled = system.Compile(env, emitters);
        if (!compiled.succeeded) {
            PrintCompileMessages(compiled.messages);
        }

        return compiled;
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
    SystemDoc system;
};

// 포트 칸 표가 규칙대로인가(8.28.2절 3항 — 독립 기대): (쪽, slot) 엄격 오름차순, base는 0부터
// 이어짐, words는 그 slot 포트 타입의 GPU 서술 word 수, 각 쪽 외부 함수가 부르는 slot과 그 쪽
// 칸이 같은 집합, 합이 portWords.
bool GpuPortTableIs(const PlumeCompiledEmitter& emitter) noexcept {
    const PlumeCompiledScript* const scripts[2] = {&emitter.particleSpawn, &emitter.particleUpdate};
    uint32 next = 0;
    for (usize index = 0; index < emitter.gpuPorts.Size(); ++index) {
        const PlumeGpuKernelPort& port = emitter.gpuPorts[index];
        if (port.side > 1 || port.slot >= scripts[port.side]->ports.Size() || port.base != next) {
            return false;
        }

        if (index > 0) {
            const PlumeGpuKernelPort& before = emitter.gpuPorts[index - 1];
            if (before.side > port.side || (before.side == port.side && before.slot >= port.slot)) {
                return false;
            }
        }

        const PlumePortClassDesc* desc =
            PlumePortRegistry::Find(scripts[port.side]->ports[port.slot].type);
        if (desc == nullptr || desc->gpu == nullptr || desc->gpu->words != port.words) {
            return false;
        }

        bool called = false;
        for (const PlumeCompiledExternal& external : scripts[port.side]->externals) {
            called = called || external.port == port.slot;
        }

        if (!called) {
            return false;
        }

        next += port.words;
    }

    for (uint8 side = 0; side < 2; ++side) {
        for (const PlumeCompiledExternal& external : scripts[side]->externals) {
            bool found = false;
            for (const PlumeGpuKernelPort& port : emitter.gpuPorts) {
                found = found || (port.side == side && port.slot == external.port);
            }

            if (!found) {
                return false;
            }
        }
    }

    return next == emitter.gpuKernel.info.portWords;
}

// side 쪽 칸 가운데 word 수가 words인 것의 수다.
usize GpuPortCount(const PlumeCompiledEmitter& emitter, uint8 side, uint16 words) noexcept {
    usize count = 0;
    for (const PlumeGpuKernelPort& port : emitter.gpuPorts) {
        count += port.side == side && port.words == words ? 1 : 0;
    }

    return count;
}

} // namespace

TEST(PlumeCompiler_SystemGpuKernelPorts) {
    // 커브·curl noise를 부르는 GPU 이미터(08.28.7절 시스템 컴파일 줄): kernel에 포트 include 둘
    // (byte 순)과 호출, 포트 칸은 생성 쪽 Tint(word 4), 갱신 쪽 Tint(4)·Noise(3) — 같은 포트를
    // 두 쪽이 부르면 두 칸, portWords 11, 메시지는 GpuSimulationNotAvailable 하나다.
    PortScriptEnv env;
    GpuPortScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile(PlumeInterpolatedSpawnMode::NoInterpolation);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.messages.Size() == 1);
    CHECK(compiled.messages[0].code == PlumeCompileMessageCode::GpuSimulationNotAvailable);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.hasGpuKernel);
    CHECK(GpuPortTableIs(emitter));
    CHECK(emitter.gpuPorts.Size() == 3);
    CHECK(emitter.gpuKernel.info.portWords == 11);
    CHECK(GpuPortCount(emitter, 0, 4) == 1);
    CHECK(GpuPortCount(emitter, 1, 4) == 1);
    CHECK(GpuPortCount(emitter, 1, 3) == 1);
    const StringView source = emitter.gpuKernel.source.View();
    CHECK(source.Contains("#define PLUME_USES_PORTS 1\n#define PLUME_PORT_WORDS 11\n"));
    CHECK(source.Contains("#include \"/Engine/Private/Plume/Ports/PlumeCurlNoisePort.rsh\"\n"
                          "#include \"/Engine/Private/Plume/Ports/PlumeCurvePort.rsh\"\n"));
    CHECK(source.Contains("    PlumeCurvePort_Sample4(0u, "));
    CHECK(source.Contains("    PlumeCurlNoisePort_SampleNoiseField("));

    // 같은 요청은 같은 byte다.
    const PlumeCompiledSystem again = scene.Compile(PlumeInterpolatedSpawnMode::NoInterpolation);
    REQUIRE(again.succeeded);
    CHECK(again.emitters[0].gpuKernel.source.View() == source);
}

TEST(PlumeCompiler_SystemGpuKernelRendererInfoPorts) {
    // 렌더러 정보 포트를 부르는 GPU 이미터(08.29-Pu9g2InfoPortsGpu.ko.md 8.29.4절): 생성 sprite
    // GetSubUVDetails(word 7), 갱신 mesh GetNumMeshes(word 5) — include 하나, portWords 12,
    // 메시지는 GpuSimulationNotAvailable 하나다(PU9g2 전에는 PortFunctionTargetUnsupported).
    PortScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDoc system(env, true, StringView(), {}, false, 1);
    emitterDoc.WriteFloat(emitterDoc.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitterDoc.Pass(emitterDoc.emitterUpdate);
    ScriptDoc& doc = emitterDoc.doc;
    const Guid sprite = PortInput(doc, "Sprite", "SpriteRendererInfoPort");
    const Guid details = PortCall(doc, GpuPortType("SpriteRendererInfoPort"), "GetSubUVDetails");
    const Guid spawnSet = doc.MapSet({{"Particles.SubImageSize", "vec2"}});
    doc.Connect(sprite, "Output", details, "SpriteRendererInfo");
    doc.Connect(emitterDoc.map, "Output", spawnSet, "Source");
    doc.Connect(details, "SubImageSize", spawnSet, "Particles.SubImageSize");
    doc.Connect(spawnSet, "Dest", emitterDoc.particleSpawn, "Source");
    const Guid mesh = PortInput(doc, "Mesh", "MeshRendererInfoPort");
    const Guid count = PortCall(doc, GpuPortType("MeshRendererInfoPort"), "GetNumMeshes");
    const Guid updateSet = doc.MapSet({{"Particles.MeshCount", "int"}});
    doc.Connect(mesh, "Output", count, "MeshRendererInfo");
    doc.Connect(emitterDoc.map, "Output", updateSet, "Source");
    doc.Connect(count, "OutNumMeshes", updateSet, "Particles.MeshCount");
    doc.Connect(updateSet, "Dest", emitterDoc.particleUpdate, "Source");
    PlumeSystemCompileEmitter emitters[] = {emitterDoc.Entry(0, SystemEmitterA)};
    emitters[0].simTarget = PlumeSimTarget::Gpu;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    if (!compiled.succeeded) {
        PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.messages.Size() == 1);
    CHECK(compiled.messages[0].code == PlumeCompileMessageCode::GpuSimulationNotAvailable);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.hasGpuKernel);
    CHECK(GpuPortTableIs(emitter));
    CHECK(emitter.gpuPorts.Size() == 2);
    CHECK(emitter.gpuKernel.info.portWords == 12);
    CHECK(GpuPortCount(emitter, 0, 7) == 1);
    CHECK(GpuPortCount(emitter, 1, 5) == 1);
    const StringView source = emitter.gpuKernel.source.View();
    CHECK(source.Contains("#define PLUME_USES_PORTS 1\n#define PLUME_PORT_WORDS 12\n"));
    CHECK(source.Contains(
        "#include \"/Engine/Private/Plume/Ports/PlumeRendererInfoPort.rsh\"\n\nvoid PlumeSpawn"));
    CHECK(source.Contains("    PlumeRendererInfoPort_GetSubUVDetails(0u, "));
    CHECK(source.Contains("    PlumeRendererInfoPort_GetNumMeshes(7u, "));
}

TEST(PlumeCompiler_SystemGpuKernelArrayPorts) {
    // 배열 포트 읽기를 부르는 GPU 이미터(08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.5절): 갱신에서
    // float 배열 LastIndex → Get — 같은 포트 slot이라 칸 하나(word 2), include 하나, 메시지는
    // GpuSimulationNotAvailable 하나다(PU9g3a 전에는 PortFunctionTargetUnsupported).
    PortScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDoc system(env, true, StringView(), {}, false, 1);
    emitterDoc.WriteFloat(emitterDoc.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitterDoc.Pass(emitterDoc.emitterUpdate);
    emitterDoc.Pass(emitterDoc.particleSpawn);
    ScriptDoc& doc = emitterDoc.doc;
    const PlumeTypeId arrayType = GpuPortType("FloatArrayPort");
    const Guid values = PortInput(doc, "Values", "FloatArrayPort");
    const Guid last = PortCall(doc, arrayType, "LastIndex");
    const Guid get = PortCall(doc, arrayType, "Get");
    const Guid updateSet = doc.MapSet({{"Particles.Value", "float"}});
    doc.Connect(values, "Output", last, "Array interface");
    doc.Connect(values, "Output", get, "Array interface");
    doc.Connect(last, "Index", get, "Index");
    doc.Connect(emitterDoc.map, "Output", updateSet, "Source");
    doc.Connect(get, "Value", updateSet, "Particles.Value");
    doc.Connect(updateSet, "Dest", emitterDoc.particleUpdate, "Source");
    PlumeSystemCompileEmitter emitters[] = {emitterDoc.Entry(0, SystemEmitterA)};
    emitters[0].simTarget = PlumeSimTarget::Gpu;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    if (!compiled.succeeded) {
        PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.messages.Size() == 1);
    CHECK(compiled.messages[0].code == PlumeCompileMessageCode::GpuSimulationNotAvailable);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.hasGpuKernel);
    CHECK(GpuPortTableIs(emitter));
    CHECK(emitter.gpuPorts.Size() == 1);
    CHECK(emitter.gpuKernel.info.portWords == 2);
    CHECK(GpuPortCount(emitter, 1, 2) == 1);
    const StringView source = emitter.gpuKernel.source.View();
    CHECK(source.Contains("#define PLUME_USES_PORTS 1\n#define PLUME_PORT_WORDS 2\n"));
    CHECK(source.Contains(
        "#include \"/Engine/Private/Plume/Ports/PlumeArrayPort.rsh\"\n\nvoid PlumeSpawn"));
    CHECK(source.Contains("    PlumeArrayPort_LastIndex(0u, "));
    CHECK(source.Contains("    PlumeArrayPort_Get1(0u, "));
}

TEST(PlumeCompiler_SystemGpuKernelStagePorts) {
    // 시뮬레이션 단계가 부르는 포트 GPU 함수(08.32.7절): 단계 n의 칸은 쪽 1 + n이고 단계 함수가 그
    // base로 부른다. 단계 thread 표는 단계 차례로 하나(thread 값 없음 — 빈 표)이고 단계 uniform
    // slot 수가 kernel에 있다. 컴파일은 성공하고(PU10a2c), 형식 왕복은 쪽 2 칸을 싣고 쪽 3은
    // 거절된다(단계 하나 — 08.32.9.4절).
    PortScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDoc system(env, true, StringView(), {}, false, 1);
    emitterDoc.WriteFloat(emitterDoc.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitterDoc.Pass(emitterDoc.emitterUpdate);
    emitterDoc.Pass(emitterDoc.particleSpawn);
    emitterDoc.Pass(emitterDoc.particleUpdate);
    ScriptDoc& doc = emitterDoc.doc;
    PlumeSimulationStage stage(env.allocator);
    stage.id = Guid{GpuStagePortIdHigh, GpuStagePortIdLow};
    stage.name = env.Intern("Sample");
    const Guid output = doc.Output(PlumeScriptRole::ParticleSimulationStage, stage.id);
    Guid front;
    StringView pin;
    emitterDoc.Front(output, front, pin);
    const PlumeTypeId arrayType = GpuPortType("FloatArrayPort");
    const Guid values = PortInput(doc, "Values", "FloatArrayPort");
    const Guid last = PortCall(doc, arrayType, "LastIndex");
    const Guid get = PortCall(doc, arrayType, "Get");
    const Guid stageSet = doc.MapSet({{"Particles.Value", "float"}});
    doc.Connect(values, "Output", last, "Array interface");
    doc.Connect(values, "Output", get, "Array interface");
    doc.Connect(last, "Index", get, "Index");
    doc.Connect(front, pin, stageSet, "Source");
    doc.Connect(get, "Value", stageSet, "Particles.Value");
    doc.Connect(stageSet, "Dest", output, "Source");
    PlumeSystemCompileSimStage entry;
    entry.stage = &stage;
    entry.output = output;
    PlumeSystemCompileEmitter emitters[] = {emitterDoc.Entry(0, SystemEmitterA)};
    emitters[0].simTarget = PlumeSimTarget::Gpu;
    emitters[0].simStages = Span<const PlumeSystemCompileSimStage>(&entry, 1);
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(compiled.succeeded);
    REQUIRE(compiled.messages.Size() == 1);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 1);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::UnsupportedFeature) == 0);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.hasGpuKernel);
    REQUIRE(emitter.gpuPorts.Size() == 1);
    CHECK(emitter.gpuPorts[0].side == 2);
    CHECK(emitter.gpuPorts[0].base == 0);
    CHECK(emitter.gpuPorts[0].words == 2);
    CHECK(emitter.gpuKernel.info.portWords == 2);
    REQUIRE(emitter.gpuStageThreads.Size() == 1);
    CHECK(emitter.gpuStageThreads[0].IsEmpty());
    REQUIRE(emitter.gpuKernel.stageUniformSlots.Size() == 1);
    REQUIRE(emitter.simStageScripts.Size() == 1);
    CHECK(emitter.gpuKernel.stageUniformSlots[0] ==
          emitter.simStageScripts[0].ir.Uniforms().Size());
    // 단계는 Value 하나만 쓰는 부분 쓰기다(행 자리는 그 float 성분).
    REQUIRE(emitter.simStageInfos.Size() == 1);
    CHECK(emitter.simStageInfos[0].partialParticleUpdate);
    const auto value = emitter.particleLayout.FindVariable("Particles.Value");
    REQUIRE(static_cast<bool>(value));
    const uint32 component = emitter.particleLayout.Variable(value.Value()).floatStart;
    StringBuilder<> store(TestAllocator());
    REQUIRE(static_cast<bool>(
        store.TryAppendFormat("PlumeStoreFloat({}u, i, row.values[{}]);", component, component)));
    const StringView source = emitter.gpuKernel.source.View();
    CHECK(source.Contains("#define PLUME_STAGE_COUNT 1\n"));
    CHECK(source.Contains("#if PLUME_SIMULATION_STAGE == 1\nvoid PlumeStage1("));
    CHECK(source.Contains("    PlumeArrayPort_LastIndex(0u, "));
    CHECK(source.Contains("    PlumeArrayPort_Get1(0u, "));
    CHECK(source.Contains(store.View()));
    // 형식 왕복: 쪽 2는 단계 스크립트 0의 칸이다.
    const Array<uint8> valid = GpuCompileWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(valid.View(), data)));
    const PlumeCompiledGpuKernelData& kernel = data.emitters[0].gpuKernel;
    REQUIRE(kernel.ports.Size() == 1);
    CHECK(kernel.ports[0].side == 2);
    CHECK(kernel.ports[0].slot == emitter.gpuPorts[0].slot);
    REQUIRE(kernel.stages.Size() == 1);
    CHECK(kernel.stages[0].name.View() == "Sample");
    CHECK(kernel.stages[0].uniformSlots == emitter.gpuKernel.stageUniformSlots[0]);
    // 쪽 3은 단계 스크립트 밖이다.
    const Array<uint8> base = GpuCompileSection(valid);
    const uint32 spawnCount = GpuCompileGetU32(base, GpuCompileSpawnCountOffset);
    const usize updateCountOffset = GpuCompileSpawnFirstOffset + spawnCount * GpuCompileEntrySize;
    const uint32 updateCount = GpuCompileGetU32(base, updateCountOffset);
    const usize portsOffset = updateCountOffset + 4 + updateCount * GpuCompileEntrySize;
    REQUIRE(GpuCompileGetU32(base, portsOffset + 4) == 1);
    Array<uint8> section = GpuCompileCopy(base);
    REQUIRE(section[portsOffset + 8] == 2);
    section[portsOffset + 8] = 3;
    CHECK(GpuCompileRejects(valid, section, "a GPU kernel port slot is out of range"));
}

TEST(PlumeCompiler_SystemGpuKernelEmitterPropertiesPort) {
    // 이미터 속성 포트를 부르는 GPU 이미터(08.31-Pu9g4EmitterPropertiesGpu.ko.md 8.31.7절):
    // 갱신에서 GetBounds — 칸 하나 word 15, include 하나, 메시지는 GpuSimulationNotAvailable
    // 하나다(PU9g4 전에는 PortFunctionTargetUnsupported).
    PortScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDoc system(env, true, StringView(), {}, false, 1);
    emitterDoc.WriteFloat(emitterDoc.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitterDoc.Pass(emitterDoc.emitterUpdate);
    emitterDoc.Pass(emitterDoc.particleSpawn);
    ScriptDoc& doc = emitterDoc.doc;
    const Guid properties = PortInput(doc, "Properties", "EmitterPropertiesPort");
    const Guid bounds = PortCall(doc, GpuPortType("EmitterPropertiesPort"), "GetBounds");
    const Guid updateSet = doc.MapSet({{"Particles.Extent", "vec3"}});
    doc.Connect(properties, "Output", bounds, "Emitter");
    doc.Connect(emitterDoc.map, "Output", updateSet, "Source");
    doc.Connect(bounds, "Local Max", updateSet, "Particles.Extent");
    doc.Connect(updateSet, "Dest", emitterDoc.particleUpdate, "Source");
    PlumeSystemCompileEmitter emitters[] = {emitterDoc.Entry(0, SystemEmitterA)};
    emitters[0].simTarget = PlumeSimTarget::Gpu;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    if (!compiled.succeeded) {
        PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.messages.Size() == 1);
    CHECK(compiled.messages[0].code == PlumeCompileMessageCode::GpuSimulationNotAvailable);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.hasGpuKernel);
    CHECK(GpuPortTableIs(emitter));
    CHECK(emitter.gpuPorts.Size() == 1);
    CHECK(emitter.gpuKernel.info.portWords == 15);
    CHECK(GpuPortCount(emitter, 1, 15) == 1);
    const StringView source = emitter.gpuKernel.source.View();
    CHECK(source.Contains("#define PLUME_USES_PORTS 1\n#define PLUME_PORT_WORDS 15\n"));
    CHECK(
        source.Contains("#include \"/Engine/Private/Plume/Ports/PlumeEmitterPropertiesPort.rsh\"\n"
                        "\nvoid PlumeSpawn"));
    CHECK(source.Contains("    PlumeEmitterPropertiesPort_GetBounds(0u, "));
}

TEST(PlumeCompiler_SystemGpuKernelPortsInterpolated) {
    // 보간 생성(8.28.2절 2항): 쪽 0은 이은 스크립트라 갱신 쪽 호출(curl noise)도 쪽 0 칸이다.
    PortScriptEnv env;
    GpuPortScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile(PlumeInterpolatedSpawnMode::Interpolation);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.hasGpuKernel);
    CHECK(GpuPortTableIs(emitter));
    CHECK(GpuPortCount(emitter, 0, 3) == 1);
    CHECK(GpuPortCount(emitter, 0, 4) >= 1);
    CHECK(GpuPortCount(emitter, 1, 3) == 1);
    CHECK(GpuPortCount(emitter, 1, 4) == 1);
}

TEST(PlumeCompiler_SystemGpuKernelPortFormat) {
    // 포트 구역 왕복과 손상 byte 거절(8.28.6절).
    PortScriptEnv env;
    GpuPortScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile(PlumeInterpolatedSpawnMode::NoInterpolation);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledEmitter& emitter = compiled.emitters[0];
    REQUIRE(emitter.gpuPorts.Size() == 3);
    const Array<uint8> valid = GpuCompileWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(valid.View(), data)));
    const PlumeCompiledGpuKernelData& kernel = data.emitters[0].gpuKernel;
    CHECK(kernel.portWords == 11);
    REQUIRE(kernel.ports.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        const PlumeGpuKernelPort& read = kernel.ports[index];
        const PlumeGpuKernelPort& written = emitter.gpuPorts[index];
        CHECK((read.side == written.side && read.slot == written.slot &&
               read.base == written.base && read.words == written.words));
    }

    const Array<uint8> base = GpuCompileSection(valid);
    const uint32 spawnCount = GpuCompileGetU32(base, GpuCompileSpawnCountOffset);
    const usize updateCountOffset = GpuCompileSpawnFirstOffset + spawnCount * GpuCompileEntrySize;
    const uint32 updateCount = GpuCompileGetU32(base, updateCountOffset);
    const usize portsOffset = updateCountOffset + 4 + updateCount * GpuCompileEntrySize;
    REQUIRE(GpuCompileGetU32(base, portsOffset) == 11);
    REQUIRE(GpuCompileGetU32(base, portsOffset + 4) == 3);
    // 칸 byte: side 0, 예약 1, slot 2, base 4, words 6, 예약 8(10 byte).
    constexpr usize Entry = 10;
    const usize first = portsOffset + 8;
    const usize second = first + Entry;

    struct PortEdit {
        usize at;
        uint8 value;
        StringView cause;
    };

    const PortEdit edits[] = {
        {first + 0, 2, "a GPU kernel port slot is out of range"},
        {first + 1, 1, "a reserved field is not zero"},
        {first + 8, 1, "a reserved field is not zero"},
        {first + 2, 0xFF, "a GPU kernel port slot is out of range"},
        {first + 6, 0, "a GPU kernel port word range is not valid"},
        {first + 6, PlumePortGpuMaxWords + 1, "a GPU kernel port word range is not valid"},
        {first + 4, 1, "a GPU kernel port word range is not valid"},
        {second + 0, 0, "GPU kernel ports are not in increasing order"},
        {portsOffset, 12, "GPU kernel port words do not match the port table"},
    };
    for (const PortEdit& edit : edits) {
        Array<uint8> section = GpuCompileCopy(base);
        section[edit.at] = edit.value;
        CHECK(GpuCompileRejects(valid, section, edit.cause));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        GpuCompilePutU32(section, portsOffset, PlumeGpuKernelMaxPortWords + 1);
        CHECK(GpuCompileRejects(valid, section, "GPU kernel port words exceed the limit"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        GpuCompilePutU32(section, portsOffset + 4, 100);
        CHECK(GpuCompileRejects(valid, section, "a GPU kernel port table is too long"));
    }

    {
        // 마지막 칸을 빼면(word 합도 맞춤) 그 쪽 스크립트가 부르는 포트가 빠진다.
        Array<uint8> section(TestAllocator());
        const usize last = first + 2 * Entry;
        const uint16 lastWords = static_cast<uint16>(base[last + 6] | (base[last + 7] << 8));
        REQUIRE(static_cast<bool>(section.TryAppend(base.View().Left(last))));
        REQUIRE(static_cast<bool>(section.TryAppend(base.View().RightChop(last + Entry))));
        GpuCompilePutU32(section, portsOffset, 11 - lastWords);
        GpuCompilePutU32(section, portsOffset + 4, 2);
        CHECK(GpuCompileRejects(valid, section, "a GPU kernel misses a port its script calls"));
    }
}

TEST(PlumeCompiler_SystemGpuKernelMatchesBackend) {
    // Gpu 이미터 A의 kernel은 같은 IR·표로 백엔드를 직접 부른 것과 같은 byte고, 성분 수는 입자
    // layout이다. 생성 표는 ExecutionCount·SpawnGroup·TotalSpawnedParticles(자기 이미터)만, 갱신
    // 표는 ExecutionCount만이다. B의 TotalSpawnedParticles·DeltaTime·갱신 SpawnGroup은 일반
    // uniform이다. 메시지는 GpuSimulationNotAvailable 경고 하나다(성공).
    ScriptEnv env;
    GpuCompileScene scene(env);
    const PlumeCompiledSystem compiled =
        scene.Compile(PlumeSimTarget::Gpu, PlumeInterpolatedSpawnMode::NoInterpolation, false);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.emitters.Size() == 2);
    CHECK(SystemOnly(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable, SystemEmitterA));
    CHECK(compiled.messages[0].severity == PlumeCompileSeverity::Warning);
    CHECK(compiled.messages[0].emitter == StageEmitterId(0));

    const PlumeCompiledEmitter& a = compiled.emitters[0];
    REQUIRE(a.hasGpuKernel);
    CHECK(GpuCompileSameAsBackend(a));
    CHECK(!a.gpuKernel.info.usesIds);
    CHECK(GpuCompileTableIs(a.particleSpawn, 0, true, a.gpuSpawnThreads.View()));
    CHECK(GpuCompileTableIs(a.particleUpdate, 0, false, a.gpuUpdateThreads.View()));
    CHECK(a.gpuSpawnThreads.Size() >= 3);
    CHECK(GpuCompileHas(a.gpuSpawnThreads.View(), PlumeGpuThreadValue::ExecutionCount));
    CHECK(GpuCompileHas(a.gpuSpawnThreads.View(), PlumeGpuThreadValue::SpawnGroup));
    CHECK(GpuCompileHas(a.gpuSpawnThreads.View(), PlumeGpuThreadValue::TotalSpawnedParticles));
    CHECK(!GpuCompileHas(a.gpuSpawnThreads.View(), PlumeGpuThreadValue::SpawnInterval));
    REQUIRE(a.gpuUpdateThreads.Size() == 1);
    CHECK(a.gpuUpdateThreads[0].value == PlumeGpuThreadValue::ExecutionCount);
    // B의 TotalSpawnedParticles는 A 생성 스크립트의 uniform이지만 표에 없다(GpuCompileTableIs가
    // 자기 이미터만 기대한다 — 읽기가 실제로 있는지 본다).
    CHECK(GpuCompileTotalReads(a.particleSpawn, 1) >= 1);
    CHECK(GpuCompileTotalReads(a.particleSpawn, 0) >= 1);

    const PlumeCompiledEmitter& b = compiled.emitters[1];
    CHECK(!b.hasGpuKernel);
    CHECK(b.gpuSpawnThreads.IsEmpty());
    CHECK(b.gpuUpdateThreads.IsEmpty());
    CHECK(b.gpuKernel.source.IsEmpty());
}

TEST(PlumeCompiler_SystemGpuKernelInterpolatedSpawn) {
    // 보간 생성 Gpu 이미터는 link한 생성 IR(ParticleSpawnInterpolated)로 kernel을 만들고, 표에
    // link 행 값 SpawnInterval·InterpStartDt가 든다. 영속 ID면 usesIds다.
    ScriptEnv env;
    GpuCompileScene scene(env);
    const PlumeCompiledSystem compiled =
        scene.Compile(PlumeSimTarget::Gpu, PlumeInterpolatedSpawnMode::Interpolation, true);
    REQUIRE(compiled.succeeded);
    CHECK(SystemOnly(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable, SystemEmitterA));
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(a.particleSpawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    REQUIRE(a.hasGpuKernel);
    CHECK(GpuCompileSameAsBackend(a));
    CHECK(a.gpuKernel.info.usesIds);
    CHECK(GpuCompileTableIs(a.particleSpawn, 0, true, a.gpuSpawnThreads.View()));
    CHECK(GpuCompileTableIs(a.particleUpdate, 0, false, a.gpuUpdateThreads.View()));
    CHECK(GpuCompileHas(a.gpuSpawnThreads.View(), PlumeGpuThreadValue::SpawnInterval));
    CHECK(GpuCompileHas(a.gpuSpawnThreads.View(), PlumeGpuThreadValue::InterpStartDt));
}

TEST(PlumeCompiler_SystemGpuKernelRejectsEventWrites) {
    // 입자 갱신이 이벤트를 쓰는 Gpu 이미터는 백엔드 Unsupported → UnsupportedTarget(subject 이미터
    // 이름) 하나이고 kernel·표가 없다. 같은 이미터의 Cpu 컴파일은 메시지가 없다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemEventChains(emitterA, "Hit", 1.0f);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem cpu = system.Compile(env, emitters);
    CHECK(cpu.succeeded);
    CHECK(cpu.messages.IsEmpty());

    emitters[0].simTarget = PlumeSimTarget::Gpu;
    const PlumeCompiledSystem gpu = system.Compile(env, emitters);
    CHECK(!gpu.succeeded);
    CHECK(SystemOnly(gpu, PlumeCompileMessageCode::UnsupportedTarget, SystemEmitterA));
    REQUIRE(gpu.emitters.Size() == 1);
    CHECK(!gpu.emitters[0].hasGpuKernel);
    CHECK(gpu.emitters[0].gpuSpawnThreads.IsEmpty());
    CHECK(gpu.emitters[0].gpuUpdateThreads.IsEmpty());
}

TEST(PlumeCompiler_SystemGpuKernelFormatRoundTrip) {
    // kernel은 GpuKernels 구역으로 왕복한다(원문·성분 수·slot 수·표지·표). CPU만인 시스템은 구역을
    // 쓰지 않고 읽은 이미터에 kernel이 없다.
    ScriptEnv env;
    GpuCompileScene scene(env);
    const PlumeCompiledSystem compiled =
        scene.Compile(PlumeSimTarget::Gpu, PlumeInterpolatedSpawnMode::NoInterpolation, true);
    REQUIRE(compiled.succeeded);
    const Array<uint8> bytes = GpuCompileWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 2);
    const PlumeCompiledEmitter& written = compiled.emitters[0];
    const PlumeCompiledEmitterData& read = data.emitters[0];
    REQUIRE(read.hasGpuKernel);
    const PlumeCompiledGpuKernelData& kernel = read.gpuKernel;
    CHECK(kernel.source.View() == written.gpuKernel.source.View());
    CHECK(kernel.floatComponents == written.gpuKernel.info.floatComponents);
    CHECK(kernel.intComponents == written.gpuKernel.info.intComponents);
    CHECK(kernel.halfComponents == written.gpuKernel.info.halfComponents);
    CHECK(kernel.spawnUniformSlots == written.gpuKernel.info.spawnUniformSlots);
    CHECK(kernel.updateUniformSlots == written.gpuKernel.info.updateUniformSlots);
    CHECK(kernel.spawnUniformSlots == read.particleSpawn.stats.uniformCount);
    CHECK(kernel.updateUniformSlots == read.particleUpdate.stats.uniformCount);
    CHECK(kernel.usesIds);
    CHECK(kernel.usesCompaction == written.gpuKernel.info.usesCompaction);
    CHECK(kernel.usesNoise == written.gpuKernel.info.usesNoise);
    CHECK(kernel.usesRandom == written.gpuKernel.info.usesRandom);
    REQUIRE(kernel.spawnThreadUniforms.Size() == written.gpuSpawnThreads.Size());
    for (usize index = 0; index < kernel.spawnThreadUniforms.Size(); ++index) {
        CHECK(kernel.spawnThreadUniforms[index].slot == written.gpuSpawnThreads[index].slot);
        CHECK(kernel.spawnThreadUniforms[index].value == written.gpuSpawnThreads[index].value);
    }

    REQUIRE(kernel.updateThreadUniforms.Size() == written.gpuUpdateThreads.Size());
    for (usize index = 0; index < kernel.updateThreadUniforms.Size(); ++index) {
        CHECK(kernel.updateThreadUniforms[index].slot == written.gpuUpdateThreads[index].slot);
        CHECK(kernel.updateThreadUniforms[index].value == written.gpuUpdateThreads[index].value);
    }

    CHECK(!data.emitters[1].hasGpuKernel);

    const PlumeCompiledSystem cpu =
        scene.Compile(PlumeSimTarget::Cpu, PlumeInterpolatedSpawnMode::NoInterpolation, true);
    REQUIRE(cpu.succeeded);
    CHECK(cpu.messages.IsEmpty());
    CHECK(!cpu.emitters[0].hasGpuKernel);
    const Array<uint8> cpuBytes = GpuCompileWrite(cpu);
    CHECK(GpuCompileSection(cpuBytes).IsEmpty());
    PlumeCompiledSystemData cpuData;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(cpuBytes.View(), cpuData)));
    CHECK(!cpuData.emitters[0].hasGpuKernel);
    CHECK(cpuData.emitters[0].gpuKernel.source.IsEmpty());
}

TEST(PlumeCompiler_SystemGpuKernelFormatRejects) {
    // GpuKernels 구역의 손상 byte는 CorruptData와 이유 로그이고 out은 그대로다(8.27.4절): 빈 구역,
    // 이미터 범위, 성분 수, slot 수, 모르는 표지·IDs 표지와 영속 ID 어긋남,
    // 표 길이·예약 byte·모르는 값·생성 표의 단계 값·순서·빠진 칸·다른 값, 빈 원문.
    ScriptEnv env;
    GpuCompileScene scene(env);
    const PlumeCompiledSystem compiled =
        scene.Compile(PlumeSimTarget::Gpu, PlumeInterpolatedSpawnMode::NoInterpolation, false);
    REQUIRE(compiled.succeeded);
    const Array<uint8> valid = GpuCompileWrite(compiled);
    const Array<uint8> base = GpuCompileSection(valid);
    REQUIRE(!base.IsEmpty());
    REQUIRE(GpuCompileGetU32(base, 0) == 1);
    const uint32 spawnCount = GpuCompileGetU32(base, GpuCompileSpawnCountOffset);
    REQUIRE(spawnCount >= 2);
    const usize updateCountOffset = GpuCompileSpawnFirstOffset + spawnCount * GpuCompileEntrySize;
    REQUIRE(GpuCompileGetU32(base, updateCountOffset) == 1);
    // 포트 구역(판 13 — 08.28.6절): 포트가 없으면 portWords 0·칸 수 0.
    const usize portsOffset = updateCountOffset + 4 + GpuCompileEntrySize;
    REQUIRE(portsOffset + 8 <= base.Size());
    REQUIRE(GpuCompileGetU32(base, portsOffset) == 0);
    REQUIRE(GpuCompileGetU32(base, portsOffset + 4) == 0);
    // 단계 구역(판 14 — 08.32.9.3절): 단계가 없으면 단계 수 0, 묶음 구간 하나 {1, 빈 글, 0, 0}.
    const usize stagesOffset = portsOffset + 8;
    REQUIRE(stagesOffset + GpuCompileNoStagesSize <= base.Size());
    REQUIRE(GpuCompileGetU32(base, stagesOffset) == 0);
    REQUIRE(GpuCompileGetU32(base, stagesOffset + 4) == 1);
    REQUIRE(GpuCompileGetU32(base, stagesOffset + 8) == 1);
    REQUIRE(GpuCompileGetU32(base, stagesOffset + 12) == 0);
    REQUIRE(GpuCompileGetU32(base, stagesOffset + 16) == 0);
    REQUIRE(GpuCompileGetU32(base, stagesOffset + 20) == 0);
    const usize textOffset = stagesOffset + GpuCompileNoStagesSize;
    REQUIRE(textOffset + 4 <= base.Size());

    {
        Array<uint8> section(TestAllocator());
        REQUIRE(static_cast<bool>(section.TryResize(4)));
        GpuCompilePutU32(section, 0, 0);
        CHECK(GpuCompileRejects(valid, section, "an empty section is present"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        GpuCompilePutU32(section, GpuCompileEmitterOffset, 2);
        CHECK(GpuCompileRejects(valid, section, "a GPU kernel emitter is out of order"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        section[GpuCompileFloatsOffset] = static_cast<uint8>(section[GpuCompileFloatsOffset] + 1);
        CHECK(GpuCompileRejects(valid, section,
                                "GPU kernel components do not match the particle layout"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        GpuCompilePutU32(section, GpuCompileSpawnSlotsOffset,
                         GpuCompileGetU32(base, GpuCompileSpawnSlotsOffset) + 1);
        CHECK(
            GpuCompileRejects(valid, section, "GPU kernel uniform slots do not match the scripts"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        section[GpuCompileFlagsOffset] |= GpuCompileUnknownFlag;
        CHECK(GpuCompileRejects(valid, section, "GPU kernel flags are not valid"));
    }

    {
        // 영속 ID가 꺼진 이미터에 IDs 표지.
        Array<uint8> section = GpuCompileCopy(base);
        section[GpuCompileFlagsOffset] |= GpuCompileIdsFlag;
        CHECK(GpuCompileRejects(valid, section, "GPU kernel flags are not valid"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        GpuCompilePutU32(section, GpuCompileSpawnCountOffset,
                         static_cast<uint32>(PlumeGpuThreadTableMaxEntries) + 1);
        CHECK(GpuCompileRejects(valid, section, "a GPU thread uniform table is too long"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        section[GpuCompileSpawnFirstOffset + GpuCompileReservedOffset] = 1;
        CHECK(GpuCompileRejects(valid, section, "a reserved field is not zero"));
    }

    {
        Array<uint8> section = GpuCompileCopy(base);
        section[GpuCompileSpawnFirstOffset + GpuCompileValueOffset] = PlumeGpuThreadValueCount;
        CHECK(GpuCompileRejects(valid, section, "a GPU thread uniform value is unknown"));
    }

    {
        // 생성 표의 단계 반복 정보 값(5 — 08.32.7절): 생성 규칙은 고르지 않는 값이라 원래 칸이
        // 빠진다.
        Array<uint8> section = GpuCompileCopy(base);
        section[GpuCompileSpawnFirstOffset + GpuCompileValueOffset] =
            static_cast<uint8>(PlumeGpuThreadValue::StageIteration);
        CHECK(
            GpuCompileRejects(valid, section, "a GPU thread uniform table misses a thread value"));
    }

    {
        // 첫 두 칸을 맞바꾼다.
        Array<uint8> section = GpuCompileCopy(base);
        for (usize index = 0; index < GpuCompileEntrySize; ++index) {
            const usize first = GpuCompileSpawnFirstOffset + index;
            const uint8 moved = section[first];
            section[first] = section[first + GpuCompileEntrySize];
            section[first + GpuCompileEntrySize] = moved;
        }

        CHECK(GpuCompileRejects(valid, section,
                                "GPU thread uniform slots are not in increasing order"));
    }

    {
        // 첫 칸을 뺀다(수 − 1, 칸 byte 지움).
        Array<uint8> section(TestAllocator());
        REQUIRE(static_cast<bool>(section.TryAppend(base.View().Left(GpuCompileSpawnFirstOffset))));
        REQUIRE(static_cast<bool>(section.TryAppend(
            base.View().RightChop(GpuCompileSpawnFirstOffset + GpuCompileEntrySize))));
        GpuCompilePutU32(section, GpuCompileSpawnCountOffset, spawnCount - 1);
        CHECK(
            GpuCompileRejects(valid, section, "a GPU thread uniform table misses a thread value"));
    }

    {
        // 갱신 표 칸 값을 SpawnGroup으로 바꾼다(갱신 쪽은 ExecutionCount만 고른다).
        Array<uint8> section = GpuCompileCopy(base);
        section[updateCountOffset + 4 + GpuCompileValueOffset] =
            static_cast<uint8>(PlumeGpuThreadValue::SpawnGroup);
        CHECK(
            GpuCompileRejects(valid, section, "a GPU thread uniform table misses a thread value"));
    }

    {
        // 원문을 빈 글로 바꾼다.
        Array<uint8> section(TestAllocator());
        REQUIRE(static_cast<bool>(section.TryAppend(base.View().Left(textOffset + 4))));
        GpuCompilePutU32(section, textOffset, 0);
        CHECK(GpuCompileRejects(valid, section, "a GPU kernel source is empty"));
    }

    // 손대지 않은 구역은 읽힌다(바꿔 쓰기 틀 자체의 확인).
    PlumeCompiledSystemData data;
    const Array<uint8> same = GpuCompileRebuild(valid, base);
    CHECK(static_cast<bool>(ReadPlumeCompiledSystemData(same.View(), data)));
}

} // namespace rocks::plume_compiler_test
