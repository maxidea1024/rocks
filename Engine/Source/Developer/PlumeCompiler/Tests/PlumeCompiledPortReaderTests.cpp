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
#include <Plume/PlumePortSourceKind.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU8b2 PortBindings·PU8c1 PortSources 구역 읽기 검사 시험이다(9.8.8·9.9.4절 읽기 검사 —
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
constexpr usize PortHandUpdateB = 5;
// 서술 판·서술 specifier를 쓰라는 표지다.
constexpr int64 PortHandDescribed = -1;
constexpr uint32 PortHandCounted = NumericLimits<uint32>::Max();
// 원소 근원 번호를 자동(형식 차례로 Node는 자기 근원, Parameter는 mapRead 이름의 User 근원 — 처음
// 쓰인 차례)으로 정하라는 표지다.
constexpr int64 PortHandAutoSource = -1;
// 근원 시험 손 구역의 근원 수(SPort·User.Fx·A.Port)와 자리 수(덧붙인 근원 하나 포함)다.
constexpr usize PortHandSourceBase = 3;
constexpr usize PortHandSourceSlots = 4;
// 근원 시험의 모르는 근원 kind다(마지막 종류 다음 — 종류가 늘어도 모르는 값으로 남는다).
constexpr uint8 PortHandUnknownSourceKind =
    static_cast<uint8>(static_cast<uint8>(PlumePortSourceKind::Collection) + 1);
// 범위 밖 원소·근원 번호다.
constexpr int32 PortHandOutOfRangeElement = 5;
constexpr int64 PortHandOutOfRangeSource = 7;
// 근원 구역 첫 근원(타입 "PlumeFixturePort" 16 byte, 이름 "System.Fx" 9 byte)의 이름 길이·이름·
// 이름 채움 byte 자리다(u32 수 4 + kind·예약 4 + 타입 글 4 + 16).
constexpr usize PortSourceNameLengthAt = 28;
constexpr usize PortSourceNameAt = 32;
constexpr usize PortSourceNamePaddingAt = 41;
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
    int64 sourceIndex = PortHandAutoSource;
};

// 손 근원 하나다(PortSources 구역 — 9.9.4절).
struct HandSource {
    uint8 kind = 0;
    uint8 reserved8 = 0;
    uint16 reserved = 0;
    StringView type;
    StringView name;
    int32 script = -1;
    int32 element = -1;
};

struct HandVariadic {
    StringView name;
    StringView type;
};

struct HandExternal {
    uint16 port = 0;
    uint16 reserved = 0;
    StringView function;
    int64 version = PortHandDescribed;
    // 비었으면 서술 specifier(key·기본값)를 쓴다.
    Span<const HandSpecifier> specifiers;
    bool described = true;
    // 가변 핀 목록(버전 17 — 12.15.3절).
    Span<const HandVariadic> variadicInputs;
    Span<const HandVariadic> variadicOutputs;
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
                    .source = SystemEmitterA,
                    .sourceIndex = PortHandAutoSource};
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
                    .source = StringView(),
                    .sourceIndex = PortHandAutoSource};
}

HandExternal PortHandScale() noexcept {
    return HandExternal{.port = 0,
                        .reserved = 0,
                        .function = "Scale",
                        .version = PortHandDescribed,
                        .specifiers = Span<const HandSpecifier>(),
                        .described = true,
                        .variadicInputs = {},
                        .variadicOutputs = {}};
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

void PortHandWritePort(ByteWriter& writer, const HandPort& port, uint32 source) noexcept {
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
    writer.WriteU32LE(source);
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
    } else {
        const usize count = described != nullptr ? described->specifiers.Size() : 0;
        writer.WriteU32LE(static_cast<uint32>(count));
        for (usize index = 0; index < count; ++index) {
            PortHandText(writer, described->specifiers[index].key);
            PortHandText(writer, described->specifiers[index].defaultValue);
        }
    }

    writer.WriteU32LE(static_cast<uint32>(external.variadicInputs.Size()));
    for (const HandVariadic& pin : external.variadicInputs) {
        PortHandText(writer, pin.name);
        PortHandText(writer, pin.type);
    }

    writer.WriteU32LE(static_cast<uint32>(external.variadicOutputs.Size()));
    for (const HandVariadic& pin : external.variadicOutputs) {
        PortHandText(writer, pin.name);
        PortHandText(writer, pin.type);
    }
}

// 형식 스크립트 index의 손 스크립트다(없으면 null).
const HandScript* PortHandFind(Span<const HandScript> scripts, usize index) noexcept {
    const HandScript* found = nullptr;
    for (const HandScript& script : scripts) {
        found = script.index == index ? &script : found;
    }

    return found;
}

// 자동 근원이다: numbers는 형식 차례 원소마다 번호, sources는 처음 쓰인 차례 근원이다.
struct HandAuto {
    HandAuto() noexcept : numbers(TestAllocator()), sources(TestAllocator()) {
    }

    Array<uint32> numbers;
    Array<HandSource> sources;
};

HandAuto PortHandAuto(Span<const HandScript> scripts) noexcept {
    HandAuto out;
    for (usize index = 0; index < PortHandScripts; ++index) {
        const HandScript* found = PortHandFind(scripts, index);
        if (found == nullptr || found->portCount != PortHandCounted) {
            continue;
        }

        for (usize element = 0; element < found->ports.Size(); ++element) {
            const HandPort& port = found->ports[element];
            const bool node = port.kind == static_cast<uint8>(PlumeCompiledPortKind::Node);
            usize number = out.sources.Size();
            for (usize earlier = 0; !node && earlier < out.sources.Size(); ++earlier) {
                if (out.sources[earlier].kind == static_cast<uint8>(PlumePortSourceKind::User) &&
                    out.sources[earlier].name == port.mapRead) {
                    number = earlier;
                }
            }

            if (number == out.sources.Size()) {
                const HandSource source =
                    node ? HandSource{.kind = static_cast<uint8>(PlumePortSourceKind::Object),
                                      .reserved8 = 0,
                                      .reserved = 0,
                                      .type = port.type,
                                      .name = port.writes.IsEmpty() ? StringView() : port.writes[0],
                                      .script = static_cast<int32>(index),
                                      .element = static_cast<int32>(element)}
                         : HandSource{.kind = static_cast<uint8>(PlumePortSourceKind::User),
                                      .reserved8 = 0,
                                      .reserved = 0,
                                      .type = port.type,
                                      .name = port.mapRead,
                                      .script = -1,
                                      .element = -1};
                Need(out.sources.TryPushBack(source).IsOk(), "port hand source failed");
            }

            Need(out.numbers.TryPushBack(static_cast<uint32>(number)).IsOk(),
                 "port hand source number failed");
        }
    }

    return out;
}

// 근원 구역 byte다. trailing은 끝에 붙이는 0 byte 수다.
Array<uint8> PortHandSourceBytes(Span<const HandSource> sources, usize trailing = 0) noexcept {
    Array<uint8> bytes(TestAllocator());
    ByteWriter writer(bytes);
    writer.WriteU32LE(static_cast<uint32>(sources.Size()));
    for (const HandSource& source : sources) {
        writer.WriteU8(source.kind);
        writer.WriteU8(source.reserved8);
        writer.WriteU16LE(source.reserved);
        PortHandText(writer, source.type);
        PortHandText(writer, source.name);
        writer.WriteU32LE(static_cast<uint32>(source.script));
        writer.WriteU32LE(static_cast<uint32>(source.element));
    }

    writer.WriteZeros(trailing);
    Need(static_cast<bool>(writer.Status()), "port hand source write failed");
    return bytes;
}

// scripts의 자동 근원 구역 byte다.
Array<uint8> PortHandAutoSources(Span<const HandScript> scripts) noexcept {
    const HandAuto automatic = PortHandAuto(scripts);
    return PortHandSourceBytes(automatic.sources.View());
}

// 결합 구역 읽기에서 거절되는 시험의 자리 표시 근원 구역이다(두 구역은 함께 있어야 하고, 결합
// 구역이 먼저 읽혀 내용은 보지 않는다).
Array<uint8> PortHandPlaceholderSources() noexcept {
    Array<uint8> bytes(TestAllocator());
    ByteWriter writer(bytes);
    writer.WriteU32LE(1);
    Need(static_cast<bool>(writer.Status()), "port hand placeholder write failed");
    return bytes;
}

// 스크립트 PortHandScripts개의 구역 byte다(scripts에 없는 자리는 원소 0). 원소 근원 번호는
// sourceIndex, 자동이면 PortHandAuto 번호다. trailing은 끝에 붙이는 0 byte 수다.
Array<uint8> PortHandSection(PlumeTypeId portType, Span<const HandScript> scripts,
                             usize trailing = 0) noexcept {
    const HandAuto automatic = PortHandAuto(scripts);
    usize numbered = 0;
    Array<uint8> bytes(TestAllocator());
    ByteWriter writer(bytes);
    for (usize index = 0; index < PortHandScripts; ++index) {
        const HandScript* found = PortHandFind(scripts, index);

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
                const uint32 source = port.sourceIndex == PortHandAutoSource
                                          ? automatic.numbers[numbered]
                                          : static_cast<uint32>(port.sourceIndex);
                PortHandWritePort(writer, port, source);
                ++numbered;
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

// valid의 PortBindings·PortSources 구역을 section·sources로 바꾼 형식 byte다(빈 배열이면 그
// 구역이 없다).
Array<uint8> PortHandRebuild(const Array<uint8>& valid, const Array<uint8>& section,
                             const Array<uint8>& sources) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "port reader base did not frame");
    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 kind = 1; kind <= PlumeCompiledSectionCount; ++kind) {
        const auto sectionKind = static_cast<PlumeCompiledSection>(kind);
        Span<const uint8> bytes = sections.Get(sectionKind);
        if (sectionKind == PlumeCompiledSection::PortBindings) {
            bytes = section.View();
        } else if (sectionKind == PlumeCompiledSection::PortSources) {
            bytes = sources.View();
        }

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

// 구역 byte section·sources로 바꾼 형식 byte가 구역 sectionName의 cause로 거절되고 out이
// 그대로인가.
bool PortHandRejectsBoth(const PortHandBase& base, const Array<uint8>& section,
                         const Array<uint8>& sources, StringView sectionName,
                         StringView cause) noexcept {
    const Array<uint8> bytes = PortHandRebuild(base.bytes, section, sources);
    PlumeCompiledSystemData data;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=") && expected.TryAppend(sectionName) &&
             expected.TryAppend(";Cause=") && expected.TryAppend(cause) && expected.TryAppend(";"),
         "port reader text failed");
    return !read && read.Error() == ErrorCode::CorruptData && data.emitters.IsEmpty() &&
           logs.CountWith(LogLevel::Error, PortReaderCorrupt, expected.View()) == 1;
}

// 결합 구역 byte section으로 바꾼 형식 byte가 PortBindings의 cause로 거절되는가(근원 구역은 자리
// 표시).
bool PortHandRejectsSection(const PortHandBase& base, const Array<uint8>& section,
                            StringView cause) noexcept {
    return PortHandRejectsBoth(base, section, PortHandPlaceholderSources(), "PortBindings", cause);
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

// SourceHand 기본 스크립트 수(시스템 갱신·A 입자 생성·A 입자 갱신)다.
constexpr usize SourceHandScripts = 3;

// 근원 시험의 손 구역이다: 시스템 갱신 [SPort(System.Fx에 씀), User.Fx], A 입자 생성 [A.Port],
// A 입자 갱신 [A.Port(생성과 같은 origin — 공유), System.Fx, User.Fx]. 근원은 처음 쓰인 차례로
// SPort(객체 — 이름 System.Fx)·User.Fx(User)·A 입자 생성 A.Port(객체)다. 만든 뒤 칸을 고쳐 손상
// 시험을 만든다(복사하지 않는다 — Span이 멤버를 가리킨다).
struct SourceHand {
    SourceHand() noexcept {
        HandPort written = PortHandNode();
        written.name = "SPort";
        written.owner = static_cast<uint8>(PlumePortOwnerKind::System);
        written.emitter = -1;
        written.node = Guid{PortHandNodeHigh, 2};
        written.writes = Span<const StringView>(writes, 1);
        written.source = StringView();
        written.sourceIndex = 0;
        system[0] = written;
        system[1] = PortHandParameter();
        system[1].sourceIndex = 1;
        spawn[0] = PortHandNode();
        spawn[0].sourceIndex = 2;
        update[0] = PortHandNode();
        update[0].sourceIndex = 2;
        update[1] = PortHandParameter();
        update[1].name = "System.Fx";
        update[1].mapRead = "System.Fx";
        update[1].source = SystemEmitterA;
        update[1].sourceIndex = 0;
        update[2] = PortHandParameter();
        update[2].source = SystemEmitterA;
        update[2].sourceIndex = 1;
        sources[0] = HandSource{.kind = static_cast<uint8>(PlumePortSourceKind::Object),
                                .reserved8 = 0,
                                .reserved = 0,
                                .type = PortHandType,
                                .name = "System.Fx",
                                .script = static_cast<int32>(PortHandSystemUpdate),
                                .element = 0};
        sources[1] = HandSource{.kind = static_cast<uint8>(PlumePortSourceKind::User),
                                .reserved8 = 0,
                                .reserved = 0,
                                .type = PortHandType,
                                .name = "User.Fx",
                                .script = -1,
                                .element = -1};
        sources[2] = HandSource{.kind = static_cast<uint8>(PlumePortSourceKind::Object),
                                .reserved8 = 0,
                                .reserved = 0,
                                .type = PortHandType,
                                .name = StringView(),
                                .script = static_cast<int32>(PortHandSpawnA),
                                .element = 0};
    }

    SourceHand(const SourceHand&) = delete;
    SourceHand& operator=(const SourceHand&) = delete;

    Array<uint8> Section(PlumeTypeId portType) const noexcept {
        const HandScript scripts[] = {HandScript{.index = PortHandSystemUpdate,
                                                 .ports = system,
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted},
                                      HandScript{.index = PortHandSpawnA,
                                                 .ports = spawn,
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted},
                                      HandScript{.index = PortHandUpdateA,
                                                 .ports = update,
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted},
                                      HandScript{.index = extraIndex,
                                                 .ports = Span<const HandPort>(extra, extraCount),
                                                 .externals = Span<const HandExternal>(),
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted}};
        // 덧붙인 스크립트가 없으면 앞 셋만 쓴다(같은 index면 뒤 스크립트가 앞 스크립트를 바꾼다).
        const usize count = extraCount == 0 ? SourceHandScripts : SourceHandScripts + 1;
        return PortHandSection(portType, Span<const HandScript>(scripts, count));
    }

    Array<uint8> Sources(usize trailing = 0) const noexcept {
        return PortHandSourceBytes(Span<const HandSource>(sources, sourceCount), trailing);
    }

    // 기본 쓰기는 첫 이름 하나다(둘째 이름은 User. 쓰기 시험이 span을 넓혀 쓴다).
    StringView writes[2] = {"System.Fx", "User.Gx"};
    HandPort system[2];
    HandPort spawn[1];
    HandPort update[3];
    // 덧붙이거나(새 index) 바꾸는(같은 index) 스크립트 하나다(extraCount 0이면 없다).
    HandPort extra[2];
    usize extraIndex = 0;
    usize extraCount = 0;
    HandSource sources[PortHandSourceSlots];
    usize sourceCount = PortHandSourceBase;
};

// hand 구역이 PortSources의 cause로 거절되는가.
bool PortSourceRejects(const PortHandBase& base, PlumeTypeId portType, const SourceHand& hand,
                       StringView cause, usize trailing = 0) noexcept {
    return PortHandRejectsBoth(base, hand.Section(portType), hand.Sources(trailing), "PortSources",
                               cause);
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
                                                .described = false,
                                                .variadicInputs = {},
                                                .variadicOutputs = {}},
                                   HandExternal{.port = 0,
                                                .reserved = 0,
                                                .function = "Tagged",
                                                .version = PortHandDescribed,
                                                .specifiers = cubic,
                                                .described = false,
                                                .variadicInputs = {},
                                                .variadicOutputs = {}}};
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
    const Array<uint8> bytes =
        PortHandRebuild(base.bytes, PortHandSection(port, scripts), PortHandAutoSources(scripts));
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
                            .described = false,
                            .variadicInputs = {},
                            .variadicOutputs = {}};
    {
        const HandExternal externals[] = {external};
        CHECK(PortRejectsExternal(base, type, externals,
                                  "external specifier keys are not in signature order"));
    }

    {
        const HandExternal externals[] = {PortHandScale(), PortHandScale()};
        CHECK(PortRejectsExternal(base, type, externals, "an external declaration appears twice"));
    }

    // 태그 생성 함수(Mark): 끝 CompilerTagKey가 없음·key가 다름·값이 빔(9.19.3절 4).
    const HandSpecifier markOnly[] = {{"Identifier", "Draw"}};
    const HandSpecifier markWrongKey[] = {{"Identifier", "Draw"},
                                          {"compilerTagKey", "Module.Draw"}};
    const HandSpecifier markEmptyKey[] = {{"Identifier", "Draw"}, {"CompilerTagKey", ""}};
    const struct {
        Span<const HandSpecifier> specifiers;
        StringView cause;
    } markCases[] = {
        {markOnly, "external specifiers do not match the function signature"},
        {markWrongKey, "external specifier keys are not in signature order"},
        {markEmptyKey, "a compiler tag key is empty"},
    };
    for (const auto& entry : markCases) {
        const HandExternal externals[] = {HandExternal{.port = 0,
                                                       .reserved = 0,
                                                       .function = "Mark",
                                                       .version = PortHandDescribed,
                                                       .specifiers = entry.specifiers,
                                                       .described = false,
                                                       .variadicInputs = {},
                                                       .variadicOutputs = {}}};
        CHECK(PortRejectsExternal(base, type, externals, entry.cause));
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

// 가변 핀 목록(버전 17 — Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.3절): 양성은 Gather 가변 입력·Spread 가변 출력(이름·타입·차례 그대로)과 목록만 다른 두
// Gather 선언. 음성은 flag 없는 방향의 목록(Gather 출력·Scale 입력), 빈 이름, 받지 않는 타입,
// 모르는 타입, 대소문자만 다른 이름 둘, 목록까지 같은 선언 둘.
TEST(PlumeCompiler_PortBindingsVariadic) {
    PortScriptEnv env;
    PortHandBase base(env);
    const PlumeTypeId type = env.ports.port;
    const HandVariadic first[] = {{"a", "float"}, {"b", "vec3"}};
    const HandVariadic second[] = {{"b", "vec3"}, {"a", "float"}};
    const HandVariadic spread[] = {{"value", "float"}};
    const auto gather = [](Span<const HandVariadic> inputs,
                           Span<const HandVariadic> outputs = {}) noexcept {
        return HandExternal{.port = 0,
                            .reserved = 0,
                            .function = "Gather",
                            .version = PortHandDescribed,
                            .specifiers = {},
                            .described = true,
                            .variadicInputs = inputs,
                            .variadicOutputs = outputs};
    };
    {
        const HandExternal externals[] = {gather(first), gather(second),
                                          HandExternal{.port = 0,
                                                       .reserved = 0,
                                                       .function = "Spread",
                                                       .version = PortHandDescribed,
                                                       .specifiers = {},
                                                       .described = true,
                                                       .variadicInputs = {},
                                                       .variadicOutputs = spread}};
        const HandPort ports[] = {PortHandNode()};
        const HandScript scripts[] = {HandScript{.index = PortHandUpdateA,
                                                 .ports = ports,
                                                 .externals = externals,
                                                 .portCount = PortHandCounted,
                                                 .externalCount = PortHandCounted}};
        const Array<uint8> bytes = PortHandRebuild(base.bytes, PortHandSection(type, scripts),
                                                   PortHandAutoSources(scripts));
        PlumeCompiledSystemData data;
        REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
        const Array<PlumeCompiledExternalData>& read = data.emitters[0].particleUpdate.externals;
        REQUIRE(read.Size() == 3);
        REQUIRE(read[0].variadicInputs.Size() == 2);
        CHECK(read[0].variadicInputs[0].name.View() == "a");
        CHECK(read[0].variadicInputs[0].type.View() == "float");
        CHECK(read[0].variadicInputs[1].name.View() == "b");
        CHECK(read[0].variadicInputs[1].type.View() == "vec3");
        CHECK(read[0].variadicOutputs.IsEmpty());
        REQUIRE(read[1].variadicInputs.Size() == 2);
        CHECK(read[1].variadicInputs[0].name.View() == "b");
        CHECK(read[2].variadicInputs.IsEmpty());
        REQUIRE(read[2].variadicOutputs.Size() == 1);
        CHECK(read[2].variadicOutputs[0].name.View() == "value");
    }

    const HandVariadic emptyName[] = {{"", "float"}};
    const HandVariadic unlisted[] = {{"n", "int"}};
    const HandVariadic unknown[] = {{"n", "NoSuchType"}};
    const HandVariadic twice[] = {{"a", "float"}, {"A", "vec3"}};
    const struct {
        HandExternal external;
        StringView cause;
    } cases[] = {
        {gather({}, first), "an external has variadic pins its function does not take"},
        {HandExternal{.port = 0,
                      .reserved = 0,
                      .function = "Scale",
                      .version = PortHandDescribed,
                      .specifiers = {},
                      .described = true,
                      .variadicInputs = first,
                      .variadicOutputs = {}},
         "an external has variadic pins its function does not take"},
        {gather(emptyName), "a variadic pin has no name or a bad type"},
        {gather(unlisted), "a variadic pin has no name or a bad type"},
        {gather(unknown), "a variadic pin has no name or a bad type"},
        {gather(twice), "a variadic pin name appears twice"},
    };
    for (const auto& entry : cases) {
        const HandExternal externals[] = {entry.external};
        CHECK(PortRejectsExternal(base, type, externals, entry.cause));
    }

    {
        const HandExternal externals[] = {gather(first), gather(first)};
        CHECK(PortRejectsExternal(base, type, externals, "an external declaration appears twice"));
    }
}

TEST(PlumeCompiler_PortSourcesReads) {
    // 양성: 객체 근원(첫 쓰기 이름)·User 근원·보간 생성 꼴 공유(입자 갱신 A.Port가 입자 생성 A.Port
    // 근원), Parameter 원소의 시스템 쓰기 근원.
    PortScriptEnv env;
    PortHandBase base(env);
    const PlumeTypeId type = env.ports.port;
    const SourceHand hand;
    const Array<uint8> bytes = PortHandRebuild(base.bytes, hand.Section(type), hand.Sources());
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.portSources.Size() == PortHandSourceBase);
    CHECK(data.portSources[0].kind == PlumePortSourceKind::Object);
    CHECK(data.portSources[0].name.View() == "System.Fx");
    CHECK(data.portSources[0].script == static_cast<int32>(PortHandSystemUpdate));
    CHECK(data.portSources[0].element == 0);
    CHECK(data.portSources[1].kind == PlumePortSourceKind::User);
    CHECK(data.portSources[1].name.View() == "User.Fx");
    CHECK(data.portSources[1].script == -1 && data.portSources[1].element == -1);
    CHECK(data.portSources[2].kind == PlumePortSourceKind::Object);
    CHECK(data.portSources[2].type == type);
    CHECK(data.portSources[2].name.IsEmpty());
    CHECK(data.portSources[2].script == static_cast<int32>(PortHandSpawnA));
    CHECK(data.portSources[2].element == 0);
    REQUIRE(data.emitters[0].particleUpdate.ports.Size() == 3);
    CHECK(data.emitters[0].particleUpdate.ports[0].source == 2);
    CHECK(data.emitters[0].particleUpdate.ports[1].source == 0);
    CHECK(data.emitters[0].particleUpdate.ports[2].source == 1);
    CHECK(data.systemUpdate.ports[1].source == 1);

    // User. Parameter 원소는 그 이름에 쓴 시스템 스크립트 원소의 근원도 받는다(SPort가 User.Gx에도
    // 씀 → 입자 갱신 User.Gx 읽기가 근원 0).
    SourceHand written;
    written.system[0].writes = Span<const StringView>(written.writes, 2);
    written.update[2].name = "User.Gx";
    written.update[2].mapRead = "User.Gx";
    written.update[2].sourceIndex = 0;
    const Array<uint8> writtenBytes =
        PortHandRebuild(base.bytes, written.Section(type), written.Sources());
    PlumeCompiledSystemData writtenData;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(writtenBytes.View(), writtenData)));
    REQUIRE(writtenData.emitters[0].particleUpdate.ports.Size() == 3);
    CHECK(writtenData.emitters[0].particleUpdate.ports[2].source == 0);
}

TEST(PlumeCompiler_PortSourcesCorrupt) {
    PortScriptEnv env;
    PortHandBase base(env);
    const PlumeTypeId type = env.ports.port;
    constexpr StringView both = "port sources and port bindings are not both present";
    // 구역: 한쪽만 있음·빈 구역·남는 byte·예약 칸.
    {
        const SourceHand hand;
        CHECK(PortHandRejectsBoth(base, hand.Section(type), Array<uint8>(TestAllocator()),
                                  "PortSources", both));
        CHECK(PortHandRejectsBoth(base, Array<uint8>(TestAllocator()), hand.Sources(),
                                  "PortSources", both));
        CHECK(PortHandRejectsBoth(base, hand.Section(type),
                                  PortHandSourceBytes(Span<const HandSource>()), "PortSources",
                                  "an empty section is present"));
        CHECK(PortSourceRejects(base, type, hand, "the section has bytes left over",
                                PortHandTextAlignment));
    }

    // 틀: 채움 byte·UTF-8·글 길이(첫 근원의 이름).
    {
        const SourceHand hand;
        Array<uint8> sources = hand.Sources();
        sources[PortSourceNamePaddingAt] = 1;
        CHECK(PortHandRejectsBoth(base, hand.Section(type), sources, "PortSources",
                                  "a padding byte is not zero"));
        sources = hand.Sources();
        sources[PortSourceNameAt] = PortHandBadUtf8;
        CHECK(PortHandRejectsBoth(base, hand.Section(type), sources, "PortSources",
                                  "text is not UTF-8"));
        sources = hand.Sources();
        sources[PortSourceNameLengthAt + 1] = PortHandLargeLength;
        CHECK(PortHandRejectsBoth(base, hand.Section(type), sources, "PortSources",
                                  "a length runs past the section"));
    }

    {
        SourceHand hand;
        hand.sources[1].reserved8 = 1;
        CHECK(PortSourceRejects(base, type, hand, "a reserved field is not zero"));
        hand.sources[1].reserved8 = 0;
        hand.sources[1].reserved = 1;
        CHECK(PortSourceRejects(base, type, hand, "a reserved field is not zero"));
    }

    // 근원 칸.
    {
        SourceHand hand;
        hand.sources[1].kind = PortHandUnknownSourceKind;
        CHECK(PortSourceRejects(base, type, hand, "a port source kind is unknown"));
    }

    {
        SourceHand hand;
        hand.sources[1].type = "float";
        CHECK(PortSourceRejects(base, type, hand, "a port type name is not a port class"));
        hand.sources[1].type = "PlumeNoSuchPortType";
        CHECK(PortSourceRejects(base, type, hand, "a port type name is not registered"));
    }

    {
        SourceHand hand;
        hand.sources[1].name = "System.Fx";
        CHECK(PortSourceRejects(base, type, hand, "a user port source is not a User. name"));
    }

    {
        SourceHand hand;
        hand.sources[1].script = static_cast<int32>(PortHandSystemUpdate);
        CHECK(PortSourceRejects(base, type, hand, "a user port source has an origin element"));
    }

    {
        SourceHand hand;
        hand.sources[PortHandSourceBase] = hand.sources[1];
        hand.sources[PortHandSourceBase].name = "user.fx";
        hand.sourceCount = PortHandSourceSlots;
        CHECK(PortSourceRejects(base, type, hand, "a user port source appears twice"));
    }

    {
        SourceHand hand;
        hand.sources[0].element = PortHandOutOfRangeElement;
        CHECK(PortSourceRejects(base, type, hand, "an object port source origin is out of range"));
    }

    {
        SourceHand hand;
        hand.sources[0].element = 1;
        CHECK(
            PortSourceRejects(base, type, hand, "an object port source origin is not a node port"));
    }

    {
        SourceHand hand;
        hand.sources[0].script = static_cast<int32>(PortHandSpawnA);
        CHECK(PortSourceRejects(base, type, hand,
                                "an object port source origin does not use the source"));
    }

    {
        SourceHand hand;
        hand.sources[0].name = "System.Gx";
        CHECK(PortSourceRejects(base, type, hand,
                                "an object port source name is not its origin's first map write"));
    }

    {
        SourceHand hand;
        hand.sources[0].type = "PlumeFixtureOtherPort";
        CHECK(PortSourceRejects(base, type, hand, "a port source type does not match its origin"));
    }

    // 원소와 근원.
    {
        SourceHand hand;
        hand.update[1].sourceIndex = PortHandOutOfRangeSource;
        CHECK(PortSourceRejects(base, type, hand, "a port source index is out of range"));
    }

    {
        SourceHand hand;
        hand.update[2].type = "PlumeFixtureOtherPort";
        CHECK(PortSourceRejects(base, type, hand, "a port type does not match its source"));
    }

    {
        SourceHand hand;
        hand.update[0].sourceIndex = 1;
        CHECK(PortSourceRejects(base, type, hand, "a node port does not use an object source"));
    }

    // 공유 꼴 위반: origin 칸 다름(node), 다른 이미터 slot의 입자 갱신, 공유 원소가 입자 생성에
    // 있음, origin이 입자 갱신(공유 원소가 생성)·시스템 스크립트에 있음.
    constexpr StringView shares = "a node port shares a source outside interpolated spawn";
    {
        SourceHand hand;
        hand.update[0].node = Guid{PortHandNodeHigh, 3};
        CHECK(PortSourceRejects(base, type, hand, shares));
    }

    {
        SourceHand hand;
        hand.extra[0] = PortHandNode();
        hand.extra[0].name = "B.Port";
        hand.extra[0].emitter = 1;
        hand.extra[0].source = SystemEmitterB;
        hand.extra[0].sourceIndex = 2;
        hand.extraIndex = PortHandUpdateB;
        hand.extraCount = 1;
        CHECK(PortSourceRejects(base, type, hand, shares));
    }

    {
        SourceHand hand;
        hand.extra[0] = hand.spawn[0];
        hand.extra[1] = hand.spawn[0];
        hand.extra[1].name = "A.Port2";
        hand.extraIndex = PortHandSpawnA;
        hand.extraCount = 2;
        CHECK(PortSourceRejects(base, type, hand, shares));
    }

    {
        SourceHand hand;
        hand.sources[2].script = static_cast<int32>(PortHandUpdateA);
        CHECK(PortSourceRejects(base, type, hand, shares));
    }

    {
        SourceHand hand;
        hand.update[0].sourceIndex = 0;
        CHECK(PortSourceRejects(base, type, hand, shares));
    }

    {
        SourceHand hand;
        hand.update[2].sourceIndex = 0;
        CHECK(PortSourceRejects(base, type, hand,
                                "a User. parameter port source is not that user parameter"));
    }

    {
        SourceHand hand;
        hand.update[1].sourceIndex = 2;
        CHECK(PortSourceRejects(
            base, type, hand, "a parameter port object source is not written by a system script"));
    }

    // 차례: 처음 쓰인 차례가 아님(시스템 갱신 두 원소의 번호를 바꾸고 테이블도 바꿈)·쓰이지 않는
    // 근원.
    {
        SourceHand hand;
        const HandSource first = hand.sources[0];
        hand.sources[0] = hand.sources[1];
        hand.sources[1] = first;
        hand.system[0].sourceIndex = 1;
        hand.system[1].sourceIndex = 0;
        hand.update[1].sourceIndex = 1;
        hand.update[2].sourceIndex = 0;
        CHECK(PortSourceRejects(base, type, hand,
                                "port sources are not numbered in first use order"));
    }

    {
        SourceHand hand;
        hand.sources[PortHandSourceBase] = hand.sources[1];
        hand.sources[PortHandSourceBase].name = "User.Gx";
        hand.sourceCount = PortHandSourceSlots;
        CHECK(PortSourceRejects(base, type, hand, "a port source is not used"));
    }
}

} // namespace rocks::plume_port_reader_test
