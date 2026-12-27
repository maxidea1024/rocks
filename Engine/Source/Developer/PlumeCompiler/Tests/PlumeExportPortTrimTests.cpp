#include "../Private/PlumeSystemCompileKeyBytes.h"

#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeScriptExecutionMode.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeSystemCompileEventHandler.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>
#include <TestSupport/Test.h>

// PU8f4 다듬기 시험이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.6절):
// 이미터 입자 스크립트가 자기 속성을 통째로 읽는 포트(ReadsOwnerEmitterAttributes — Export)를
// 부르면 다듬기를 건너뛰고(UE bIgnoreParticleReadsForAttributeTrim 꺼짐), 무시를 켜거나 다듬기를
// 끄면 평소대로다. 부르는 단계는 이미터 그래프 어디든(이미터 갱신·입자 생성·갱신·이벤트 처리기)
// 같고, 부르지 않는 다른 이미터는 그대로 다듬는다. 컴파일 key의 포트 class 기록에 classFlags가
// 든다.
namespace plume_export_port_trim_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;

namespace {

constexpr StringView TrimExportType = "ExportPort";
constexpr StringView TrimExportMember = "Export interface";
constexpr StringView TrimUserExport = "User.EX";
// 읽는 곳 없는 생성 속성이다(다듬기가 지운다).
constexpr StringView TrimUnread = "Particles.Age";
constexpr int32 TrimPinTrue = -1;
constexpr float TrimZero = 0.0f;
constexpr StringView TrimEvent = "Hit";
constexpr StringView TrimEventWrite = "Particles.Z";
constexpr float TrimEventWriteValue = 2.0f;
constexpr float TrimEventPayload = 3.0f;
constexpr uint64 TrimHandlerHigh = 0x504c554d45545248ull;
constexpr uint64 TrimHandlerLow = 1;
// 처리기 원천 이미터 B의 slot이다(A는 0).
constexpr uint64 TrimSourceSlot = 1;
// 이미터 둘(A·B) 요청의 EmitterRef slot 수다.
constexpr usize TrimTwoEmitters = 2;
// key Text 칸 길이 머리 byte 수다(u32 LE).
constexpr usize TrimKeyLengthBytes = 4;

// Export 호출을 두는 곳이다(None = 부르지 않음).
enum class TrimStage : uint8 {
    None,
    EmitterUpdate,
    ParticleSpawn,
    ParticleUpdate,
    EventHandler
};

PlumeTypeId TrimExportTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(TrimExportType);
    Need(static_cast<bool>(found), "ExportPort is not registered");
    return found.Value();
}

// source(맵 노드·핀) → get{User.EX} → ExportParticleData → output이다.
void TrimExport(SystemEmitterDoc& emitter, Guid source, StringView pin, Guid output) noexcept {
    ScriptDoc& doc = emitter.doc;
    const Guid get = doc.MapGet({{TrimUserExport, TrimExportType}});
    doc.Connect(emitter.map, "Output", get, "Source");
    const Guid call = PortCall(doc, TrimExportTypeId(), "ExportParticleData");
    doc.Connect(get, TrimUserExport, call, TrimExportMember);
    doc.Connect(source, pin, call, "Source");
    doc.SetValue(call, "Store Data", IntBytes({TrimPinTrue}));
    doc.SetValue(call, "Position", FloatBytes({TrimZero, TrimZero, TrimZero}));
    doc.SetValue(call, "Size", FloatBytes({TrimZero}));
    doc.SetValue(call, "Velocity", FloatBytes({TrimZero, TrimZero, TrimZero}));
    doc.Connect(call, "Dest", output, "Source");
}

// 이미터 A다: 이미터 생성 Rate, 입자 생성 Age(읽는 곳 없음)를 쓰고, stage에 Export를 부른다.
// EventHandler면 B의 Hit 이벤트를 읽는 처리기(ReadEvent → Export)를 둔다.
struct TrimEmitter {
    TrimEmitter(PortScriptEnv& env, TrimStage stage) noexcept : emitter(env) {
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        if (stage == TrimStage::EmitterUpdate) {
            TrimExport(emitter, emitter.map, "Output", emitter.emitterUpdate);
        } else {
            emitter.Pass(emitter.emitterUpdate);
        }

        if (stage == TrimStage::ParticleSpawn) {
            // map → set{Age} → Export → 입자 생성 출력이다.
            const Guid age = emitter.doc.MapSet({{TrimUnread, "float"}});
            emitter.doc.SetValue(age, TrimUnread, FloatBytes({SystemSpawnAge}));
            emitter.doc.Connect(emitter.map, "Output", age, "Source");
            TrimExport(emitter, age, "Dest", emitter.particleSpawn);
        } else {
            emitter.WriteFloat(emitter.particleSpawn, TrimUnread, SystemSpawnAge);
        }

        if (stage == TrimStage::ParticleUpdate) {
            TrimExport(emitter, emitter.map, "Output", emitter.particleUpdate);
        } else {
            emitter.Pass(emitter.particleUpdate);
        }

        if (stage != TrimStage::EventHandler) {
            return;
        }

        ScriptDoc& doc = emitter.doc;
        const Guid id{TrimHandlerHigh, TrimHandlerLow};
        const Guid output = doc.Output(PlumeScriptRole::ParticleEvent, id);
        const Guid read = doc.Event(PlumeNodeKind::ReadEvent, TrimEvent, {{"Value", "float"}});
        doc.Connect(emitter.map, "Output", read, "Source");
        TrimExport(emitter, read, "Dest", output);
        handlers[0].id = id;
        handlers[0].output = output;
        handlers[0].mode = PlumeScriptExecutionMode::EveryParticle;
        handlers[0].sourceEmitterId = StageEmitterId(TrimSourceSlot);
        handlers[0].sourceEventName = env.Intern(TrimEvent);
        handled = true;
    }

    PlumeSystemCompileEmitter Entry() noexcept {
        PlumeSystemCompileEmitter entry = emitter.Entry(0, SystemEmitterA);
        if (handled) {
            entry.eventHandlers = Span<const PlumeSystemCompileEventHandler>(handlers);
        }

        return entry;
    }

    SystemEmitterDoc emitter;
    PlumeSystemCompileEventHandler handlers[1];
    bool handled = false;
};

// 이미터 B다: 입자 생성 Age(읽는 곳 없음), 입자 갱신이 Particles.Z와 Hit 이벤트를 쓴다(이벤트를
// 쓰는 이미터는 스스로 다듬지 않는다 — 06.12.11절). withEvent가 거짓이면 이벤트 없이 Age만 쓴다.
struct TrimOther {
    TrimOther(PortScriptEnv& env, bool withEvent) noexcept : emitter(env) {
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        emitter.WriteFloat(emitter.particleSpawn, TrimUnread, SystemSpawnAge);
        if (withEvent) {
            emitter.WriteEventChain(emitter.particleUpdate, TrimEventWrite, TrimEventWriteValue,
                                    TrimEvent, TrimEventPayload);
        } else {
            emitter.Pass(emitter.particleUpdate);
        }
    }

    SystemEmitterDoc emitter;
};

bool TrimKept(const PlumeCompiledSystem& compiled, usize slot) noexcept {
    return static_cast<bool>(compiled.emitters[slot].particleLayout.FindVariable(TrimUnread));
}

void TrimPushU32(Array<uint8>& bytes, uint32 value) noexcept {
    for (usize index = 0; index < TrimKeyLengthBytes; ++index) {
        Need(static_cast<bool>(bytes.TryPushBack(static_cast<uint8>(value >> (index * 8)))),
             "trim key needle failed");
    }
}

void TrimPushText(Array<uint8>& bytes, StringView text) noexcept {
    TrimPushU32(bytes, static_cast<uint32>(text.ByteCount()));
    for (usize index = 0; index < text.ByteCount(); ++index) {
        Need(static_cast<bool>(bytes.TryPushBack(static_cast<uint8>(text.Data()[index]))),
             "trim key needle failed");
    }
}

// 키 byte에 needle이 있는가.
bool TrimKeyHolds(const Array<uint8>& bytes, const Array<uint8>& needle) noexcept {
    const usize size = needle.Size();
    for (usize start = 0; start + size <= bytes.Size(); ++start) {
        bool same = true;
        for (usize index = 0; same && index < size; ++index) {
            same = bytes[start + index] == needle[index];
        }

        if (same) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(PlumeExportPort_TrimBlocked) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    const PlumeUserParameterDecl users[] = {{env.Intern(TrimUserExport), TrimExportTypeId()}};
    for (const bool withExport : {false, true}) {
        for (const bool trim : {false, true}) {
            for (const bool ignore : {false, true}) {
                TrimEmitter emitter(env, withExport ? TrimStage::ParticleUpdate : TrimStage::None);
                const PlumeSystemCompileEmitter emitters[] = {emitter.Entry()};
                SystemDoc system(env);
                system.trim = trim;
                system.ignoreParticleReads = ignore;
                system.userParameters = users;
                const PlumeCompiledSystem compiled = system.Compile(env, emitters);
                REQUIRE(compiled.succeeded);
                CHECK(compiled.messages.IsEmpty());
                // 다듬기를 켜고, Export가 있고 무시가 꺼졌을 때만 다듬기를 건너뛴다.
                const bool trimmed = trim && !(withExport && !ignore);
                CHECK(TrimKept(compiled, 0) == !trimmed);
            }
        }
    }
}

TEST(PlumeExportPort_TrimStages) {
    // 이미터 그래프 어느 단계에서 불러도 같다(UE GraphSource->CollectDataInterfaces). 처리기
    // 단계는 B의 Hit을 읽는다(B는 이벤트를 써서 스스로 다듬지 않는다 — 기준 A만 본다).
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    const PlumeUserParameterDecl users[] = {{env.Intern(TrimUserExport), TrimExportTypeId()}};
    for (const TrimStage stage : {TrimStage::EmitterUpdate, TrimStage::ParticleSpawn,
                                  TrimStage::ParticleUpdate, TrimStage::EventHandler}) {
        for (const bool ignore : {false, true}) {
            TrimEmitter emitter(env, stage);
            TrimOther other(env, true);
            const PlumeSystemCompileEmitter emitters[] = {
                emitter.Entry(), other.emitter.Entry(TrimSourceSlot, SystemEmitterB)};
            SystemDoc system(env, true, StringView(), {}, false, TrimTwoEmitters);
            system.trim = true;
            system.ignoreParticleReads = ignore;
            system.userParameters = users;
            const PlumeCompiledSystem compiled = system.Compile(env, emitters);
            REQUIRE(compiled.succeeded);
            CHECK(compiled.messages.IsEmpty());
            CHECK(TrimKept(compiled, 0) == !ignore);
            CHECK(TrimKept(compiled, TrimSourceSlot));
        }
    }

    // 기준: Export 없이 B를 읽는 처리기만 있으면 A는 다듬는다.
    TrimEmitter plain(env, TrimStage::None);
    TrimOther other(env, true);
    const PlumeSystemCompileEmitter emitters[] = {
        plain.Entry(), other.emitter.Entry(TrimSourceSlot, SystemEmitterB)};
    SystemDoc system(env, true, StringView(), {}, false, TrimTwoEmitters);
    system.trim = true;
    system.userParameters = users;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(!TrimKept(compiled, 0));
}

TEST(PlumeExportPort_TrimOtherEmitter) {
    // Export는 부른 이미터만 막는다(UE HasInternalAttributeReads(Owner, Provider) = Owner ==
    // Provider). 부르지 않는 B는 그대로 다듬는다.
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    const PlumeUserParameterDecl users[] = {{env.Intern(TrimUserExport), TrimExportTypeId()}};
    TrimEmitter emitter(env, TrimStage::ParticleUpdate);
    TrimOther other(env, false);
    const PlumeSystemCompileEmitter emitters[] = {
        emitter.Entry(), other.emitter.Entry(TrimSourceSlot, SystemEmitterB)};
    SystemDoc system(env, true, StringView(), {}, false, TrimTwoEmitters);
    system.trim = true;
    system.userParameters = users;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(TrimKept(compiled, 0));
    CHECK(!TrimKept(compiled, TrimSourceSlot));
}

TEST(PlumeExportPort_TrimKeyClassFlags) {
    // 포트 class 기록은 이름·멤버 핀·targets·classFlags·함수 수 차례다(09.8.9절). classFlags가
    // 빠지면 targets 뒤가 함수 수(2)라 needle이 맞지 않는다.
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    const PlumePortClassDesc* described = PlumePortRegistry::Find(TrimExportTypeId());
    REQUIRE(described != nullptr);
    CHECK(described->classFlags == PlumePortClassFlags::ReadsOwnerEmitterAttributes);
    REQUIRE(static_cast<uint32>(described->classFlags) != described->functions.Size());

    const PlumeUserParameterDecl users[] = {{env.Intern(TrimUserExport), TrimExportTypeId()}};
    TrimEmitter emitter(env, TrimStage::ParticleUpdate);
    const PlumeSystemCompileEmitter emitters[] = {emitter.Entry()};
    SystemDoc system(env);
    system.trim = true;
    system.userParameters = users;
    Array<uint8> key(TestAllocator());
    REQUIRE(static_cast<bool>(plume_compiler_detail::WritePlumeSystemCompileKeyBytes(
        system.Request(env, emitters), key)));

    Array<uint8> needle(TestAllocator());
    TrimPushText(needle, TrimExportType);
    TrimPushText(needle, described->memberPinName);
    TrimPushU32(needle, static_cast<uint32>(described->targets));
    TrimPushU32(needle, static_cast<uint32>(described->classFlags));
    TrimPushU32(needle, static_cast<uint32>(described->functions.Size()));
    CHECK(TrimKeyHolds(key, needle));
}

} // namespace plume_export_port_trim_tests_file
