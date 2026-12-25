#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU8b2 PortBindings 구역 읽기 검사 시험이다(9.8.8절 읽기 검사 —
// Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md): 손으로 만든 구역 byte로 틀·타입·
// kind·owner·칸 정합(비활성 이미터 slot 포함)·이름·외부 함수·정규 꼴 항목마다 CorruptData와 Error
// 로그(Section·Cause), out 그대로. 양성: 기본 구역, 번호 붙은 Parameter 이름·Script owner·specifier
// 값만 다른 두 선언.
namespace rocks::plume_port_reader_test {

using namespace plume_compiler_test;

namespace {

constexpr StringView PortHandType = "PlumeFixturePort";
constexpr usize PortHandTextAlignment = 4;
constexpr StringView PortHandEmitterC = "C";
// 비활성 이미터 C의 slot과 첫 범위 밖 slot이다.
constexpr int32 PortHandDisabledSlot = 2;
constexpr int32 PortHandOutOfRangeSlot = 3;
// 기본 원소 하나를 A 입자 갱신에 둔 구역의 byte 자리다: 앞 스크립트 셋(원소 수·선언 수 0)이
// 24 byte, A 입자 갱신의 원소 수 4 byte 뒤 이름 길이, 이름 "A.Port" 6 byte, 채움 2 byte다.
constexpr usize PortHandNameLengthAt = 28;
constexpr usize PortHandNameAt = 32;
constexpr usize PortHandNamePaddingAt = 38;
// 빈 스크립트 하나의 byte 수다(원소 수·선언 수).
constexpr usize PortHandEmptyScriptBytes = 8;
constexpr uint8 PortHandBadUtf8 = 0xFF;
constexpr uint8 PortHandLargeLength = 0x7F;
// 손 원소 node id·스크립트 id 상위 값이다.
constexpr uint64 PortHandNodeHigh = 0x504c554d4550484eull;
constexpr uint64 PortHandScriptHigh = 0x504c554d45504853ull;
// 형식 스크립트 수(시스템 생성·갱신, A·B 입자 생성·갱신 — 비활성 C는 스크립트가 없다)와 자리다.
constexpr usize PortHandScripts = 6;
constexpr usize PortHandSystemUpdate = 1;
constexpr usize PortHandSpawnA = 2;
constexpr usize PortHandUpdateA = 3;
// 서술 판·서술 specifier를 쓰라는 표지다.
constexpr int64 PortHandDescribed = -1;
constexpr uint32 PortHandCounted = NumericLimits<uint32>::Max();
constexpr StringView PortReaderCorrupt =
    "Compiled Plume system data is corrupt in {Section}: {Cause}";

struct HandSpecifier {
    StringView key;
    StringView value;
};

struct HandPort {
    StringView name;
    StringView type;
    uint8 kind = 0;
    uint8 owner = 0;
    uint16 reserved = 0;
    int32 emitter = -1;
    Guid script;
    Guid version;
    Guid node;
    StringView mapRead;
    Span<const StringView> writes;
    StringView source;
};

struct HandExternal {
    uint16 port = 0;
    uint16 reserved = 0;
    StringView function;
    int64 version = PortHandDescribed;
    // 비었으면 서술 specifier(key·기본값)를 쓴다.
    Span<const HandSpecifier> specifiers;
    bool described = true;
};

struct HandScript {
    usize index = 0;
    Span<const HandPort> ports;
    Span<const HandExternal> externals;
    // PortHandCounted가 아니면 원소 대신 이 수만 쓴다(상한 시험).
    uint32 portCount = PortHandCounted;
    uint32 externalCount = PortHandCounted;
};

// 이미터 A 입자 갱신의 기본 원소다: Node, owner Emitter 0, sourceEmitter A.
HandPort PortHandNode() noexcept {
    return HandPort{.name = "A.Port",
                    .type = PortHandType,
                    .kind = static_cast<uint8>(PlumeCompiledPortKind::Node),
                    .owner = static_cast<uint8>(PlumePortOwnerKind::Emitter),
                    .reserved = 0,
                    .emitter = 0,
                    .script = Guid(),
                    .version = Guid(),
                    .node = Guid{PortHandNodeHigh, 1},
                    .mapRead = StringView(),
                    .writes = Span<const StringView>(),
                    .source = SystemEmitterA};
}

// 시스템 스크립트의 User. Parameter 원소다.
HandPort PortHandParameter() noexcept {
    return HandPort{.name = "User.Fx",
                    .type = PortHandType,
                    .kind = static_cast<uint8>(PlumeCompiledPortKind::Parameter),
                    .owner = static_cast<uint8>(PlumePortOwnerKind::None),
                    .reserved = 0,
                    .emitter = -1,
                    .script = Guid(),
                    .version = Guid(),
                    .node = Guid(),
                    .mapRead = "User.Fx",
                    .writes = Span<const StringView>(),
                    .source = StringView()};
}

HandExternal PortHandScale() noexcept {
    return HandExternal{.port = 0,
                        .reserved = 0,
                        .function = "Scale",
                        .version = PortHandDescribed,
                        .specifiers = Span<const HandSpecifier>(),
                        .described = true};
}

void PortHandText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    const usize rest = writer.Size() % PortHandTextAlignment;
    writer.WriteZeros(rest == 0 ? 0 : PortHandTextAlignment - rest);
}

void PortHandGuid(ByteWriter& writer, Guid id) noexcept {
    writer.WriteU64LE(id.high);
    writer.WriteU64LE(id.low);
}

void PortHandWritePort(ByteWriter& writer, const HandPort& port) noexcept {
    PortHandText(writer, port.name);
    PortHandText(writer, port.type);
    writer.WriteU8(port.kind);
    writer.WriteU8(port.owner);
    writer.WriteU16LE(port.reserved);
    writer.WriteU32LE(static_cast<uint32>(port.emitter));
    PortHandGuid(writer, port.script);
    PortHandGuid(writer, port.version);
    PortHandGuid(writer, port.node);
    PortHandText(writer, port.mapRead);
    writer.WriteU32LE(static_cast<uint32>(port.writes.Size()));
    for (const StringView write : port.writes) {
        PortHandText(writer, write);
    }

    PortHandText(writer, port.source);
}

void PortHandWriteExternal(ByteWriter& writer, PlumeTypeId portType,
                           const HandExternal& external) noexcept {
    const PlumePortFunction* described =
        PlumePortRegistry::FindFunction(portType, external.function);
    const uint32 describedVersion = described != nullptr ? described->version : 0;
    writer.WriteU16LE(external.port);
    writer.WriteU16LE(external.reserved);
    PortHandText(writer, external.function);
    writer.WriteU32LE(external.version == PortHandDescribed
                          ? describedVersion
                          : static_cast<uint32>(external.version));
    if (!external.described) {
        writer.WriteU32LE(static_cast<uint32>(external.specifiers.Size()));
        for (const HandSpecifier& specifier : external.specifiers) {
            PortHandText(writer, specifier.key);
            PortHandText(writer, specifier.value);
        }

        return;
    }

    const usize count = described != nullptr ? described->specifiers.Size() : 0;
    writer.WriteU32LE(static_cast<uint32>(count));
    for (usize index = 0; index < count; ++index) {
        PortHandText(writer, described->specifiers[index].key);
        PortHandText(writer, described->specifiers[index].defaultValue);
    }
}

// 스크립트 PortHandScripts개의 구역 byte다(scripts에 없는 자리는 원소 0). trailing은 끝에 붙이는
// 0 byte 수다.
Array<uint8> PortHandSection(PlumeTypeId portType, Span<const HandScript> scripts,
                             usize trailing = 0) noexcept {
    Array<uint8> bytes(TestAllocator());
    ByteWriter writer(bytes);
    for (usize index = 0; index < PortHandScripts; ++index) {
        const HandScript* found = nullptr;
        for (const HandScript& script : scripts) {
            found = script.index == index ? &script : found;
        }

        if (found == nullptr) {
            writer.WriteU32LE(0);
            writer.WriteU32LE(0);
            continue;
        }

        if (found->portCount != PortHandCounted) {
            writer.WriteU32LE(found->portCount);
        } else {
            writer.WriteU32LE(static_cast<uint32>(found->ports.Size()));
            for (const HandPort& port : found->ports) {
                PortHandWritePort(writer, port);
            }
        }

        if (found->externalCount != PortHandCounted) {
            writer.WriteU32LE(found->externalCount);
            continue;
        }

        writer.WriteU32LE(static_cast<uint32>(found->externals.Size()));
        for (const HandExternal& external : found->externals) {
            PortHandWriteExternal(writer, portType, external);
        }
    }

    writer.WriteZeros(trailing);
    Need(static_cast<bool>(writer.Status()), "port hand section write failed");
    return bytes;
}

// 이미터 A·B(활성)와 C(slot 2, 비활성)를 지나는 시스템(포트 없음)의 형식 byte다.
struct PortHandBase {
    explicit PortHandBase(PortScriptEnv& env) noexcept
        : emitterA(env), emitterB(env), emitterC(env), doc(env), bytes(TestAllocator()) {
        SystemDefaultChains(emitterA);
        SystemDefaultChains(emitterB);
        SystemDefaultChains(emitterC);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        StageChain(doc, state, "Dest",
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        const Guid update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                         StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate),
                         StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate)});
        doc.Canonicalize();
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                emitterB.Entry(1, SystemEmitterB),
                                                emitterC.Entry(2, PortHandEmitterC)};
        emitters[static_cast<usize>(PortHandDisabledSlot)].enabled = false;
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "port reader base compile failed");
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled.Value(), bytes)),
             "port reader base write failed");
    }

    SystemEmitterDoc emitterA;
    SystemEmitterDoc emitterB;
    SystemEmitterDoc emitterC;
    ScriptDoc doc;
    Array<uint8> bytes;
};

// valid의 PortBindings 구역을 section으로 바꾼 형식 byte다.
Array<uint8> PortHandRebuild(const Array<uint8>& valid, const Array<uint8>& section) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "port reader base did not frame");
    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 kind = 1; kind <= PlumeCompiledSectionCount; ++kind) {
        const auto sectionKind = static_cast<PlumeCompiledSection>(kind);
        const Span<const uint8> bytes = sectionKind == PlumeCompiledSection::PortBindings
                                            ? section.View()
                                            : sections.Get(sectionKind);
        if (!bytes.IsEmpty()) {
            views[count++] = PlumeCompiledSectionView{sectionKind, bytes};
        }
    }

    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(
             WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views, count), bytes)),
         "port reader bytes were not framed");
    return bytes;
}

// 구역 byte section으로 바꾼 형식 byte가 cause로 거절되고 out이 그대로인가.
bool PortHandRejectsSection(const PortHandBase& base, const Array<uint8>& section,
                            StringView cause) noexcept {
    const Array<uint8> bytes = PortHandRebuild(base.bytes, section);
    PlumeCompiledSystemData data;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=PortBindings;Cause=") && expected.TryAppend(cause) &&
             expected.TryAppend(";"),
         "port reader text failed");
    return !read && read.Error() == ErrorCode::CorruptData && data.emitters.IsEmpty() &&
           logs.CountWith(LogLevel::Error, PortReaderCorrupt, expected.View()) == 1;
}

// scripts로 만든 구역이 cause로 거절되는가.
bool PortHandRejects(const PortHandBase& base, PlumeTypeId portType, Span<const HandScript> scripts,
                     StringView cause, usize trailing = 0) noexcept {
    return PortHandRejectsSection(base, PortHandSection(portType, scripts, trailing), cause);
}

// A 입자 갱신에 기본 원소 하나만 둔 구역이다(byte 고치기 시험의 바탕).
Array<uint8> PortHandOneNode(PlumeTypeId portType) noexcept {
    const HandPort ports[] = {PortHandNode()};
    const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                             .ports = ports,
                                             .externals = Span<const HandExternal>(),
                                             .portCount = PortHandCounted,
                                             .externalCount = PortHandCounted}};
    return PortHandSection(portType, scripts);
}

// 이미터 A 입자 갱신에 port 하나와 Scale 선언 하나를 둔 구역이 cause로 거절되는가.
bool PortRejectsPort(const PortHandBase& base, PlumeTypeId portType, const HandPort& port,
                     StringView cause, usize index = PortHandUpdateA) noexcept {
    const HandPort ports[] = {port};
    const HandExternal externals[] = {PortHandScale()};
    const HandScript scripts[] = {HandScript{.index = index,
                                             .ports = ports,
                                             .externals = externals,
                                             .portCount = PortHandCounted,
                                             .externalCount = PortHandCounted}};
    return PortHandRejects(base, portType, scripts, cause);
}

// 이미터 A 입자 갱신에 기본 원소 하나와 선언 external을 둔 구역이 cause로 거절되는가.
bool PortRejectsExternal(const PortHandBase& base, PlumeTypeId portType,
                         Span<const HandExternal> externals, StringView cause) noexcept {
    const HandPort ports[] = {PortHandNode()};
    const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                             .ports = ports,
                                             .externals = externals,
                                             .portCount = PortHandCounted,
                                             .externalCount = PortHandCounted}};
    return PortHandRejects(base, portType, scripts, cause);
}

} // namespace

TEST(PlumeCompiler_PortBindingsReads) {
    // 양성: 기본 원소·선언, 번호 붙은 User. Parameter 이름과 mapWrites(시스템 스크립트), Script
    // owner 원소, specifier 값만 다른 두 Tagged 선언.
    PortScriptEnv env;
    PortHandBase base(env);
    const PlumeTypeId port = env.ports.port;
    HandPort numbered = PortHandParameter();
    numbered.name = "User.Fx#2";
    const StringView writes[] = {"System.Fx", "System.Gx"};
    numbered.writes = writes;
    HandPort first = PortHandParameter();
    HandPort scripted = PortHandNode();
    scripted.name = "A.Hidden";
    scripted.owner = static_cast<uint8>(PlumePortOwnerKind::Script);
    scripted.emitter = -1;
    scripted.script = Guid{PortHandScriptHigh, 1};
    scripted.version = Guid{PortHandScriptHigh, 2};
    const HandSpecifier linear[] = {{"Mode", "Linear"}};
    const HandSpecifier cubic[] = {{"Mode", "Cubic"}};
    const HandExternal tagged[] = {HandExternal{.port = 0,
                                                .reserved = 0,
                                                .function = "Tagged",
                                                .version = PortHandDescribed,
                                                .specifiers = linear,
                                                .described = false},
                                   HandExternal{.port = 0,
                                                .reserved = 0,
                                                .function = "Tagged",
                                                .version = PortHandDescribed,
                                                .specifiers = cubic,
                                                .described = false}};
    const HandPort systemPorts[] = {first, numbered};
    const HandPort spawnPorts[] = {scripted};
    const HandPort updatePorts[] = {PortHandNode()};
    const HandExternal scale[] = {PortHandScale()};
    const HandScript scripts[] = {HandScript{.index = PortHandSystemUpdate,
                                             .ports = systemPorts,
                                             .externals = Span<const HandExternal>(),
                                             .portCount = PortHandCounted,
                                             .externalCount = PortHandCounted},
                                  HandScript{.index = PortHandSpawnA,
                                             .ports = spawnPorts,
                                             .externals = tagged,
                                             .portCount = PortHandCounted,
                                             .externalCount = PortHandCounted},
                                  HandScript{.index = PortHandUpdateA,
                                             .ports = updatePorts,
                                             .externals = scale,
                                             .portCount = PortHandCounted,
                                             .externalCount = PortHandCounted}};
    const Array<uint8> bytes = PortHandRebuild(base.bytes, PortHandSection(port, scripts));
    const Guid scriptId{PortHandScriptHigh, 1};
    const Guid nodeId{PortHandNodeHigh, 1};
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.systemUpdate.ports.Size() == 2);
    CHECK(data.systemUpdate.ports[1].name.View() == "User.Fx#2");
    CHECK(data.systemUpdate.ports[1].kind == PlumeCompiledPortKind::Parameter);
    REQUIRE(data.systemUpdate.ports[1].mapWrites.Size() == 2);
    CHECK(data.systemUpdate.ports[1].mapWrites[1].View() == "System.Gx");
    REQUIRE(data.emitters.Size() == 3);
    CHECK(!data.emitters[static_cast<usize>(PortHandDisabledSlot)].enabled);
    REQUIRE(data.emitters[0].particleSpawn.ports.Size() == 1);
    CHECK(data.emitters[0].particleSpawn.ports[0].owner == PlumePortOwnerKind::Script);
    CHECK(data.emitters[0].particleSpawn.ports[0].script.value == scriptId);
    REQUIRE(data.emitters[0].particleSpawn.externals.Size() == 2);
    CHECK(data.emitters[0].particleSpawn.externals[1].specifiers[0].value.View() == "Cubic");
    const PlumeCompiledPortData& updated = data.emitters[0].particleUpdate.ports[0];
    CHECK(updated.name.View() == "A.Port");
    CHECK(updated.type == port);
    CHECK(updated.owner == PlumePortOwnerKind::Emitter);
    CHECK(updated.emitter == 0);
    CHECK(updated.node == nodeId);
    CHECK(updated.sourceEmitter.View() == SystemEmitterA);
    REQUIRE(data.emitters[0].particleUpdate.externals.Size() == 1);
    CHECK(data.emitters[0].particleUpdate.externals[0].function.View() == "Scale");
    CHECK(data.emitters[1].particleUpdate.ports.IsEmpty());
}

TEST(PlumeCompiler_PortBindingsCorrupt) {
    PortScriptEnv env;
    PortHandBase base(env);
    const PlumeTypeId type = env.ports.port;

    // 타입: 등록 안 된 이름과 포트 아닌 타입(원인을 나눈다).
    HandPort port = PortHandNode();
    port.type = "PlumeNoSuchPort";
    CHECK(PortRejectsPort(base, type, port, "a port type name is not registered"));
    port.type = "float";
    CHECK(PortRejectsPort(base, type, port, "a port type name is not a port class"));

    // kind·owner·예약 칸.
    port = PortHandNode();
    port.kind = 3;
    CHECK(PortRejectsPort(base, type, port, "a port kind is unknown"));
    port = PortHandNode();
    port.owner = static_cast<uint8>(PlumePortOwnerKind::Emitter) + 1;
    CHECK(PortRejectsPort(base, type, port, "a port owner is unknown"));
    port = PortHandNode();
    port.reserved = 1;
    CHECK(PortRejectsPort(base, type, port, "a reserved field is not zero"));
    for (const PlumePortOwnerKind owner :
         {PlumePortOwnerKind::Request, PlumePortOwnerKind::StageEmitter,
          PlumePortOwnerKind::None}) {
        port = PortHandNode();
        port.owner = static_cast<uint8>(owner);
        port.emitter = -1;
        CHECK(PortRejectsPort(base, type, port, "a node port owner was not composed"));
    }

    port = PortHandParameter();
    port.owner = static_cast<uint8>(PlumePortOwnerKind::System);
    CHECK(PortRejectsPort(base, type, port, "a parameter port has an owner", PortHandSystemUpdate));

    // 칸 정합.
    port = PortHandNode();
    port.node = Guid();
    CHECK(PortRejectsPort(base, type, port, "a node port has no node or has a map read name"));
    port = PortHandNode();
    port.mapRead = "User.Fx";
    CHECK(PortRejectsPort(base, type, port, "a node port has no node or has a map read name"));
    port = PortHandParameter();
    port.mapRead = StringView();
    port.name = "Fx";
    CHECK(PortRejectsPort(base, type, port,
                          "a parameter port has no map read name or has a source document",
                          PortHandSystemUpdate));
    port = PortHandParameter();
    port.node = Guid{PortHandNodeHigh, 1};
    CHECK(PortRejectsPort(base, type, port,
                          "a parameter port has no map read name or has a source document",
                          PortHandSystemUpdate));
    port = PortHandParameter();
    port.script = Guid{PortHandScriptHigh, 1};
    CHECK(PortRejectsPort(base, type, port,
                          "a parameter port has no map read name or has a source document",
                          PortHandSystemUpdate));
    port = PortHandParameter();
    port.version = Guid{PortHandScriptHigh, 2};
    CHECK(PortRejectsPort(base, type, port,
                          "a parameter port has no map read name or has a source document",
                          PortHandSystemUpdate));
    // 음수·비활성 C·범위 밖 slot.
    for (const int32 slot : {-1, PortHandDisabledSlot, PortHandOutOfRangeSlot}) {
        port = PortHandNode();
        port.emitter = slot;
        CHECK(PortRejectsPort(base, type, port, "a port emitter slot is out of range or disabled"));
    }

    port = PortHandNode();
    port.owner = static_cast<uint8>(PlumePortOwnerKind::System);
    port.emitter = -1;
    CHECK(PortRejectsPort(base, type, port, "an emitter script port has a system owner"));
    port = PortHandNode();
    port.owner = static_cast<uint8>(PlumePortOwnerKind::System);
    CHECK(PortRejectsPort(base, type, port, "a port emitter slot is set without an emitter owner",
                          PortHandSystemUpdate));
    port = PortHandNode();
    port.owner = static_cast<uint8>(PlumePortOwnerKind::Script);
    port.emitter = -1;
    port.script = Guid{PortHandScriptHigh, 1};
    CHECK(PortRejectsPort(base, type, port,
                          "a port script or script version does not match its owner"));
    port = PortHandNode();
    port.script = Guid{PortHandScriptHigh, 1};
    port.version = Guid{PortHandScriptHigh, 2};
    CHECK(PortRejectsPort(base, type, port,
                          "a port script or script version does not match its owner"));
    port = PortHandNode();
    port.emitter = 1;
    port.source = SystemEmitterB;
    CHECK(PortRejectsPort(base, type, port, "an emitter script port belongs to another emitter"));
    port = PortHandNode();
    port.source = SystemEmitterB;
    CHECK(PortRejectsPort(base, type, port,
                          "an emitter script port source emitter is not its emitter"));
    port = PortHandNode();
    port.owner = static_cast<uint8>(PlumePortOwnerKind::System);
    port.emitter = -1;
    for (const StringView source : {StringView("Z"), PortHandEmitterC}) {
        port.source = source;
        CHECK(PortRejectsPort(base, type, port,
                              "a system script port source emitter is not an enabled emitter",
                              PortHandSystemUpdate));
    }

    port = PortHandNode();
    port.source = SystemEmitterB;
    CHECK(PortRejectsPort(base, type, port,
                          "an emitter port source emitter is not its slot emitter",
                          PortHandSystemUpdate));

    // 이름.
    port = PortHandNode();
    port.name = StringView();
    CHECK(PortRejectsPort(base, type, port, "a port name is empty"));
    {
        HandPort second = PortHandNode();
        second.name = "a.port";
        second.node = Guid{PortHandNodeHigh, 2};
        const HandPort ports[] = {PortHandNode(), second};
        const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                                 .ports = ports,
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted}};
        CHECK(PortHandRejects(base, type, scripts, "a port name appears twice"));
    }

    for (const StringView name :
         {StringView("User.Fx#1"), StringView("User.Fx#02"), StringView("User.Fx#"),
          StringView("User.Fy"), StringView("User.Fx#2a")}) {
        port = PortHandParameter();
        port.name = name;
        CHECK(PortRejectsPort(base, type, port,
                              "a parameter port name is not its map read name or a numbered copy",
                              PortHandSystemUpdate));
    }

    const StringView emptyWrite[] = {StringView()};
    port = PortHandParameter();
    port.writes = emptyWrite;
    CHECK(
        PortRejectsPort(base, type, port, "a port map write name is empty", PortHandSystemUpdate));
    const StringView twiceWrite[] = {"System.Fx", "system.fx"};
    port = PortHandParameter();
    port.writes = twiceWrite;
    CHECK(PortRejectsPort(base, type, port, "a port map write name appears twice",
                          PortHandSystemUpdate));
    const StringView oneWrite[] = {"System.Fx"};
    port = PortHandNode();
    port.writes = oneWrite;
    CHECK(PortRejectsPort(base, type, port, "an emitter script port has map writes"));

    // 외부 함수.
    HandExternal external = PortHandScale();
    external.port = 1;
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals, "an external port index is out of range"));
    }

    external = PortHandScale();
    external.reserved = 1;
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals, "a reserved field is not zero"));
    }

    external = PortHandScale();
    external.function = "Nope";
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals,
                                  "an external function is not in its port description"));
    }

    external = PortHandScale();
    external.function = "scale";
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals,
                                  "an external function is not in its port description"));
    }

    const PlumePortFunction* scale = PlumePortRegistry::FindFunction(type, "Scale");
    REQUIRE(scale != nullptr);
    external = PortHandScale();
    external.version = static_cast<int64>(scale->version) + 1;
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals,
                                  "an external function version does not match"));
    }

    const HandSpecifier extra[] = {{"Extra", "Value"}};
    external = PortHandScale();
    external.specifiers = extra;
    external.described = false;
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals,
                                  "external specifiers do not match the function signature"));
    }

    const HandSpecifier wrongKey[] = {{"mode", "Linear"}};
    external = HandExternal{.port = 0,
                            .reserved = 0,
                            .function = "Tagged",
                            .version = PortHandDescribed,
                            .specifiers = wrongKey,
                            .described = false};
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals,
                                  "external specifier keys are not in signature order"));
    }

    {
        const HandExternal externals[] = {PortHandScale(), PortHandScale()};
        CHECK(PortRejectsExternal(base, type, externals, "an external declaration appears twice"));
    }

    // 틀: 채움 byte·UTF-8·글 길이·스크립트 수(빈 스크립트 하나를 뺌).
    {
        Array<uint8> section = PortHandOneNode(type);
        section[PortHandNamePaddingAt] = 1;
        CHECK(PortHandRejectsSection(base, section, "a padding byte is not zero"));
    }

    {
        Array<uint8> section = PortHandOneNode(type);
        section[PortHandNameAt] = PortHandBadUtf8;
        CHECK(PortHandRejectsSection(base, section, "text is not UTF-8"));
    }

    {
        Array<uint8> section = PortHandOneNode(type);
        section[PortHandNameLengthAt + 1] = PortHandLargeLength;
        CHECK(PortHandRejectsSection(base, section, "a length runs past the section"));
    }

    {
        const Array<uint8> full = PortHandOneNode(type);
        Array<uint8> section(TestAllocator());
        Need(static_cast<bool>(section.TryAppend(full.View().LeftChop(PortHandEmptyScriptBytes))),
             "port hand section copy failed");
        CHECK(PortHandRejectsSection(base, section, "a value runs past the section"));
    }

    // 상한·정규 꼴.
    {
        const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                                 .ports = Span<const HandPort>(),
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted}};
        CHECK(PortHandRejects(base, type, scripts, "an empty section is present"));
    }

    {
        const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                                 .ports = Span<const HandPort>(),
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PlumeMaxScriptPorts + 1,
                                                 .externalCount = PortHandCounted}};
        CHECK(PortHandRejects(base, type, scripts, "a script has more ports than the limit"));
    }

    {
        const HandPort ports[] = {PortHandNode()};
        const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                                 .ports = ports,
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PlumeVmMaxExternals + 1}};
        CHECK(PortHandRejects(base, type, scripts,
                              "a script has more external functions than the limit"));
    }

    {
        const HandPort ports[] = {PortHandNode()};
        const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                                 .ports = ports,
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted}};
        CHECK(PortHandRejects(base, type, scripts, "the section has bytes left over",
                              PortHandTextAlignment));
    }
}

} // namespace rocks::plume_port_reader_test
