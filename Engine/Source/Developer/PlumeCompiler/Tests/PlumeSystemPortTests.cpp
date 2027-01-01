#include "../Private/PlumeSystemCompileKeyBytes.h"

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeScriptExecutionMode.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeSystemCompileEventHandler.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <TestSupport/Test.h>

// PU8b2 시스템 포트 합성·결과 형식 시험이다(9.8.8·9.8.9·9.8.11절 —
// Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md): owner 다시 쓰기(Request → System·
// Emitter slot, StageEmitter → Emitter, Script·Parameter 그대로), 비활성 이미터를 건너뛴 형식
// 스크립트 차례와 slot ≠ 0·처리기 스크립트, PortBindings 쓰기 → 읽기 왕복, 같은 입력 같은 byte,
// 포트 없는 시스템은 구역 없음, 보간 생성 link 뒤 다시 쓰기, User 포트 대조(이름은 Name 규칙),
// 이름이 "None"인 포트 Input, 컴파일 키의 포트 class 테이블과 해석기가 푼 스크립트 판.
namespace rocks::plume_system_port_test {

using namespace plume_compiler_test;

namespace {

constexpr StringView PortSystemType = "PlumeFixturePort";
// 노출 판을 바꾼 해석기의 판 하위 값이다(ScriptLibrary가 등록 때 주는 판과 겹치지 않는다).
constexpr uint64 PortSystemOtherVersionLow = 99;
// 이미터 B 처리기 스크립트 id다.
constexpr uint64 PortSystemHandlerHigh = 0x9087;
constexpr uint64 PortSystemHandlerLow = 1;
// B의 입자 갱신이 쓰는 값과 Hit 이벤트 값이다.
constexpr float PortSystemWriteValue = 1.0f;
constexpr float PortSystemEventValue = 2.0f;
constexpr StringView PortSystemEmitterC = "C";
// 슬롯 시험의 이미터 수(A·C·B)다.
constexpr usize PortSystemSlotCount = 3;
// 키 Text는 u32 LE 길이 뒤에 글 byte다(CompileKeyWriter::Text).
constexpr usize PortKeyLengthBytes = 4;

// from(pin) → set{name: float = Scale(port)} → output이다.
void PortScaleChain(ScriptDoc& doc, PlumeTypeId portType, Guid from, StringView pin, Guid port,
                    StringView name, Guid output) noexcept {
    const Guid scale = PortCall(doc, portType, "Scale");
    const Guid set = doc.MapSet({{name, "float"}});
    doc.Connect(port, "Output", scale, "Fixture");
    doc.Connect(from, pin, set, "Source");
    doc.Connect(scale, "result", set, name);
    doc.Connect(set, "Dest", output, "Source");
}

// 포트를 모든 틀에서 쓰는 시스템이다.
// - 이미터 A 갱신(시스템 갱신에 펼친 이미터 틀): 포트 Input EPort → Scale → Emitter.E.
// - 이미터 A 입자 생성: 함수 Fn 호출(피호출의 노출 안 된 포트 Input Hidden → Scale) → Particles.Y.
// - 이미터 A 입자 갱신: 포트 Input Port → Scale → Particles.X.
// - 시스템 갱신: User.Fx 포트 읽기 → System.Fx 쓰기(mapWrites)와 Scale → System.S, 시스템 틀
//   포트 Input SPort → Scale → System.T.
// emitterCount는 시스템 문서가 EmitterRef를 둘 slot 수다(A는 slot 0).
struct PortSystemScene {
    explicit PortSystemScene(PortScriptEnv& environment, usize emitterCount = 1) noexcept
        : env(environment), callee(environment), emitter(environment),
          system(environment, true, StringView(), {}, true, emitterCount) {
        const PlumeTypeId port = env.ports.port;
        const Guid hidden = PortInput(callee, "Hidden", PortSystemType, false);
        const Guid calleeScale = PortCall(callee, port, "Scale");
        const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Out", "float"}});
        callee.Connect(hidden, "Output", calleeScale, "Fixture");
        callee.Connect(calleeScale, "result", out, "Out");
        scripts.Add(CallScriptId(1), callee);
        system.scripts = &scripts;

        ScriptDoc& doc = emitter.doc;
        emitter.Pass(emitter.emitterSpawn);
        PortScaleChain(doc, port, emitter.map, "Output", PortInput(doc, "EPort"), "Emitter.E",
                       emitter.emitterUpdate);
        const Guid call = CallNode(doc, "Fn", CallScriptId(1), {}, {{"Out", "float"}});
        const Guid spawnSet = doc.MapSet({{"Particles.Y", "float"}});
        doc.Connect(emitter.map, "Output", spawnSet, "Source");
        doc.Connect(call, "Out", spawnSet, "Particles.Y");
        doc.Connect(spawnSet, "Dest", emitter.particleSpawn, "Source");
        PortScaleChain(doc, port, emitter.map, "Output", PortInput(doc, "Port"), "Particles.X",
                       emitter.particleUpdate);

        ScriptDoc& stage = system.doc;
        const Guid get = stage.MapGet({{"User.Fx", PortSystemType}});
        const Guid keep = stage.MapSet({{"System.Fx", PortSystemType}});
        const Guid scale = PortCall(stage, port, "Scale");
        const Guid set = stage.MapSet({{"System.S", "float"}});
        stage.Connect(system.updateMap, "Output", get, "Source");
        stage.Connect(system.updateMap, "Output", keep, "Source");
        stage.Connect(get, "User.Fx", keep, "System.Fx");
        stage.Connect(get, "User.Fx", scale, "Fixture");
        stage.Connect(keep, "Dest", set, "Source");
        stage.Connect(scale, "result", set, "System.S");
        const Guid stagePort = PortInput(stage, "SPort");
        const Guid stageScale = PortCall(stage, port, "Scale");
        const Guid stageSet = stage.MapSet({{"System.T", "float"}});
        stage.Connect(stagePort, "Output", stageScale, "Fixture");
        stage.Connect(set, "Dest", stageSet, "Source");
        stage.Connect(stageScale, "result", stageSet, "System.T");
        system.CloseUpdate(stageSet, "Dest");
        users[0] = {env.Intern("User.Fx"), port};
    }

    PlumeCompiledSystem Compile(
        Span<const PlumeUserParameterDecl> declared,
        PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::NoInterpolation) noexcept {
        system.userParameters = declared;
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].interpolatedSpawn = mode;
        return system.Compile(env, emitters);
    }

    PlumeCompiledSystem Compile() noexcept {
        return Compile(Span<const PlumeUserParameterDecl>(users));
    }

    PortScriptEnv& env;
    ScriptDoc callee;
    ScriptLibrary scripts;
    SystemEmitterDoc emitter;
    SystemDoc system;
    PlumeUserParameterDecl users[1];
};

// 포트를 처리기에서 쓰는 이미터 B다: 입자 갱신이 Particles.Z와 Hit{Value}를 쓰고, 자기 이미터
// 처리기가 ReadEvent(Hit) 뒤 포트 Input HPort → Scale → Particles.Mass를 쓴다.
struct PortHandlerEmitter {
    explicit PortHandlerEmitter(PortScriptEnv& env) noexcept : emitter(env) {
        ScriptDoc& doc = emitter.doc;
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.WriteEventChain(emitter.particleUpdate, "Particles.Z", PortSystemWriteValue, "Hit",
                                PortSystemEventValue);
        const Guid id{PortSystemHandlerHigh, PortSystemHandlerLow};
        const Guid output = doc.Output(PlumeScriptRole::ParticleEvent, id);
        const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        doc.Connect(emitter.map, "Output", read, "Source");
        PortScaleChain(doc, env.ports.port, read, "Dest", PortInput(doc, "HPort"), "Particles.Mass",
                       output);
        handlers[0].id = id;
        handlers[0].output = output;
        handlers[0].mode = PlumeScriptExecutionMode::EveryParticle;
        handlers[0].sourceEventName = env.Intern("Hit");
    }

    PlumeSystemCompileEmitter Entry(uint64 index) noexcept {
        PlumeSystemCompileEmitter entry = emitter.Entry(index, SystemEmitterB);
        entry.eventHandlers = Span<const PlumeSystemCompileEventHandler>(handlers);
        return entry;
    }

    SystemEmitterDoc emitter;
    PlumeSystemCompileEventHandler handlers[1];
};

// 이름이 name인 원소다(없으면 null).
const PlumeCompiledPortData* PortFind(const PlumeCompiledScriptPorts& script,
                                      StringView name) noexcept {
    for (const PlumeCompiledPortData& port : script.ports) {
        if (port.name.View() == name) {
            return &port;
        }
    }

    return nullptr;
}

bool PortSameText(Span<const String> left, Span<const String> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].View() != right[index].View()) {
            return false;
        }
    }

    return true;
}

// 읽은 원소가 쓴 원소와 칸마다 같은가.
bool PortSamePort(const PlumeCompiledPortData& read,
                  const PlumeCompiledPortData& written) noexcept {
    return read.name.View() == written.name.View() && read.type == written.type &&
           read.kind == written.kind && read.owner == written.owner &&
           read.emitter == written.emitter && read.script == written.script &&
           read.scriptVersion == written.scriptVersion && read.node == written.node &&
           read.mapRead.View() == written.mapRead.View() &&
           PortSameText(read.mapWrites.View(), written.mapWrites.View()) &&
           read.sourceEmitter.View() == written.sourceEmitter.View() &&
           read.source == written.source;
}

bool PortSameExternal(const PlumeCompiledExternalData& read,
                      const PlumeCompiledExternalData& written) noexcept {
    if (read.port != written.port || read.function.View() != written.function.View() ||
        read.functionVersion != written.functionVersion ||
        read.specifiers.Size() != written.specifiers.Size()) {
        return false;
    }

    for (usize index = 0; index < read.specifiers.Size(); ++index) {
        if (read.specifiers[index].key.View() != written.specifiers[index].key.View() ||
            read.specifiers[index].value.View() != written.specifiers[index].value.View()) {
            return false;
        }
    }

    return true;
}

// 읽은 스크립트의 포트·외부 함수가 합성 사본과 같은가.
bool PortSameScript(const PlumeCompiledScriptData& read,
                    const PlumeCompiledScriptPorts& written) noexcept {
    if (read.ports.Size() != written.ports.Size() ||
        read.externals.Size() != written.externals.Size()) {
        return false;
    }

    for (usize index = 0; index < read.ports.Size(); ++index) {
        if (!PortSamePort(read.ports[index], written.ports[index])) {
            return false;
        }
    }

    for (usize index = 0; index < read.externals.Size(); ++index) {
        if (!PortSameExternal(read.externals[index], written.externals[index])) {
            return false;
        }
    }

    return true;
}

Array<uint8> PortWrite(const PlumeCompiledSystem& compiled) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
         "port system write failed");
    return bytes;
}

// 메시지 code·subject의 수다.
usize PortMessages(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                   StringView subject) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code && message.subject.View() == subject ? 1 : 0;
    }

    return count;
}

// 키 byte에 needle이 있는가.
bool PortKeyHoldsBytes(const Array<uint8>& bytes, Span<const uint8> needle) noexcept {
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

// 키 byte에 text가 있는가(다른 글의 일부여도 된다).
bool PortKeyHolds(const Array<uint8>& bytes, StringView text) noexcept {
    return PortKeyHoldsBytes(
        bytes, Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 키 byte에 text가 한 Text 칸으로 있는가(u32 LE 길이 + 글 — 다른 글의 일부는 아니다).
bool PortKeyHoldsText(const Array<uint8>& bytes, StringView text) noexcept {
    Array<uint8> needle(TestAllocator());
    const uint32 size = static_cast<uint32>(text.ByteCount());
    for (usize index = 0; index < PortKeyLengthBytes; ++index) {
        Need(static_cast<bool>(needle.TryPushBack(static_cast<uint8>(size >> (index * 8)))),
             "port key needle failed");
    }

    for (usize index = 0; index < text.ByteCount(); ++index) {
        Need(static_cast<bool>(needle.TryPushBack(static_cast<uint8>(text.Data()[index]))),
             "port key needle failed");
    }

    return PortKeyHoldsBytes(bytes, needle.View());
}

Array<uint8> PortKeyBytes(PortScriptEnv& env, SystemDoc& system,
                          Span<const PlumeSystemCompileEmitter> emitters) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(plume_compiler_detail::WritePlumeSystemCompileKeyBytes(
             system.Request(env, emitters), bytes)),
         "port key bytes failed");
    return bytes;
}

} // namespace

TEST(PlumeCompiler_PortBindingsFormat) {
    PortScriptEnv env;
    PortSystemScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile();
    REQUIRE(compiled.succeeded);
    // 형식 스크립트 차례: 시스템 생성·갱신, A 입자 생성·갱신.
    REQUIRE(compiled.portBindings.Size() == 4);
    CHECK(compiled.portBindings[0].ports.IsEmpty());

    // 시스템 갱신: 펼친 이미터 틀의 원소(StageEmitter → Emitter 0), 시스템 틀 원소(Request →
    // System)와 User. Parameter 원소.
    const PlumeCompiledScriptPorts& systemUpdate = compiled.portBindings[1];
    CHECK(systemUpdate.ports.Size() == 3);
    const PlumeCompiledPortData* own = PortFind(systemUpdate, "SPort");
    REQUIRE(own != nullptr);
    CHECK(own->kind == PlumeCompiledPortKind::Node);
    CHECK(own->owner == PlumePortOwnerKind::System);
    CHECK(own->emitter == -1);
    CHECK(own->sourceEmitter.IsEmpty());
    CHECK(own->script.IsNull() && own->scriptVersion == Guid());
    CHECK(own->node != Guid());
    const PlumeCompiledPortData* staged = PortFind(systemUpdate, "A.EPort");
    REQUIRE(staged != nullptr);
    CHECK(staged->kind == PlumeCompiledPortKind::Node);
    CHECK(staged->owner == PlumePortOwnerKind::Emitter);
    CHECK(staged->emitter == 0);
    CHECK(staged->sourceEmitter.View() == SystemEmitterA);
    CHECK(staged->script.IsNull() && staged->scriptVersion == Guid());
    const PlumeCompiledPortData* user = PortFind(systemUpdate, "User.Fx");
    REQUIRE(user != nullptr);
    CHECK(user->kind == PlumeCompiledPortKind::Parameter);
    CHECK(user->owner == PlumePortOwnerKind::None);
    CHECK(user->emitter == -1);
    CHECK(user->mapRead.View() == "User.Fx");
    REQUIRE(user->mapWrites.Size() == 1);
    CHECK(user->mapWrites[0].View() == "System.Fx");
    CHECK(user->sourceEmitter.IsEmpty());
    CHECK(systemUpdate.externals.Size() == 3);

    // 입자 생성: 피호출 원소는 owner Script 그대로(판은 해석기가 푼 노출 판).
    const PlumeCompiledPortData* hidden = PortFind(compiled.portBindings[2], "A.Hidden");
    REQUIRE(hidden != nullptr);
    CHECK(hidden->owner == PlumePortOwnerKind::Script);
    CHECK(hidden->emitter == -1);
    CHECK(hidden->script == CallScriptId(1));
    CHECK(hidden->scriptVersion == scene.scripts.ExposedVersion(CallScriptId(1)));
    CHECK(hidden->sourceEmitter.View() == SystemEmitterA);

    // 입자 갱신: 단계 틀 원소는 Request → Emitter(그 이미터 slot).
    const PlumeCompiledPortData* updated = PortFind(compiled.portBindings[3], "A.Port");
    REQUIRE(updated != nullptr);
    CHECK(updated->owner == PlumePortOwnerKind::Emitter);
    CHECK(updated->emitter == 0);
    REQUIRE(compiled.portBindings[3].externals.Size() == 1);
    CHECK(compiled.portBindings[3].externals[0].function.View() == "Scale");

    // 쓰기 → 읽기 왕복(칸마다)과 같은 입력 같은 byte.
    const Array<uint8> bytes = PortWrite(compiled);
    CHECK(SystemSameBytes(bytes, PortWrite(scene.Compile())));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 1);
    CHECK(PortSameScript(data.systemSpawn, compiled.portBindings[0]));
    CHECK(PortSameScript(data.systemUpdate, compiled.portBindings[1]));
    CHECK(PortSameScript(data.emitters[0].particleSpawn, compiled.portBindings[2]));
    CHECK(PortSameScript(data.emitters[0].particleUpdate, compiled.portBindings[3]));
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bytes.View(), sections)));
    CHECK(!sections.Get(PlumeCompiledSection::PortBindings).IsEmpty());
    CHECK(!sections.Get(PlumeCompiledSection::PortSources).IsEmpty());
    CHECK(data.portSources.Size() == compiled.portSources.Size());
}

TEST(PlumeCompiler_PortBindingsSlots) {
    // A(slot 0)·비활성 C(slot 1)·처리기 있는 B(slot 2): 형식 스크립트 차례는 C를 건너뛰고(시스템
    // 생성·갱신, A 입자 생성·갱신, B 입자 생성·갱신·처리기), B 처리기 원소는 Emitter slot 2다.
    PortScriptEnv env;
    PortSystemScene scene(env, PortSystemSlotCount);
    PortHandlerEmitter b(env);
    SystemEmitterDoc c(env);
    SystemDefaultChains(c);
    scene.system.userParameters = Span<const PlumeUserParameterDecl>(scene.users);
    PlumeSystemCompileEmitter emitters[] = {scene.emitter.Entry(0, SystemEmitterA),
                                            c.Entry(1, PortSystemEmitterC), b.Entry(2)};
    emitters[1].enabled = false;
    const PlumeCompiledSystem compiled = scene.system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.portBindings.Size() == 7);
    CHECK(PortFind(compiled.portBindings[3], "A.Port") != nullptr);
    CHECK(compiled.portBindings[4].ports.IsEmpty());
    CHECK(compiled.portBindings[5].ports.IsEmpty());
    const PlumeCompiledScriptPorts& handler = compiled.portBindings[6];
    const PlumeCompiledPortData* port = PortFind(handler, "B.HPort");
    REQUIRE(port != nullptr);
    CHECK(port->owner == PlumePortOwnerKind::Emitter);
    CHECK(port->emitter == 2);
    CHECK(port->sourceEmitter.View() == SystemEmitterB);
    REQUIRE(handler.externals.Size() == 1);
    CHECK(handler.externals[0].function.View() == "Scale");

    const Array<uint8> bytes = PortWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 3);
    CHECK(!data.emitters[1].enabled);
    CHECK(PortSameScript(data.emitters[0].particleUpdate, compiled.portBindings[3]));
    CHECK(PortSameScript(data.emitters[2].particleSpawn, compiled.portBindings[4]));
    CHECK(PortSameScript(data.emitters[2].particleUpdate, compiled.portBindings[5]));
    REQUIRE(data.emitters[2].eventHandlerScripts.Size() == 1);
    CHECK(PortSameScript(data.emitters[2].eventHandlerScripts[0], handler));
}

TEST(PlumeCompiler_PortBindingsInterpolated) {
    // 보간 생성 이미터: link가 갱신 원소를 입자 생성에 합친 뒤 합성이 owner를 다시 쓴다(원소
    // 하나 — 생성 쪽 이름으로).
    PortScriptEnv env;
    PortSystemScene scene(env);
    const PlumeCompiledSystem compiled = scene.Compile(
        Span<const PlumeUserParameterDecl>(scene.users), PlumeInterpolatedSpawnMode::Interpolation);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.portBindings.Size() == 4);
    const PlumeCompiledScriptPorts& spawn = compiled.portBindings[2];
    const PlumeCompiledPortData* linked = PortFind(spawn, "A.Port");
    REQUIRE(linked != nullptr);
    CHECK(linked->owner == PlumePortOwnerKind::Emitter);
    CHECK(linked->emitter == 0);
    usize sameNode = 0;
    for (const PlumeCompiledPortData& port : spawn.ports) {
        sameNode += port.node == linked->node ? 1 : 0;
    }

    CHECK(sameNode == 1);
    const Array<uint8> bytes = PortWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(PortSameScript(data.emitters[0].particleSpawn, spawn));
}

TEST(PlumeCompiler_PortBindingsAbsent) {
    // 포트 없는 시스템은 portBindings가 비고 구역이 없다. 읽은 스크립트는 원소 0이다.
    PortScriptEnv env;
    SystemEmitterDoc emitter(env);
    SystemDefaultChains(emitter);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.portBindings.IsEmpty());
    CHECK(compiled.portSources.IsEmpty());
    const Array<uint8> bytes = PortWrite(compiled);
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bytes.View(), sections)));
    CHECK(sections.Get(PlumeCompiledSection::PortBindings).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::PortSources).IsEmpty());
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(data.systemUpdate.ports.IsEmpty() && data.systemUpdate.externals.IsEmpty());
    CHECK(data.emitters[0].particleUpdate.ports.IsEmpty());
}

TEST(PlumeCompiler_PortUserParameters) {
    PortScriptEnv env;
    PortSystemScene scene(env);
    // 같은 이름·같은 포트 타입 선언 → 메시지 없음.
    {
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(compiled.succeeded);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::PortParameterUnbound) == 0);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::TypeMismatch) == 0);
    }

    // 대소문자만 다른 선언은 같은 이름이다(숫자 User 결합과 같은 Name 규칙).
    {
        const PlumeUserParameterDecl declared[] = {{env.Intern("user.fx"), env.ports.port}};
        const PlumeCompiledSystem compiled = scene.Compile(declared);
        CHECK(compiled.succeeded);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::PortParameterUnbound) == 0);
    }

    // 선언 없음 → PortParameterUnbound(Error, 첫 스크립트 자리 — 시스템 갱신) 하나.
    {
        const PlumeCompiledSystem compiled = scene.Compile(Span<const PlumeUserParameterDecl>());
        CHECK(!compiled.succeeded);
        CHECK(PortMessages(compiled, PlumeCompileMessageCode::PortParameterUnbound, "User.Fx") ==
              1);
        CHECK(compiled.portBindings.IsEmpty());
        for (const PlumeCompileMessage& message : compiled.messages) {
            if (message.code == PlumeCompileMessageCode::PortParameterUnbound) {
                CHECK(message.severity == PlumeCompileSeverity::Error);
                CHECK(message.role == PlumeScriptRole::SystemUpdate);
                CHECK(message.emitter == Guid());
            }
        }
    }

    // 다른 포트 타입·숫자 타입 선언 → TypeMismatch(subject 이름) 하나.
    for (const PlumeTypeId type : {env.ports.other, PlumeTypes::Float}) {
        const PlumeUserParameterDecl declared[] = {{env.Intern("User.Fx"), type}};
        const PlumeCompiledSystem compiled = scene.Compile(declared);
        CHECK(!compiled.succeeded);
        CHECK(PortMessages(compiled, PlumeCompileMessageCode::TypeMismatch, "User.Fx") == 1);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::PortParameterUnbound) == 0);
    }
}

TEST(PlumeCompiler_PortUserCaseMessages) {
    // 대소문자만 다른 User 포트 읽기 둘(User.Fx·User.FX)은 같은 이름이다: 선언이 없으면
    // PortParameterUnbound가 하나만 나온다(이름·code마다 한 번).
    PortScriptEnv env;
    SystemEmitterDoc emitter(env);
    SystemDefaultChains(emitter);
    SystemDoc system(env, true, StringView(), {}, true);
    ScriptDoc& stage = system.doc;
    const Guid lower = stage.MapGet({{"User.Fx", PortSystemType}});
    const Guid upper = stage.MapGet({{"User.FX", PortSystemType}});
    const Guid first = PortCall(stage, env.ports.port, "Scale");
    const Guid second = PortCall(stage, env.ports.port, "Scale");
    const Guid set = stage.MapSet({{"System.S", "float"}, {"System.T", "float"}});
    stage.Connect(system.updateMap, "Output", lower, "Source");
    stage.Connect(system.updateMap, "Output", upper, "Source");
    stage.Connect(lower, "User.Fx", first, "Fixture");
    stage.Connect(upper, "User.FX", second, "Fixture");
    stage.Connect(system.updateMap, "Output", set, "Source");
    stage.Connect(first, "result", set, "System.S");
    stage.Connect(second, "result", set, "System.T");
    system.CloseUpdate(set, "Dest");
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(!compiled.succeeded);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::PortParameterUnbound) == 1);
}

TEST(PlumeCompiler_PortInputNamedNone) {
    // 이름이 "None"인 포트 Input은 Name None이 되어 이름 없는 원소가 된다: 쓰기 실패 대신
    // InvalidNodeProperties로 컴파일이 실패한다.
    PortScriptEnv env;
    SystemEmitterDoc emitter(env);
    SystemDefaultChains(emitter);
    SystemDoc system(env, true, StringView(), {}, true);
    ScriptDoc& stage = system.doc;
    const Guid port = PortInput(stage, "None");
    const Guid scale = PortCall(stage, env.ports.port, "Scale");
    const Guid set = stage.MapSet({{"System.S", "float"}});
    stage.Connect(port, "Output", scale, "Fixture");
    stage.Connect(system.updateMap, "Output", set, "Source");
    stage.Connect(scale, "result", set, "System.S");
    system.CloseUpdate(set, "Dest");
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(!compiled.succeeded);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::InvalidNodeProperties) >= 1);
    CHECK(compiled.portBindings.IsEmpty());
}

TEST(PlumeCompiler_PortCompileKey) {
    // 포트 class 테이블이 키 byte에 든다(타입 이름·멤버 핀·모든 함수 이름). 포트를 쓰지 않는
    // 요청에는 없다. 다른 포트 타입을 쓰면 그 타입의 서술이 든다.
    PortScriptEnv env;
    PortSystemScene scene(env);
    scene.system.userParameters = Span<const PlumeUserParameterDecl>(scene.users);
    PlumeSystemCompileEmitter emitters[] = {scene.emitter.Entry(0, SystemEmitterA)};
    const Array<uint8> ported = PortKeyBytes(env, scene.system, emitters);
    CHECK(PortKeyHolds(ported, PortSystemType));
    CHECK(PortKeyHoldsText(ported, "Fixture"));
    CHECK(PortKeyHolds(ported, "Scale"));
    CHECK(PortKeyHolds(ported, "Tagged"));
    CHECK(PortKeyHolds(ported, "CaseEcho"));
    CHECK(PortKeyHolds(ported, "Linear"));
    CHECK(!PortKeyHolds(ported, "PlumeFixtureOtherPort"));
    // GPU 서술(08.28.2절 7항): include·HLSL 이름 글이 든다.
    CHECK(PortKeyHolds(ported, "/Engine/Private/Plume/Ports/Tests/PlumeFixturePort.rsh"));
    CHECK(PortKeyHolds(ported, "PlumeFixturePort_Scale"));
    CHECK(PortKeyHolds(ported, "PlumeFixturePort_CaseEcho"));

    SystemEmitterDoc plain(env);
    SystemDefaultChains(plain);
    SystemDoc plainSystem(env);
    PlumeSystemCompileEmitter plainEmitters[] = {plain.Entry(0, SystemEmitterA)};
    const Array<uint8> unported = PortKeyBytes(env, plainSystem, plainEmitters);
    CHECK(!PortKeyHolds(unported, PortSystemType));
    CHECK(!PortKeyHolds(unported, "Tagged"));
    CHECK(!PortKeyHoldsText(unported, "Fixture"));

    // 연결 없는 다른 포트 함수 호출 노드도 그 포트 타입을 테이블에 넣는다. 멤버 핀이 없는
    // 노드라 핀 타입 수집이 아니라 호출의 portType이 넣는다.
    SystemEmitterDoc other(env);
    SystemDefaultChains(other);
    PortCallPins(other.doc, env.ports.other, "Value", {}, {{"result", "float"}});
    SystemDoc otherSystem(env);
    PlumeSystemCompileEmitter otherEmitters[] = {other.Entry(0, SystemEmitterA)};
    const Array<uint8> otherKey = PortKeyBytes(env, otherSystem, otherEmitters);
    CHECK(PortKeyHolds(otherKey, "PlumeFixtureOtherPort"));
    CHECK(!PortKeyHolds(otherKey, "Tagged"));
    CHECK(!PortKeyHolds(otherKey, "PlumeFixturePort_Scale"));
}

TEST(PlumeCompiler_PortResolvedVersion) {
    // 키는 해석기가 푼 판을 쓴다: 같은 문서의 노출 판만 바꾼 해석기는 다른 키다(9.8.9절).
    PortScriptEnv env;
    PortSystemScene scene(env);
    scene.system.userParameters = Span<const PlumeUserParameterDecl>(scene.users);
    PlumeSystemCompileEmitter emitters[] = {scene.emitter.Entry(0, SystemEmitterA)};
    auto first = ComputePlumeSystemCompileKey(scene.system.Request(env, emitters));
    auto again = ComputePlumeSystemCompileKey(scene.system.Request(env, emitters));
    REQUIRE(static_cast<bool>(first) && static_cast<bool>(again));
    CHECK(first.Value() == again.Value());
    const Guid exposed = scene.scripts.ExposedVersion(CallScriptId(1));
    scene.scripts.SetExposedVersion(CallScriptId(1), Guid{exposed.high, PortSystemOtherVersionLow});
    auto moved = ComputePlumeSystemCompileKey(scene.system.Request(env, emitters));
    REQUIRE(static_cast<bool>(moved));
    CHECK(!(first.Value() == moved.Value()));
    scene.scripts.SetExposedVersion(CallScriptId(1), exposed);

    // 해석기가 빈 판을 돌려주면 ScriptNotFound다(번역기 OpenCallFrame 규칙).
    scene.scripts.emptyVersion = true;
    const PlumeCompiledSystem compiled = scene.Compile();
    CHECK(!compiled.succeeded);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::ScriptNotFound) >= 1);
}

} // namespace rocks::plume_system_port_test
