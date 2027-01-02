#include "PlumeInterpolatedSpawnLink.h"

#include "PlumeCompilerAllocator.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeCompiler/PlumeCompiledExternal.h>
#include <PlumeCompiler/PlumeCompiledPort.h>
#include <PlumeCompiler/PlumeIrBuilder.h>
#include <PlumeCompiler/PlumeIrOptimize.h>
#include <PlumeCompiler/PlumeVmBackend.h>
#include <PlumeVm/PlumeVmProgram.h>

// 보간 생성 link다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md 8.18.3절 link
// 1–5). 생성 IR 다음에 갱신 IR을 이어 한 IR을 짓는다(값 번호를 다시 매겨 옮긴다 — 최적화기 다시
// 짓기와 같은 꼴).
namespace rocks::plume_compiler_detail {

namespace {

constexpr uint32 LinkNone = NumericLimits<uint32>::Max();
constexpr uint8 LinkNoSlot = NumericLimits<uint8>::Max();
// 겹친 포트 이름에 붙이는 첫 번호다("<이름>#2" — 9.8.3절 이름 규칙).
constexpr uint32 LinkFirstPortSuffix = 2;
constexpr uint16 LinkParticleDataSet = 0;
constexpr usize LinkComponentKinds = 3;
constexpr uint32 LinkQuatComponents = 4;
// UE NiagaraQuatSLerp의 가까운 두 quat 경계다(cos 값).
constexpr float LinkQuatNearCosine = 0.9999f;

// UE ShouldInterpolateParameter의 제외 이름이다(8.18.1절 3항 — 별칭을 푼 이름과 글 그대로 비교).
constexpr StringView LinkExcludedNames[] = {
    "Engine.WorldDeltaTime",
    "Engine.DeltaTime",
    "Engine.InverseDeltaTime",
    "Engine.ExecutionCount",
    "Emitter.SpawnRate",
    "Emitter.SpawnInterval",
    "Emitter.InterpSpawnStartDt",
    "Engine.Emitter.TotalSpawnedParticles",
    "Engine.Emitter.SpawnCountScale",
    "Emitter.RandomSeed",
    "Engine.System.NumTimeSteps",
    "Engine.System.TimeStepFraction",
    "Engine.System.NumParticles",
    "Engine.System.NumEmitters",
    "Engine.Emitter.InstanceSeed",
    "Engine.System.TickCount",
    "Engine.System.RandomSeed",
};

// 행 값이 읽는 엔진 상수다(8.18.3절 link 2).
constexpr StringView LinkDeltaTimeName = "Engine.DeltaTime";
constexpr StringView LinkInverseDeltaTimeName = "Engine.InverseDeltaTime";
constexpr StringView LinkSpawnIntervalName = "Emitter.SpawnInterval";
constexpr StringView LinkStartDtName = "Emitter.InterpSpawnStartDt";
constexpr StringView LinkSpawnGroupName = "Emitter.SpawnGroup";
constexpr StringView LinkRowNames[] = {LinkDeltaTimeName, LinkInverseDeltaTimeName,
                                       LinkSpawnIntervalName, LinkStartDtName, LinkSpawnGroupName};
constexpr usize LinkRowUniformCount = sizeof(LinkRowNames) / sizeof(LinkRowNames[0]);
// LinkRowNames 안 자리다(rowUniforms 번호).
constexpr usize LinkRowDeltaTime = 0;
constexpr usize LinkRowInverseDeltaTime = 1;
constexpr usize LinkRowSpawnInterval = 2;
constexpr usize LinkRowStartDt = 3;
constexpr usize LinkRowSpawnGroup = 4;
static_assert(LinkRowSpawnGroup + 1 == LinkRowUniformCount);

// 한쪽 입력(생성·갱신)의 옮김 표다.
struct LinkSide {
    explicit LinkSide(const PlumeCompiledScript& source, Allocator& allocator) noexcept
        : script(source), slotUniform(allocator), slotComponent(allocator), slotLink(allocator),
          externals(allocator), scopes(allocator), values(allocator), ports(allocator) {
    }

    const PlumeCompiledScript& script;
    // 입력 IR uniform slot → 합친 uniform 번호(link 자리면 LinkNone)·성분·link 자리 종류.
    Array<uint32> slotUniform;
    Array<uint32> slotComponent;
    Array<uint8> slotLink;
    // 입력 외부 함수·통계 scope 번호 → 결과 번호.
    Array<uint32> externals;
    Array<uint32> scopes;
    // 입력 명령 번호 → 결과 값.
    Array<PlumeIrValue> values;
    // 입력 포트 원소 번호 → 합친 원소 번호(9.8.7절).
    Array<uint16> ports;
    // 이벤트 데이터셋(1 이상) 번호에 더할 값이다(생성 0, 갱신은 생성 이벤트 데이터셋 수 —
    // 08.21.3절 보간 생성 link).
    uint16 eventDataSetOffset = 0;
};

// 행 값이다(8.18.3절 link 2).
struct LinkRow {
    PlumeIrValue index;
    PlumeIrValue spawnTime;
    PlumeIrValue updateTime;
    PlumeIrValue invSpawnTime;
    PlumeIrValue invUpdateTime;
    PlumeIrValue spawnInterp;
    PlumeIrValue spawnInterval;
    PlumeIrValue startDt;
    PlumeIrValue spawnGroup;
};

struct LinkState {
    explicit LinkState(Allocator& allocator) noexcept
        : uniforms(allocator), sources(allocator), slotTypes(allocator), previous(allocator),
          spawnReads(allocator), externals(allocator), scopes(allocator), ports(allocator),
          compiledExternals(allocator), outputs(allocator) {
    }

    PlumeIrBuilder builder;
    // 합친 uniform 표(결과 uniforms·uniformSources)와 결과 IR slot 형.
    Array<PlumeCompiledUniform> uniforms;
    Array<PlumeUniformSource> sources;
    Array<PlumeIrType> slotTypes;
    // 합친 uniform → 이전 값 uniform 번호(보간 대상이 아니면 LinkNone).
    Array<uint32> previous;
    // 합친 uniform을 생성 IR이 읽는가.
    Array<bool> spawnReads;
    // 결과 외부 함수·통계 scope 선언(처음 나온 입력의 보기 — 입력 스크립트가 사는 동안 유효).
    Array<PlumeIrExternal> externals;
    Array<StringView> scopes;
    // 합친 포트 원소·외부 함수 선언 테이블이다(결과 ports·externals — 9.8.7절).
    Array<PlumeCompiledPort> ports;
    Array<PlumeCompiledExternal> compiledExternals;
    // 생성 IR 데이터셋 0 출력 값(성분 종류마다 outputBase부터 outputCount개)과 압축 마스크.
    Array<PlumeIrValue> outputs;
    usize outputBase[LinkComponentKinds] = {};
    usize outputCount[LinkComponentKinds] = {};
    PlumeIrValue spawnMask;
    // 행 값이 읽는 엔진 uniform(LinkRowNames 차례의 합친 번호).
    uint32 rowUniforms[LinkRowUniformCount] = {};
    LinkRow row;
    int32 deltaTimeIndex = -1;
    int32 inverseDeltaTimeIndex = -1;
};

// 데이터셋 0 kind 성분 component의 생성 출력 자리다(범위 밖이면 nullptr).
PlumeIrValue* LinkOutput(LinkState& state, PlumeVmComponentKind kind, uint32 component) noexcept {
    const usize kindIndex = static_cast<usize>(kind);
    if (kindIndex >= LinkComponentKinds || component >= state.outputCount[kindIndex]) {
        return nullptr;
    }

    return &state.outputs[state.outputBase[kindIndex] + component];
}

int32 LinkEngineIndex(StringView name) noexcept {
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
    return constant == nullptr ? -1 : static_cast<int32>(constant - PlumeEngineConstants().Data());
}

bool LinkSameSource(const PlumeUniformSource& left, const PlumeUniformSource& right) noexcept {
    return left.kind == right.kind && left.index == right.index && left.emitter == right.emitter &&
           left.previous == right.previous;
}

bool LinkSameTypes(Span<const PlumeIrType> left, Span<const PlumeIrType> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 합친 uniform의 성분 형이다(결과 IR 선언).
Span<const PlumeIrType> LinkSlotTypes(const PlumeIrScript& script,
                                      const PlumeCompiledUniform& uniform) noexcept {
    return script.Uniforms().Slice(uniform.firstSlot, uniform.slotCount);
}

// 보간 대상 타입인가(UE ShouldInterpolateParameter — float 계열, matrix 아님).
bool LinkInterpolatedType(PlumeTypeId type) noexcept {
    return type == PlumeTypes::Float || type == PlumeTypes::Vec2 || type == PlumeTypes::Vec3 ||
           type == PlumeTypes::Vec4 || type == PlumeTypes::Color || type == PlumeTypes::Quat ||
           type == PlumeTypes::Position;
}

// 보간 대상 uniform인가(8.18.3절 보간 대상 — 근원
// Engine·User·InstanceAttribute·Collection(12.11.5절 PUD532 — UE ShouldInterpolateParameter), 제외
// 이름 아님).
bool LinkInterpolates(const PlumeCompiledUniform& uniform,
                      const PlumeUniformSource& source) noexcept {
    const bool external = source.kind == PlumeUniformSourceKind::Engine ||
                          source.kind == PlumeUniformSourceKind::User ||
                          source.kind == PlumeUniformSourceKind::InstanceAttribute ||
                          source.kind == PlumeUniformSourceKind::Collection;
    if (!external || source.previous || !LinkInterpolatedType(uniform.type)) {
        return false;
    }

    for (const StringView excluded : LinkExcludedNames) {
        if (EqualsIgnoringAsciiCase(uniform.name.View(), excluded)) {
            return false;
        }
    }

    return true;
}

// uniform 하나를 합친 표에 넣고 번호를 돌려준다. (이름, 타입, 근원)이 같으면 그 번호다. 이름이
// 같고 타입·근원·slot 형 중 하나라도 다르면 InvalidArgument(link 입력 결함 — 한 스크립트에 같은
// 이름 uniform이 둘이면 읽기가 거부한다)다. 새 uniform은 성분마다 결과 IR slot을 선언한다.
Result<uint32> LinkMerge(LinkState& state, StringView name, PlumeTypeId type,
                         const PlumeUniformSource& source, Span<const PlumeIrType> types,
                         Span<const uint8> defaultValue) noexcept {
    using Out = Result<uint32>;
    for (usize index = 0; index < state.uniforms.Size(); ++index) {
        const PlumeCompiledUniform& earlier = state.uniforms[index];
        if (!NameTextEquals(earlier.name.View(), name)) {
            continue;
        }

        if (earlier.type != type || !LinkSameSource(state.sources[index], source) ||
            !LinkSameTypes(state.slotTypes.View().Slice(earlier.firstSlot, earlier.slotCount),
                           types)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        return Out::Success(static_cast<uint32>(index));
    }

    if (types.IsEmpty()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    PlumeCompiledUniform uniform(detail::PlumeCompilerAllocator());
    uniform.type = type;
    uniform.slotCount = static_cast<uint32>(types.Size());
    for (usize component = 0; component < types.Size(); ++component) {
        const uint32 slot = state.builder.AddUniform(types[component]);
        if (component == 0) {
            uniform.firstSlot = slot;
        }

        if (!state.slotTypes.TryPushBack(types[component])) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!uniform.name.TryAppend(name) || !uniform.defaultValue.TryAppend(defaultValue) ||
        !state.uniforms.TryPushBack(Move(uniform)) || !state.sources.TryPushBack(source)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(static_cast<uint32>(state.uniforms.Size() - 1));
}

// 한쪽 입력의 uniform을 합치고 slot 표를 채운다.
Result<void> LinkMapUniforms(LinkState& state, LinkSide& side) noexcept {
    const PlumeCompiledScript& script = side.script;
    const usize slots = script.ir.Uniforms().Size();
    if (script.uniformSources.Size() != script.uniforms.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!side.slotUniform.TryResize(slots) || !side.slotComponent.TryResize(slots) ||
        !side.slotLink.TryResize(slots)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize slot = 0; slot < slots; ++slot) {
        side.slotUniform[slot] = LinkNone;
        side.slotComponent[slot] = 0;
        side.slotLink[slot] = LinkNoSlot;
    }

    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        const PlumeCompiledUniform& uniform = script.uniforms[index];
        if (uniform.slotCount == 0 || uniform.firstSlot > slots ||
            uniform.slotCount > slots - uniform.firstSlot) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint8 link = LinkNoSlot;
        for (const PlumeLinkSlotEntry& entry : script.linkSlots) {
            if (entry.uniform == index) {
                link = static_cast<uint8>(entry.kind);
            }
        }

        if (link != LinkNoSlot) {
            if (uniform.slotCount != 1) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            side.slotLink[uniform.firstSlot] = link;
            continue;
        }

        auto merged =
            LinkMerge(state, uniform.name.View(), uniform.type, script.uniformSources[index],
                      LinkSlotTypes(script.ir, uniform), uniform.defaultValue.View());
        if (!merged) {
            return Result<void>::Failure(merged.Error());
        }

        for (uint32 component = 0; component < uniform.slotCount; ++component) {
            side.slotUniform[uniform.firstSlot + component] = merged.Value();
            side.slotComponent[uniform.firstSlot + component] = component;
        }
    }

    return Result<void>::Success();
}

// 행 값이 읽는 엔진 uniform 번호다(합친 표에 없으면 더한다 — 근원은 이 이미터의 엔진 값).
Result<uint32> LinkEngineUniform(LinkState& state, StringView name, int32 emitter) noexcept {
    const int32 index = LinkEngineIndex(name);
    if (index < 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 타입은 엔진 상수 표의 것이다(행 값은 float 넷과 int 하나 — 그 밖이면 결함).
    auto constantType = PlumeEngineConstantType(PlumeEngineConstants()[static_cast<usize>(index)]);
    if (!constantType) {
        const ErrorCode error = constantType.Error();
        return Result<uint32>::Failure(error == ErrorCode::OutOfMemory ||
                                               error == ErrorCode::CapacityExceeded
                                           ? error
                                           : ErrorCode::InvalidArgument);
    }

    const PlumeTypeId typeId = constantType.Value();
    if (typeId != PlumeTypes::Int && typeId != PlumeTypes::Float) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeIrType type = typeId == PlumeTypes::Int ? PlumeIrType::Int : PlumeIrType::Float;
    const PlumeUniformSource source{PlumeUniformSourceKind::Engine, index, emitter, false};
    return LinkMerge(state, name, typeId, source, Span<const PlumeIrType>(&type, 1),
                     Span<const uint8>());
}

// 생성 IR이 읽는 보간 대상 uniform마다 이전 값 uniform(PREV_ 이름, previous 근원)을 더한다.
Result<void> LinkAddPrevious(LinkState& state, const LinkSide& spawn) noexcept {
    const usize merged = state.uniforms.Size();
    if (!state.spawnReads.TryResize(merged)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (bool& read : state.spawnReads) {
        read = false;
    }

    for (const PlumeIrInstruction& instruction : spawn.script.ir.Instructions()) {
        if (instruction.kind == PlumeIrKind::Uniform &&
            instruction.immediate < spawn.slotUniform.Size() &&
            spawn.slotUniform[instruction.immediate] != LinkNone) {
            state.spawnReads[spawn.slotUniform[instruction.immediate]] = true;
        }
    }

    for (usize index = 0; index < merged; ++index) {
        if (!state.previous.TryPushBack(LinkNone)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < merged; ++index) {
        if (!state.spawnReads[index] ||
            !LinkInterpolates(state.uniforms[index], state.sources[index])) {
            continue;
        }

        if (state.uniforms[index].type == PlumeTypes::Quat &&
            state.uniforms[index].slotCount != LinkQuatComponents) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        StringBuilder<> name(detail::PlumeCompilerAllocator());
        if (!name.TryAppend(PlumePreviousUniformPrefix) ||
            !name.TryAppend(state.uniforms[index].name.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 이전 값 slot 형은 짝 slot 형 그대로다.
        Array<PlumeIrType> types(detail::PlumeCompilerAllocator());
        const uint32 firstSlot = state.uniforms[index].firstSlot;
        for (uint32 component = 0; component < state.uniforms[index].slotCount; ++component) {
            if (!types.TryPushBack(state.slotTypes[firstSlot + component])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        PlumeUniformSource source = state.sources[index];
        source.previous = true;
        auto added = LinkMerge(state, name.View(), state.uniforms[index].type, source, types.View(),
                               Span<const uint8>());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        state.previous[index] = added.Value();
        if (!state.previous.TryPushBack(LinkNone)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 같은 근원인가(9.8.3절 — Node는 owner·script·판·emitter·node·sourceEmitter, Parameter는 mapRead
// 글(대소문자 구별)과 타입). 타입이 다른 같은 이름 Parameter는 따로 두고 합성의 User·이름공간
// 대조가 TypeMismatch를 낸다(9.8.8절).
// 두 이름의 글이 byte로 같은가(Name 비교는 ASCII 대소문자를 무시한다).
bool LinkSameText(Name left, Name right, NamePool& names) noexcept {
    auto leftText = names.Acquire(left);
    auto rightText = names.Acquire(right);
    return leftText && rightText && leftText.Value().View() == rightText.Value().View();
}

bool LinkSamePort(const PlumeCompiledPort& left, const PlumeCompiledPort& right,
                  NamePool& names) noexcept {
    if (left.kind != right.kind || left.type != right.type) {
        return false;
    }

    if (left.kind == PlumeCompiledPortKind::Parameter) {
        return LinkSameText(left.mapRead, right.mapRead, names);
    }

    return left.owner == right.owner && left.script == right.script &&
           left.scriptVersion == right.scriptVersion && left.emitter == right.emitter &&
           left.node == right.node && left.sourceEmitter == right.sourceEmitter;
}

// 끝의 "#<숫자>"를 뗀 기본 이름이다(없으면 그대로).
StringView LinkPortBaseName(StringView name) noexcept {
    const char* text = name.Data();
    usize digits = name.ByteCount();
    while (digits > 0 && text[digits - 1] >= '0' && text[digits - 1] <= '9') {
        --digits;
    }

    if (digits == name.ByteCount() || digits == 0 || text[digits - 1] != '#') {
        return name;
    }

    return name.SliceBytes(0, digits - 1);
}

// 합친 테이블 안 이름이 겹치는가(Name 비교는 ASCII 대소문자 무시 — 9.8.3절 이름 규칙).
bool LinkPortNameTaken(const LinkState& state, Name name) noexcept {
    for (const PlumeCompiledPort& port : state.ports) {
        if (port.name == name) {
            return true;
        }
    }

    return false;
}

// 원소를 옮겨 담는다(mapWrites는 keepWrites일 때만 — 갱신 쪽은 버린다, 9.8.4절).
Result<void> LinkAppendPort(LinkState& state, const PlumeCompiledPort& from, Name name,
                            bool keepWrites) noexcept {
    if (state.ports.Size() >= PlumeMaxScriptPorts) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    PlumeCompiledPort port(detail::PlumeCompilerAllocator());
    port.name = name;
    port.type = from.type;
    port.kind = from.kind;
    port.owner = from.owner;
    port.script = from.script;
    port.scriptVersion = from.scriptVersion;
    port.emitter = from.emitter;
    port.node = from.node;
    port.mapRead = from.mapRead;
    port.sourceEmitter = from.sourceEmitter;
    if ((keepWrites && !port.mapWrites.TryAppend(from.mapWrites.View())) ||
        !state.ports.TryPushBack(Move(port))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 생성 쪽 테이블을 그대로 두고 갱신 쪽 원소를 같은 근원으로 합친다(9.8.7절). 갱신 쪽에만 있는
// 원소는 뒤에 붙고 이름이 겹치면 처음 비는 "<이름>#n"(n은 2부터)이다.
Result<void> LinkMergePorts(LinkState& state, LinkSide& spawn, LinkSide& update,
                            NamePool& names) noexcept {
    for (const PlumeCompiledPort& port : spawn.script.ports) {
        if (auto added = LinkAppendPort(state, port, port.name, true); !added) {
            return added;
        }

        if (!spawn.ports.TryPushBack(static_cast<uint16>(state.ports.Size() - 1))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const usize spawnCount = state.ports.Size();
    for (const PlumeCompiledPort& port : update.script.ports) {
        usize found = state.ports.Size();
        for (usize index = 0; index < spawnCount && found == state.ports.Size(); ++index) {
            if (LinkSamePort(state.ports[index], port, names)) {
                found = index;
            }
        }

        if (found == state.ports.Size()) {
            Name name = port.name;
            if (LinkPortNameTaken(state, name)) {
                auto base = names.Acquire(port.name);
                if (!base) {
                    return Result<void>::Failure(base.Error());
                }

                // 갱신 쪽 이름이 번역기가 붙인 "#n"(숫자만)으로 끝나면 그 앞을 기본 이름으로 본다
                // (번역기 규칙과 같은 꼴 — 기본 이름에 처음 비는 번호).
                const StringView baseView = LinkPortBaseName(base.Value().View());

                StringBuilder text(detail::PlumeCompilerAllocator());
                for (uint32 suffix = LinkFirstPortSuffix; LinkPortNameTaken(state, name);
                     ++suffix) {
                    text.Clear();
                    if (!text.TryAppendFormat("{}#{}", baseView, suffix)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    auto interned = names.TryIntern(text.View());
                    if (!interned) {
                        return Result<void>::Failure(interned.Error());
                    }

                    name = interned.Value();
                }
            }

            if (auto added = LinkAppendPort(state, port, name, false); !added) {
                return added;
            }
        }

        if (!update.ports.TryPushBack(static_cast<uint16>(found))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// specifier 값 목록이 같은가(key·값 글을 byte로 — 9.8.6절 선언 열쇠).
bool LinkSameSpecifiers(Span<const PlumePortSpecifierValue> left,
                        Span<const PlumePortSpecifierValue> right, NamePool& names) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!LinkSameText(left[index].key, right[index].key, names) ||
            !LinkSameText(left[index].value, right[index].value, names)) {
            return false;
        }
    }

    return true;
}

// 두 가변 핀 목록이 (이름 글, 타입) 차례까지 같은가다(12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.3절).
bool LinkSameVariadic(Span<const PlumeCompiledVariadicName> left,
                      Span<const PlumeCompiledVariadicName> right, NamePool& names) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].type != right[index].type ||
            !LinkSameText(left[index].name, right[index].name, names)) {
            return false;
        }
    }

    return true;
}

// 외부 함수·통계 scope 선언을 합친다(같은 선언은 한 번).
Result<void> LinkMapDeclarations(LinkState& state, LinkSide& side, NamePool& names) noexcept {
    const PlumeIrScript& ir = side.script.ir;
    if (side.script.externals.Size() != ir.ExternalCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < ir.ExternalCount(); ++index) {
        const PlumeIrExternal declared = ir.External(index);
        const PlumeCompiledExternal& compiled = side.script.externals[index];
        if (declared.portSlot >= side.ports.Size() || compiled.port != declared.portSlot) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint16 slot = side.ports[declared.portSlot];
        uint32 found = LinkNone;
        for (usize earlier = 0; earlier < state.externals.Size() && found == LinkNone; ++earlier) {
            const PlumeIrExternal& other = state.externals[earlier];
            const PlumeCompiledExternal& otherCompiled = state.compiledExternals[earlier];
            if (otherCompiled.port == slot && other.name == declared.name &&
                other.flags == declared.flags && LinkSameTypes(other.inputs, declared.inputs) &&
                LinkSameTypes(other.outputs, declared.outputs) &&
                otherCompiled.functionVersion == compiled.functionVersion &&
                LinkSameSpecifiers(otherCompiled.specifiers.View(), compiled.specifiers.View(),
                                   names) &&
                LinkSameVariadic(otherCompiled.variadicInputs.View(),
                                 compiled.variadicInputs.View(), names) &&
                LinkSameVariadic(otherCompiled.variadicOutputs.View(),
                                 compiled.variadicOutputs.View(), names)) {
                found = static_cast<uint32>(earlier);
            }
        }

        if (found == LinkNone) {
            if (state.externals.Size() >= PlumeVmMaxExternals) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            found = state.builder.AddExternal(slot, declared.name, declared.inputs,
                                              declared.outputs, declared.flags);
            PlumeCompiledExternal copy(detail::PlumeCompilerAllocator());
            copy.port = slot;
            copy.function = compiled.function;
            copy.functionVersion = compiled.functionVersion;
            if (!copy.specifiers.TryAppend(compiled.specifiers.View()) ||
                !copy.variadicInputs.TryAppend(compiled.variadicInputs.View()) ||
                !copy.variadicOutputs.TryAppend(compiled.variadicOutputs.View()) ||
                !state.externals.TryPushBack(declared) ||
                !state.compiledExternals.TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!side.externals.TryPushBack(found)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < ir.StatScopeCount(); ++index) {
        const StringView scope = ir.StatScope(index);
        uint32 found = LinkNone;
        for (usize earlier = 0; earlier < state.scopes.Size() && found == LinkNone; ++earlier) {
            if (state.scopes[earlier] == scope) {
                found = static_cast<uint32>(earlier);
            }
        }

        if (found == LinkNone) {
            found = state.builder.AddStatScope(scope);
            if (!state.scopes.TryPushBack(scope)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!side.scopes.TryPushBack(found)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

PlumeIrValue LinkUniformValue(LinkState& state, uint32 merged, uint32 component) noexcept {
    return state.builder.Uniform(state.uniforms[merged].firstSlot + component);
}

// 행 값을 만든다(8.18.1절 3항 표 — Interpolation은 행 번호, RunUpdateScript는 0). 곱은 더하기와
// 따로이고(UE 식 그대로) 나누기는 div다.
void LinkBuildRow(LinkState& state, PlumeInterpolatedSpawnMode mode) noexcept {
    const uint32* uniforms = state.rowUniforms;
    PlumeIrBuilder& ir = state.builder;
    const PlumeIrValue deltaTime = LinkUniformValue(state, uniforms[LinkRowDeltaTime], 0);
    const PlumeIrValue inverseDeltaTime =
        LinkUniformValue(state, uniforms[LinkRowInverseDeltaTime], 0);
    LinkRow& row = state.row;
    row.spawnInterval = LinkUniformValue(state, uniforms[LinkRowSpawnInterval], 0);
    row.startDt = LinkUniformValue(state, uniforms[LinkRowStartDt], 0);
    row.spawnGroup = LinkUniformValue(state, uniforms[LinkRowSpawnGroup], 0);
    const PlumeIrValue one = ir.ConstantFloat(1.0f);
    if (mode == PlumeInterpolatedSpawnMode::Interpolation) {
        row.index = ir.ExecIndex();
        const PlumeIrValue index = ir.Compute(PlumeVmOp::I2F, {row.index});
        row.spawnTime = ir.Compute(
            PlumeVmOp::Add, {row.startDt, ir.Compute(PlumeVmOp::Mul, {row.spawnInterval, index})});
    } else {
        row.index = ir.ConstantInt(0);
        row.spawnTime = ir.Compute(PlumeVmOp::Sub, {deltaTime, row.startDt});
    }

    row.updateTime = ir.Compute(PlumeVmOp::Sub, {deltaTime, row.spawnTime});
    row.invSpawnTime = ir.Compute(PlumeVmOp::Div, {one, row.spawnTime});
    row.invUpdateTime = ir.Compute(PlumeVmOp::Div, {one, row.updateTime});
    row.spawnInterp = ir.Compute(PlumeVmOp::Mul, {row.spawnTime, inverseDeltaTime});
}

// link 자리 값이다. 생성 쪽에 없는 자리(SpawnAlive)·갱신 쪽에 없는 자리는 무효 값(결함)이다.
PlumeIrValue LinkRowSlotValue(LinkState& state, PlumeLinkSlot kind, bool spawn) noexcept {
    const LinkRow& row = state.row;
    switch (kind) {
    case PlumeLinkSlot::SpawnInterp:
        return row.spawnInterp;
    case PlumeLinkSlot::InterpSpawnIndex:
        return spawn ? row.index : PlumeIrValue{};
    case PlumeLinkSlot::SpawnTime:
        return spawn ? row.spawnTime : PlumeIrValue{};
    case PlumeLinkSlot::UpdateTime:
        return spawn ? row.updateTime : PlumeIrValue{};
    case PlumeLinkSlot::InvSpawnTime:
        return spawn ? row.invSpawnTime : PlumeIrValue{};
    case PlumeLinkSlot::InvUpdateTime:
        return spawn ? row.invUpdateTime : PlumeIrValue{};
    case PlumeLinkSlot::SpawnInterval:
        return spawn ? row.spawnInterval : PlumeIrValue{};
    case PlumeLinkSlot::InterpSpawnStartDt:
        return spawn ? row.startDt : PlumeIrValue{};
    case PlumeLinkSlot::SpawnGroup:
        return spawn ? row.spawnGroup : PlumeIrValue{};
    case PlumeLinkSlot::SpawnAlive:
        if (spawn) {
            return PlumeIrValue{};
        }

        return state.spawnMask.IsValid() ? state.spawnMask : state.builder.ConstantBool(true);
    }

    return PlumeIrValue{};
}

// 보간 값이다: 성분마다 lerp(이전, 지금, SpawnInterp), quat은 UE NiagaraQuatSLerp(8.18.3절).
PlumeIrValue LinkInterpolated(LinkState& state, uint32 merged, uint32 component) noexcept {
    PlumeIrBuilder& ir = state.builder;
    const uint32 previous = state.previous[merged];
    const PlumeIrValue t = state.row.spawnInterp;
    if (state.uniforms[merged].type != PlumeTypes::Quat) {
        return ir.Compute(PlumeVmOp::Lerp, {LinkUniformValue(state, previous, component),
                                            LinkUniformValue(state, merged, component), t});
    }

    // RawCosom = dot(이전, 지금)(성분 차례 합).
    PlumeIrValue raw;
    for (uint32 index = 0; index < LinkQuatComponents; ++index) {
        const PlumeIrValue product =
            ir.Compute(PlumeVmOp::Mul, {LinkUniformValue(state, previous, index),
                                        LinkUniformValue(state, merged, index)});
        raw = index == 0 ? product : ir.Compute(PlumeVmOp::Add, {raw, product});
    }

    const PlumeIrValue one = ir.ConstantFloat(1.0f);
    const PlumeIrValue cosine = ir.Compute(PlumeVmOp::Abs, {raw});
    const PlumeIrValue far =
        ir.Compute(PlumeVmOp::CmpLt, {cosine, ir.ConstantFloat(LinkQuatNearCosine)});
    const PlumeIrValue omega = ir.Compute(PlumeVmOp::Acos, {cosine});
    const PlumeIrValue invSin =
        ir.Compute(PlumeVmOp::Div, {one, ir.Compute(PlumeVmOp::Sin, {omega})});
    const PlumeIrValue rest = ir.Compute(PlumeVmOp::Sub, {one, t});
    const PlumeIrValue farScale0 = ir.Compute(
        PlumeVmOp::Mul,
        {ir.Compute(PlumeVmOp::Sin, {ir.Compute(PlumeVmOp::Mul, {rest, omega})}), invSin});
    const PlumeIrValue farScale1 =
        ir.Compute(PlumeVmOp::Mul,
                   {ir.Compute(PlumeVmOp::Sin, {ir.Compute(PlumeVmOp::Mul, {t, omega})}), invSin});
    const PlumeIrValue scale0 = ir.Compute(PlumeVmOp::Select, {far, farScale0, rest});
    const PlumeIrValue nearScale1 = ir.Compute(PlumeVmOp::Select, {far, farScale1, t});
    // RawCosom >= 0이면 그대로, 아니면 부호를 바꾼다.
    const PlumeIrValue negative = ir.Compute(PlumeVmOp::CmpLt, {raw, ir.ConstantFloat(0.0f)});
    const PlumeIrValue scale1 = ir.Compute(
        PlumeVmOp::Select, {negative, ir.Compute(PlumeVmOp::Neg, {nearScale1}), nearScale1});
    return ir.Compute(
        PlumeVmOp::Add,
        {ir.Compute(PlumeVmOp::Mul, {scale0, LinkUniformValue(state, previous, component)}),
         ir.Compute(PlumeVmOp::Mul, {scale1, LinkUniformValue(state, merged, component)})});
}

// 입력 데이터셋 번호의 결과 번호다(0은 그대로, 이벤트 데이터셋은 그 쪽 offset을 더한다).
uint16 LinkDataSet(const LinkSide& side, uint16 dataSet) noexcept {
    return dataSet == LinkParticleDataSet ? dataSet
                                          : static_cast<uint16>(dataSet + side.eventDataSetOffset);
}

// 일반 명령 하나를 옮긴다(피연산자는 옮긴 값 — 최적화기 OptimizeCopy와 같은 꼴). 효과 명령의
// 데이터셋 0 처리·Uniform·Input은 호출자가 먼저 한다. 이벤트 데이터셋 효과는 번호만 바꿔 옮긴다.
PlumeIrValue LinkCopy(LinkState& state, const LinkSide& side,
                      const PlumeIrInstruction& instruction) noexcept {
    PlumeIrBuilder& ir = state.builder;
    const uint16 dataSet = LinkDataSet(side, instruction.dataSet);
    const Span<const PlumeIrValue> source = side.script.ir.Operands(instruction);
    PlumeIrValue mapped[PlumeIrMaxExternalArity];
    for (usize operand = 0; operand < source.Size() && operand < PlumeIrMaxExternalArity;
         ++operand) {
        mapped[operand] = side.values[source[operand].index];
    }

    const PlumeIrValue first = source.IsEmpty() ? PlumeIrValue{} : mapped[0];
    switch (instruction.kind) {
    case PlumeIrKind::Constant:
        return ir.Constant(instruction.type, instruction.immediate);
    case PlumeIrKind::Compute:
        return ir.Compute(instruction.op, Span<const PlumeIrValue>(mapped, source.Size()));
    case PlumeIrKind::ExecIndex:
        return ir.ExecIndex();
    case PlumeIrKind::ExternalCall:
        return ir.ExternalCall(side.externals[instruction.immediate],
                               Span<const PlumeIrValue>(mapped, source.Size()));
    case PlumeIrKind::AcquireId:
        return ir.AcquireId(dataSet);
    case PlumeIrKind::Project:
        return ir.Project(first, instruction.immediate);
    case PlumeIrKind::AcquireIndex:
        ir.AcquireIndex(dataSet, first);
        return {};
    case PlumeIrKind::Output:
        ir.Output(dataSet, instruction.componentKind, static_cast<uint16>(instruction.immediate),
                  first);
        return {};
    case PlumeIrKind::UpdateId:
        ir.UpdateId(dataSet, first);
        return {};
    case PlumeIrKind::EnterStat:
        ir.EnterStat(side.scopes[instruction.immediate]);
        return {};
    case PlumeIrKind::ExitStat:
        ir.ExitStat();
        return {};
    case PlumeIrKind::Uniform:
    case PlumeIrKind::Input:
        break;
    }

    return {};
}

// 생성 IR을 옮긴다(8.18.3절 link 3). 결함이면 InvalidArgument다.
Result<void> LinkSpawn(LinkState& state, LinkSide& side) noexcept {
    const Span<const PlumeIrInstruction> instructions = side.script.ir.Instructions();
    if (!side.values.TryResize(instructions.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < instructions.Size(); ++index) {
        const PlumeIrInstruction& instruction = instructions[index];
        const Span<const PlumeIrValue> operands = side.script.ir.Operands(instruction);
        PlumeIrValue value;
        switch (instruction.kind) {
        case PlumeIrKind::Uniform: {
            const uint32 slot = instruction.immediate;
            if (slot >= side.slotUniform.Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const uint32 merged = side.slotUniform[slot];
            if (merged == LinkNone) {
                value = side.slotLink[slot] == LinkNoSlot
                            ? PlumeIrValue{}
                            : LinkRowSlotValue(
                                  state, static_cast<PlumeLinkSlot>(side.slotLink[slot]), true);
            } else if (state.previous[merged] != LinkNone) {
                value = LinkInterpolated(state, merged, side.slotComponent[slot]);
            } else {
                value = LinkUniformValue(state, merged, side.slotComponent[slot]);
            }

            if (!value.IsValid()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            break;
        }
        case PlumeIrKind::Input:
            // 생성은 데이터셋 0을 읽지 않는다(binding 입력이 없다).
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        case PlumeIrKind::Output: {
            // 이벤트 출력은 버리지 않고 차례대로 둔다(데이터셋 0 효과만 갱신 부분으로 넘긴다 —
            // 08.21.3절).
            if (instruction.dataSet != LinkParticleDataSet) {
                value = LinkCopy(state, side, instruction);
                break;
            }

            PlumeIrValue* output =
                LinkOutput(state, instruction.componentKind, instruction.immediate);
            if (output == nullptr || operands.Size() != 1) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            *output = side.values[operands[0].index];
            break;
        }
        case PlumeIrKind::AcquireIndex:
            if (instruction.dataSet != LinkParticleDataSet) {
                value = LinkCopy(state, side, instruction);
                break;
            }

            if (operands.Size() != 1) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            state.spawnMask = side.values[operands[0].index];
            break;
        case PlumeIrKind::UpdateId:
            // 갱신 부분 끝의 UpdateId가 결과의 것이다.
            break;
        default:
            value = LinkCopy(state, side, instruction);
            break;
        }

        side.values[index] = value;
    }

    return Result<void>::Success();
}

// 갱신 IR을 옮긴다(8.18.3절 link 4). 결함이면 InvalidArgument다.
Result<void> LinkUpdate(LinkState& state, LinkSide& side) noexcept {
    const Span<const PlumeIrInstruction> instructions = side.script.ir.Instructions();
    if (!side.values.TryResize(instructions.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < instructions.Size(); ++index) {
        const PlumeIrInstruction& instruction = instructions[index];
        PlumeIrValue value;
        if (instruction.kind == PlumeIrKind::Uniform) {
            const uint32 slot = instruction.immediate;
            if (slot >= side.slotUniform.Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const uint32 merged = side.slotUniform[slot];
            if (merged == LinkNone) {
                value = side.slotLink[slot] == LinkNoSlot
                            ? PlumeIrValue{}
                            : LinkRowSlotValue(
                                  state, static_cast<PlumeLinkSlot>(side.slotLink[slot]), false);
            } else {
                const PlumeUniformSource& source = state.sources[merged];
                const bool engine =
                    source.kind == PlumeUniformSourceKind::Engine && !source.previous;
                if (engine && source.index == state.deltaTimeIndex) {
                    value = state.row.updateTime;
                } else if (engine && source.index == state.inverseDeltaTimeIndex) {
                    value = state.row.invUpdateTime;
                } else {
                    value = LinkUniformValue(state, merged, side.slotComponent[slot]);
                }
            }

            if (!value.IsValid()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        } else if (instruction.kind == PlumeIrKind::Input) {
            // 데이터셋 0 읽기는 생성이 쓴 같은 열 값이다(쓰기 전 값 — half 반올림 없음).
            const PlumeIrValue* output =
                LinkOutput(state, instruction.componentKind, instruction.immediate);
            if (instruction.dataSet != LinkParticleDataSet || instruction.noAdvance ||
                output == nullptr || !output->IsValid() ||
                state.builder.TypeOf(*output) != instruction.type) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            value = *output;
        } else {
            value = LinkCopy(state, side, instruction);
        }

        side.values[index] = value;
    }

    return Result<void>::Success();
}

// 두 입력의 데이터셋 0 layout을 확인하고 결과 데이터셋을 선언한다(입력 열 없음). 이어서 생성
// 이벤트 데이터셋 1..a를 그대로, 갱신 이벤트 데이터셋 k를 a + k로 선언한다(08.21.3절 — 이벤트
// 데이터셋은 출력만 있다). 합이 PlumeVmMaxDataSets를 넘으면 CapacityExceeded다.
Result<void> LinkDeclareDataSet(LinkState& state, LinkSide& spawnSide,
                                LinkSide& updateSide) noexcept {
    const PlumeIrScript& spawn = spawnSide.script.ir;
    const PlumeIrScript& update = updateSide.script.ir;
    if (spawn.DataSets().IsEmpty() || update.DataSets().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize events = (spawn.DataSets().Size() - 1) + (update.DataSets().Size() - 1);
    if (events + 1 > PlumeVmMaxDataSets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const PlumeVmDataSetLayout& left = spawn.DataSets()[0];
    const PlumeVmDataSetLayout& right = update.DataSets()[0];
    PlumeVmDataSetLayout layout;
    for (usize kind = 0; kind < LinkComponentKinds; ++kind) {
        if (left.inputs[kind] != right.inputs[kind] || left.outputs[kind] != right.outputs[kind]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        layout.outputs[kind] = left.outputs[kind];
        state.outputBase[kind] = state.outputs.Size();
        state.outputCount[kind] = left.outputs[kind];
        if (!state.outputs.TryResize(state.outputs.Size() + left.outputs[kind])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (PlumeIrValue& value : state.outputs) {
        value = PlumeIrValue{};
    }

    state.builder.AddDataSet(layout);
    updateSide.eventDataSetOffset = static_cast<uint16>(spawn.DataSets().Size() - 1);
    for (const PlumeIrScript* script : {&spawn, &update}) {
        for (usize dataSet = 1; dataSet < script->DataSets().Size(); ++dataSet) {
            const PlumeVmDataSetLayout& event = script->DataSets()[dataSet];
            for (usize kind = 0; kind < LinkComponentKinds; ++kind) {
                if (event.inputs[kind] != 0) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            state.builder.AddDataSet(event);
        }
    }

    return Result<void>::Success();
}

// 태그 하나의 사본을 out에 넣는다(같은 이름·타입이 있으면 덮는다).
bool LinkPutCompileTag(const PlumeCompileTag& tag, Array<PlumeCompileTag>& out) noexcept {
    PlumeCompileTag copy(out.GetAllocator());
    copy.type = tag.type;
    if (!copy.name.TryAppend(tag.name.View()) || !copy.value.TryAppend(tag.value.View()) ||
        !copy.source.TryAppend(tag.source.View())) {
        return false;
    }

    for (PlumeCompileTag& earlier : out) {
        if (earlier.type == copy.type && earlier.name.View() == copy.name.View()) {
            earlier = Move(copy);
            return true;
        }
    }

    return static_cast<bool>(out.TryPushBack(Move(copy)));
}

// 생성 쪽 태그(갱신 쪽이 지운 이름·타입 뺌) 뒤에 갱신 쪽 태그를 넣는다. false는 할당 실패다.
bool LinkMergeCompileTags(Span<const PlumeCompileTag> spawn, Span<const PlumeCompileTag> update,
                          Span<const PlumeCompileTag> erased,
                          Array<PlumeCompileTag>& out) noexcept {
    for (const PlumeCompileTag& tag : spawn) {
        bool gone = false;
        for (const PlumeCompileTag& removed : erased) {
            gone = gone || (removed.type == tag.type && removed.name.View() == tag.name.View());
        }

        if (!gone && !LinkPutCompileTag(tag, out)) {
            return false;
        }
    }

    for (const PlumeCompileTag& tag : update) {
        if (!LinkPutCompileTag(tag, out)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> PlumeLinkInterpolatedSpawn(PlumeCompiledScript& spawn,
                                        const PlumeCompiledScript& update,
                                        PlumeInterpolatedSpawnMode mode, int32 emitter,
                                        bool optimize, NamePool& names) noexcept {
    using Out = Result<void>;
    if (mode == PlumeInterpolatedSpawnMode::NoInterpolation || !spawn.parameters.IsEmpty() ||
        !update.parameters.IsEmpty()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::PlumeCompilerAllocator();
    LinkState state(allocator);
    state.deltaTimeIndex = LinkEngineIndex(LinkDeltaTimeName);
    state.inverseDeltaTimeIndex = LinkEngineIndex(LinkInverseDeltaTimeName);
    LinkSide spawnSide(spawn, allocator);
    LinkSide updateSide(update, allocator);
    if (auto declared = LinkDeclareDataSet(state, spawnSide, updateSide); !declared) {
        return declared;
    }

    // 선언(link 1): uniform 합치기 → 행 값 엔진 uniform → 이전 값 uniform → 외부 함수·scope.
    for (LinkSide* side : {&spawnSide, &updateSide}) {
        if (auto mapped = LinkMapUniforms(state, *side); !mapped) {
            return mapped;
        }
    }

    for (usize index = 0; index < LinkRowUniformCount; ++index) {
        auto found = LinkEngineUniform(state, LinkRowNames[index], emitter);
        if (!found) {
            return Out::Failure(found.Error());
        }

        state.rowUniforms[index] = found.Value();
    }

    if (auto added = LinkAddPrevious(state, spawnSide); !added) {
        return added;
    }

    if (auto merged = LinkMergePorts(state, spawnSide, updateSide, names); !merged) {
        return merged;
    }

    for (LinkSide* side : {&spawnSide, &updateSide}) {
        if (auto mapped = LinkMapDeclarations(state, *side, names); !mapped) {
            return mapped;
        }
    }

    // 행 값(link 2) → 생성(link 3) → 갱신(link 4).
    LinkBuildRow(state, mode);
    if (auto copied = LinkSpawn(state, spawnSide); !copied) {
        return copied;
    }

    if (auto copied = LinkUpdate(state, updateSide); !copied) {
        return copied;
    }

    // 최적화·VM 백엔드(link 5).
    auto script = state.builder.Finish();
    if (!script) {
        return Out::Failure(script.Error());
    }

    PlumeIrOptimizeStats stats;
    if (optimize) {
        auto optimized = OptimizePlumeIr(script.Value(), stats);
        if (!optimized) {
            return Out::Failure(optimized.Error());
        }

        script.Value() = Move(optimized.Value());
    }

    auto vm = CompilePlumeIrToVm(script.Value());
    if (!vm) {
        return Out::Failure(vm.Error());
    }

    // 갱신 쪽 이벤트를 다시 매긴 번호로 붙인다(생성 쪽은 그대로 — 08.21.3절).
    Array<PlumeCompiledScriptEvent> events(allocator);
    const PlumeCompiledScript* const sides[] = {&spawn, &update};
    for (const PlumeCompiledScript* side : sides) {
        for (const PlumeCompiledScriptEvent& event : side->eventsWritten) {
            PlumeCompiledScriptEvent copy(allocator);
            copy.name = event.name;
            copy.node = event.node;
            copy.dataSet = side == &spawn
                               ? event.dataSet
                               : static_cast<uint16>(event.dataSet + updateSide.eventDataSetOffset);
            if (!copy.variables.TryAppend(event.variables.View()) ||
                !events.TryPushBack(Move(copy))) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 컴파일 태그: 생성 쪽에서 갱신 쪽이 지운 이름·타입을 빼고 갱신 쪽 태그로 덮는다(UE는 한
    // 스크립트로 번역해 뒤에 쓴 값이 이긴다 — Docs/Design/Plume/09-DataPorts/
    // 09.19-Pu8g2DebugDrawPort.ko.md 9.19.3절).
    Array<PlumeCompileTag> tags(allocator);
    Array<PlumeCompileTag> editorTags(allocator);
    if (!LinkMergeCompileTags(spawn.compileTags.View(), update.compileTags.View(),
                              update.compileTagsErased.View(), tags) ||
        !LinkMergeCompileTags(spawn.compileTagsEditorOnly.View(),
                              update.compileTagsEditorOnly.View(),
                              update.compileTagsEditorOnlyErased.View(), editorTags)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    spawn.eventsWritten = Move(events);
    spawn.compileTags = Move(tags);
    spawn.compileTagsEditorOnly = Move(editorTags);
    // static 변수 기록은 생성 쪽 것 그대로다(갱신 쪽 기록은 입자 갱신 결과에 있다 — 시스템 구역은
    // 입자 기록을 쓰지 않는다, 10.17.2절).
    spawn.ir = Move(script.Value());
    spawn.vm = Move(vm.Value());
    spawn.optimizeStats = stats;
    spawn.uniforms = Move(state.uniforms);
    spawn.uniformSources = Move(state.sources);
    spawn.ports = Move(state.ports);
    spawn.externals = Move(state.compiledExternals);
    spawn.linkSlots.Clear();
    spawn.role = PlumeScriptRole::ParticleSpawnInterpolated;
    return Out::Success();
}

} // namespace rocks::plume_compiler_detail
