#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeCompileUsage.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>

// 단계 스크립트 번역기의 시스템·이미터 단계다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e1): 인스턴스 데이터셋 이름, Plume.EmitterRef 인라인(UE
// UNiagaraNodeEmitter)과 이미터 경계 가리기, 컴파일 상수(UE GetLiteralConstantVariable), 틀 문맥.
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView StageParticlesPrefix = "Particles.";
constexpr StringView StageSystemPrefix = "System.";
constexpr StringView StageEmitterPrefix = "Emitter.";
constexpr StringView StageDataInstancePrefix = "DataInstance.";
constexpr StringView StageTransientNamespace = "Transient";

// 컴파일 상수 이름이다(별칭 전 이름 — 대소문자 무시, UE FName 비교).
constexpr StringView StageLocalSpaceName = "Emitter.LocalSpace";
constexpr StringView StageDeterminismName = "Emitter.Determinism";
constexpr StringView StageInterpolatedSpawnName = "Emitter.InterpolatedSpawn";
constexpr StringView StageOverrideSpawnScaleName = "Emitter.OverrideGlobalSpawnCountScale";
constexpr StringView StageSimulationTargetName = "Emitter.SimulationTarget";
constexpr StringView StageScriptUsageName = "Script.Usage";
constexpr StringView StageScriptContextName = "Script.Context";
constexpr StringView StageDebugStateName = "Function.DebugState";
constexpr StringView StageOwnerPositionName = "Engine.Owner.Position";
constexpr StringView StageEmitterIdName = "Engine.Emitter.ID";
// 이미터 번호 맵 기록의 끝 마디다(Engine.<이미터 이름>.ID).
constexpr StringView StageEmitterIdMember = "ID";

// Plume.UsageSelect 경우 순서다(Particle·Emitter·System — 6.11.3절).
constexpr uint32 StageParticleCase = 0;
constexpr uint32 StageEmitterCase = 1;
constexpr uint32 StageSystemCase = 2;

// DuplicateOutputNode subject인 역할 이름이다(PlumeScriptRole 값 순서).
constexpr StringView StageRoleNames[] = {"Function",
                                         "Module",
                                         "DynamicInput",
                                         "ParticleSpawn",
                                         "ParticleSpawnInterpolated",
                                         "ParticleUpdate",
                                         "ParticleEvent",
                                         "ParticleSimulationStage",
                                         "ParticleGpuCompute",
                                         "EmitterSpawn",
                                         "EmitterUpdate",
                                         "SystemSpawn",
                                         "SystemUpdate"};

bool StageStartsWithSegment(StringView text, StringView segment) noexcept {
    return !segment.IsEmpty() && text.ByteCount() > segment.ByteCount() &&
           text.StartsWith(segment, StringComparison::CaseSensitive) &&
           text.Data()[segment.ByteCount()] == TranslatorNameSeparator.Data()[0];
}

PlumeCompileUsage StageUsageOf(PlumeScriptRole role) noexcept {
    switch (role) {
    case PlumeScriptRole::SystemSpawn:
    case PlumeScriptRole::EmitterSpawn:
    case PlumeScriptRole::ParticleSpawn:
    case PlumeScriptRole::ParticleSpawnInterpolated:
        return PlumeCompileUsage::Spawn;
    case PlumeScriptRole::SystemUpdate:
    case PlumeScriptRole::EmitterUpdate:
    case PlumeScriptRole::ParticleUpdate:
        return PlumeCompileUsage::Update;
    case PlumeScriptRole::ParticleEvent:
        return PlumeCompileUsage::Event;
    case PlumeScriptRole::ParticleSimulationStage:
        return PlumeCompileUsage::SimulationStage;
    default:
        break;
    }

    return PlumeCompileUsage::Default;
}

} // namespace

bool PlumeScriptTranslator::IsInstanceName(StringView text) const noexcept {
    if (text.StartsWith(StageSystemPrefix, StringComparison::CaseSensitive) ||
        StageStartsWithSegment(text, request_.emitterName)) {
        return true;
    }

    for (const PlumeStageEmitter& emitter : request_.emitters) {
        if (emitter.enabled && StageStartsWithSegment(text, emitter.name)) {
            return true;
        }
    }

    return false;
}

bool PlumeScriptTranslator::IsDataSetName(StringView text) const noexcept {
    return instance_ ? IsInstanceName(text)
                     : text.StartsWith(StageParticlesPrefix, StringComparison::CaseSensitive);
}

bool PlumeScriptTranslator::IsParentName(StringView text) const noexcept {
    // 입자 단계의 System.·Emitter.와 별칭 뒤 이미터 이름 이름공간(외부 값 — 6.12.11 PU4e1).
    return text.StartsWith(StageSystemPrefix, StringComparison::CaseSensitive) ||
           text.StartsWith(StageEmitterPrefix, StringComparison::CaseSensitive) ||
           StageStartsWithSegment(text, request_.emitterName);
}

bool PlumeScriptTranslator::EngineTableName(StringView text, StringBuilderBase& out) noexcept {
    StringView first;
    StringView rest;
    StringView second;
    StringView tail;
    if (!text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive) ||
        !EqualsIgnoringAsciiCase(first, TranslatorEngineNamespace) ||
        !rest.Split(TranslatorNameSeparator, second, tail, StringComparison::CaseSensitive)) {
        return false;
    }

    bool emitter =
        !request_.emitterName.IsEmpty() && EqualsIgnoringAsciiCase(second, request_.emitterName);
    for (const PlumeStageEmitter& entry : request_.emitters) {
        emitter = emitter || EqualsIgnoringAsciiCase(second, entry.name);
    }

    if (!emitter) {
        return false;
    }

    if (!out.TryAppend(TranslatorEngineNamespace) || !out.TryAppend(TranslatorNameSeparator) ||
        !out.TryAppend(TranslatorEmitterNamespace) || !out.TryAppend(TranslatorNameSeparator) ||
        !out.TryAppend(tail)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::WriteForbidden(uint32 at, StringView text) const noexcept {
    // 입자 단계의 System.·Emitter.는 WriteParameter가 별칭 전 이름으로 외부 상수 쓰기로 막는다.
    if (!instance_) {
        return false;
    }

    if (text.StartsWith(StageParticlesPrefix, StringComparison::CaseSensitive) ||
        text.StartsWith(StageDataInstancePrefix, StringComparison::CaseSensitive)) {
        return true;
    }

    // UE는 지금 용도 문맥으로 가른다(이미터 노드 안은 이미터 용도 — IsWriteAllowedForNamespace).
    const PlumeScriptContext context = frames_[nodes_[at].frame].context;
    if (context == PlumeScriptContext::Emitter) {
        return text.StartsWith(StageSystemPrefix, StringComparison::CaseSensitive);
    }

    return text.StartsWith(StageEmitterPrefix, StringComparison::CaseSensitive);
}

uint32 PlumeScriptTranslator::UsageCase(uint32 node) const noexcept {
    switch (frames_[nodes_[node].frame].context) {
    case PlumeScriptContext::System:
        return StageSystemCase;
    case PlumeScriptContext::Emitter:
        return StageEmitterCase;
    default:
        break;
    }

    return StageParticleCase;
}

bool PlumeScriptTranslator::FrameFlag(uint32 at, FrontEmitterFlag flag) const noexcept {
    const FrontFrame& frame = frames_[nodes_[at].frame];
    if (frame.emitterSlot >= 0) {
        const PlumeStageEmitter& emitter = request_.emitters[static_cast<usize>(frame.emitterSlot)];
        switch (flag) {
        case FrontEmitterFlag::LocalSpace:
            return emitter.localSpace;
        case FrontEmitterFlag::Determinism:
            return emitter.determinism;
        case FrontEmitterFlag::InterpolatedSpawn:
            return emitter.interpolatedSpawn;
        }
    }

    // 시스템 틀은 이미터가 없다(UE define `<이름>.Localspace`가 별칭 뒤 Emitter.Localspace와 맞지
    // 않는다).
    if (frame.context == PlumeScriptContext::System) {
        return false;
    }

    switch (flag) {
    case FrontEmitterFlag::LocalSpace:
        return request_.localSpace;
    case FrontEmitterFlag::Determinism:
        return request_.determinism;
    case FrontEmitterFlag::InterpolatedSpawn:
        return request_.interpolatedSpawn;
    }

    return false;
}

PlumeTypeId PlumeScriptTranslator::EngineTypeNamed(StringView typeName) noexcept {
    if (auto registered = RegisterPlumeEngineTypes(); !registered) {
        outOfMemory_ = outOfMemory_ || registered.Error() == ErrorCode::OutOfMemory;
        return PlumeTypeId();
    }

    auto found = PlumeTypeRegistry::Find(typeName);
    return found ? found.Value() : PlumeTypeId();
}

uint32 PlumeScriptTranslator::ConstantValue(PlumePinTypeRef type, int32 constant) noexcept {
    if (type.isStatic) {
        return MakeStatic(type.type, constant);
    }

    Array<PlumeIrType> types(allocator_);
    if (!ComponentTypes(type.type, types) || types.Size() != 1) {
        return ErrorValue();
    }

    const PlumeIrValue value = ConstantOf(types[0], static_cast<uint32>(constant));
    return MakeValue(type.type, Span<const PlumeIrValue>(&value, 1));
}

bool PlumeScriptTranslator::ReadCompileConstant(uint32 at, Name original, PlumePinTypeRef type,
                                                Guid id, Name pin, bool mapRead,
                                                uint32& value) noexcept {
    NameLease lease;
    const StringView text = NameText(original, lease);
    const FrontFrame& frame = frames_[nodes_[at].frame];
    PlumeTypeId expected;
    int32 constant = 0;
    if (EqualsIgnoringAsciiCase(text, StageLocalSpaceName)) {
        expected = PlumeTypes::Bool;
        constant = FrameFlag(at, FrontEmitterFlag::LocalSpace) ? 1 : 0;
    } else if (EqualsIgnoringAsciiCase(text, StageDeterminismName)) {
        expected = PlumeTypes::Bool;
        constant = FrameFlag(at, FrontEmitterFlag::Determinism) ? 1 : 0;
    } else if (EqualsIgnoringAsciiCase(text, StageInterpolatedSpawnName)) {
        expected = PlumeTypes::Bool;
        constant = FrameFlag(at, FrontEmitterFlag::InterpolatedSpawn) ? 1 : 0;
    } else if (EqualsIgnoringAsciiCase(text, StageOverrideSpawnScaleName)) {
        // UE는 이 표지 define을 더하지 않는다(낡은 표지 — 늘 거짓).
        expected = PlumeTypes::Bool;
    } else if (EqualsIgnoringAsciiCase(text, StageSimulationTargetName)) {
        // 시스템·이미터 단계는 CPU 대상으로 컴파일한다(UE 시스템 스크립트).
        expected = EngineTypeNamed(PlumeSimTargetTypeName);
        constant = instance_ ? 0 : static_cast<int32>(request_.target);
    } else if (EqualsIgnoringAsciiCase(text, StageScriptUsageName)) {
        expected = EngineTypeNamed(PlumeCompileUsageTypeName);
        constant = static_cast<int32>(StageUsageOf(request_.role));
    } else if (EqualsIgnoringAsciiCase(text, StageScriptContextName)) {
        expected = EngineTypeNamed(PlumeScriptContextTypeName);
        constant = static_cast<int32>(frame.context);
    } else if (EqualsIgnoringAsciiCase(text, StageDebugStateName)) {
        expected = EngineTypeNamed(PlumeFunctionDebugStateTypeName);
        constant = PlumeFunctionDebugStateNoDebug;
    } else if (EqualsIgnoringAsciiCase(text, TranslatorSimulationPositionName)) {
        // 로컬 공간이면 0, 아니면 소유자 위치다(UE HandleBoundConstantVariableToDataSetRead).
        // Input 노드는 로컬 공간일 때만 상수다(소유자 위치 바꾸기는 맵 읽기뿐이다).
        const bool local = FrameFlag(at, FrontEmitterFlag::LocalSpace);
        if (type.isStatic || type.type != PlumeTypes::Position || (!local && !mapRead)) {
            return false;
        }

        value = local ? ZeroValue(type, id, pin)
                      : ReadExternal(StageOwnerPositionName, type.type, id, pin);
        return true;
    } else if (frame.emitterSlot >= 0 && EqualsIgnoringAsciiCase(text, StageEmitterIdName)) {
        // 이미터 틀 입구가 쓰는 이미터 번호다(UE UNiagaraNodeEmitter — Engine.<이름>.ID).
        const PlumeTypeId emitterId = EngineTypeNamed(PlumeEmitterIdTypeName);
        if (!emitterId.IsValid()) {
            Report(PlumeCompileMessageCode::InternalError, id, pin, text);
            value = ErrorValue();
            return true;
        }

        if (type.isStatic || type.type != emitterId) {
            Report(PlumeCompileMessageCode::ConstantTypeMismatch, id, pin, text);
            value = ErrorValue();
            return true;
        }

        value = ConstantValue(type, frame.emitterSlot);
        return true;
    } else {
        return false;
    }

    // 엔진 타입 등록이 실패했으면 상수를 정할 수 없다(조용히 uniform으로 떨어지지 않는다).
    if (!expected.IsValid()) {
        Report(PlumeCompileMessageCode::InternalError, id, pin, text);
        value = ErrorValue();
        return true;
    }

    if (type.type != expected) {
        return false;
    }

    value = ConstantValue(type, constant);
    return true;
}

PlumeTypeId PlumeScriptTranslator::CompileConstantType(uint32 at, StringView original,
                                                       bool switchOnly) noexcept {
    if (EqualsIgnoringAsciiCase(original, StageLocalSpaceName) ||
        EqualsIgnoringAsciiCase(original, StageDeterminismName) ||
        EqualsIgnoringAsciiCase(original, StageInterpolatedSpawnName) ||
        EqualsIgnoringAsciiCase(original, StageOverrideSpawnScaleName)) {
        return PlumeTypes::Bool;
    }

    if (EqualsIgnoringAsciiCase(original, StageSimulationTargetName)) {
        return EngineTypeNamed(PlumeSimTargetTypeName);
    }

    if (EqualsIgnoringAsciiCase(original, StageScriptUsageName)) {
        return EngineTypeNamed(PlumeCompileUsageTypeName);
    }

    if (EqualsIgnoringAsciiCase(original, StageScriptContextName)) {
        return EngineTypeNamed(PlumeScriptContextTypeName);
    }

    if (EqualsIgnoringAsciiCase(original, StageDebugStateName)) {
        return EngineTypeNamed(PlumeFunctionDebugStateTypeName);
    }

    // static switch 상수 목록 밖: 위치 기본값 근원·이미터 번호(맵 읽기만).
    if (switchOnly) {
        return PlumeTypeId();
    }

    if (EqualsIgnoringAsciiCase(original, TranslatorSimulationPositionName)) {
        return PlumeTypes::Position;
    }

    if (frames_[nodes_[at].frame].emitterSlot >= 0 &&
        EqualsIgnoringAsciiCase(original, StageEmitterIdName)) {
        return EngineTypeNamed(PlumeEmitterIdTypeName);
    }

    return PlumeTypeId();
}

bool PlumeScriptTranslator::SwitchConstantSelector(uint32 node, StringView name,
                                                   int32& selector) noexcept {
    // 값은 상수 자기 타입으로 정한다(UE GetLiteralConstantVariable — switch 타입과 견주지 않는다).
    const Guid id = GraphNodeOf(node).id;
    const PlumeTypeId type = CompileConstantType(node, name, true);
    if (!type.IsValid()) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::StaticSwitchConstantUnresolved, id, Name(), name);
        }

        return false;
    }

    auto interned = request_.registry.Names().TryIntern(name);
    if (!interned) {
        outOfMemory_ = outOfMemory_ || interned.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, id, Name(), name);
        return false;
    }

    uint32 value = FrontNone;
    if (!ReadCompileConstant(node, interned.Value(), PlumePinTypeRef{type, true}, id, Name(), true,
                             value)) {
        Report(PlumeCompileMessageCode::StaticSwitchConstantUnresolved, id, Name(), name);
        return false;
    }

    return StaticOf(value, selector);
}

bool PlumeScriptTranslator::InstanceReadsParticles(StringView text, Guid node, Name pin) noexcept {
    if (!instance_ || !text.StartsWith(StageParticlesPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    Report(PlumeCompileMessageCode::InvalidReadNamespace, node, pin, text);
    return true;
}

uint32 PlumeScriptTranslator::PushEmitterId(uint32 head, StringView emitterName, int32 slot,
                                            Guid id) noexcept {
    StringBuilder<> idName(allocator_);
    if (!idName.TryAppend(TranslatorEngineNamespace) ||
        !idName.TryAppend(TranslatorNameSeparator) || !idName.TryAppend(emitterName) ||
        !idName.TryAppend(TranslatorNameSeparator) || !idName.TryAppend(StageEmitterIdMember)) {
        outOfMemory_ = true;
        return head;
    }

    auto interned = request_.registry.Names().TryIntern(idName.View());
    const PlumeTypeId type = EngineTypeNamed(PlumeEmitterIdTypeName);
    if (!interned || !type.IsValid()) {
        outOfMemory_ = outOfMemory_ || (!interned && interned.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InternalError, id, Name(), idName.View());
        return head;
    }

    FrontMapEntry entry;
    entry.parent = head;
    entry.name = interned.Value();
    entry.value = ConstantValue(PlumePinTypeRef{type, false}, slot);
    if (!entries_.TryPushBack(entry)) {
        outOfMemory_ = true;
        return head;
    }

    return static_cast<uint32>(entries_.Size() - 1);
}

bool PlumeScriptTranslator::NoteCalled(StringView alias) noexcept {
    if (!instance_) {
        return true;
    }

    StringView first = alias;
    StringView rest;
    if (!alias.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive)) {
        first = alias;
    }

    auto name = request_.registry.Names().TryIntern(first);
    if (!name || !calledNames_.TryPushBack(name.Value())) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::MaskedAtBoundary(Name name, bool closing,
                                             usize calledStart) const noexcept {
    NameLease textLease;
    const StringView text = NameText(name, textLease);
    StringView first;
    StringView rest;
    if (!text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive)) {
        return false;
    }

    // 모듈 매개변수는 이미터 사이에 나누지 않는다(UE IsAliasedModuleParameter).
    if (EqualsIgnoringAsciiCase(first, TranslatorModuleNamespace)) {
        return true;
    }

    for (const Name aliased : moduleAliased_) {
        if (aliased == name) {
            return true;
        }
    }

    if (!closing) {
        return false;
    }

    if (EqualsIgnoringAsciiCase(first, StageTransientNamespace)) {
        return true;
    }

    // 이미터 틀 안에서 만난 모듈 이름공간(UE IsInEncounteredFunctionNamespace).
    for (usize index = calledStart; index < calledNames_.Size(); ++index) {
        NameLease lease;
        if (EqualsIgnoringAsciiCase(first, NameText(calledNames_[index], lease))) {
            return true;
        }
    }

    return false;
}

uint32 PlumeScriptTranslator::MaskBoundary(uint32 head, bool closing, usize calledStart) noexcept {
    // 떨어진 값 기록도 같은 이름을 지운다(UE는 기본값 기록도 같은 chunk 표에 있다).
    usize kept = 0;
    for (usize index = 0; index < implicit_.Size(); ++index) {
        if (!MaskedAtBoundary(implicit_[index].name, closing, calledStart)) {
            implicit_[kept++] = implicit_[index];
        }
    }

    while (implicit_.Size() > kept) {
        static_cast<void>(implicit_.TryPopBack());
    }

    Array<uint32> chain(allocator_);
    bool masked = false;
    for (uint32 entry = head; entry != FrontNone; entry = entries_[entry].parent) {
        masked = masked || MaskedAtBoundary(entries_[entry].name, closing, calledStart);
        if (!chain.TryPushBack(entry)) {
            outOfMemory_ = true;
            return head;
        }
    }

    if (!masked) {
        return head;
    }

    // 남는 쓰기를 오래된 것부터 다시 잇는다(쓴 차례 그대로).
    uint32 rebuilt = FrontNone;
    for (usize index = chain.Size(); index > 0; --index) {
        const FrontMapEntry entry = entries_[chain[index - 1]];
        if (MaskedAtBoundary(entry.name, closing, calledStart)) {
            continue;
        }

        FrontMapEntry copy;
        copy.parent = rebuilt;
        copy.name = entry.name;
        copy.value = entry.value;
        if (!entries_.TryPushBack(copy)) {
            outOfMemory_ = true;
            return head;
        }

        rebuilt = static_cast<uint32>(entries_.Size() - 1);
    }

    return rebuilt;
}

bool PlumeScriptTranslator::ReadOutputRole(const nodegraph::GraphNode& node, int64& role) noexcept {
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                            GeneratedType<PlumeOutputNodeProperties>::Schema());
    auto read =
        reader ? reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module))
               : Result<int64>::Failure(reader.Error());
    if (!read) {
        outOfMemory_ = outOfMemory_ || read.Error() == ErrorCode::OutOfMemory;
        return false;
    }

    role = read.Value();
    return true;
}

bool PlumeScriptTranslator::ReadOutputStageId(const nodegraph::GraphNode& node,
                                              Guid& stageId) noexcept {
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                            GeneratedType<PlumeOutputNodeProperties>::Schema());
    auto read =
        reader ? reader.Value().ReadGuid("stageId", Guid{}) : Result<Guid>::Failure(reader.Error());
    if (!read) {
        outOfMemory_ = outOfMemory_ || read.Error() == ErrorCode::OutOfMemory;
        return false;
    }

    stageId = read.Value();
    return true;
}

void PlumeScriptTranslator::CheckDuplicateOutputs(Guid output) noexcept {
    const Name outputType = kindTypes_[static_cast<uint32>(PlumeNodeKind::Output)];
    const auto stageRole = static_cast<int64>(request_.role);
    // 처리기·시뮬레이션 단계는 한 그래프에 여럿이라 stageId까지 같아야 겹침이다(08.21.2절).
    const bool keyedByStage = request_.role == PlumeScriptRole::ParticleEvent ||
                              request_.role == PlumeScriptRole::ParticleSimulationStage;
    Guid stageId;
    if (keyedByStage) {
        bool found = false;
        for (const nodegraph::GraphNode& node : frames_[0].graph->nodes) {
            if (node.id == output) {
                found = ReadOutputStageId(node, stageId);
                break;
            }
        }

        if (!found) {
            return;
        }
    }

    for (const nodegraph::GraphNode& node : frames_[0].graph->nodes) {
        if (outputType.IsNone() || node.type != outputType || node.id == output ||
            node.enableState == nodegraph::NodeEnableState::Disabled) {
            continue;
        }

        int64 role = 0;
        if (!ReadOutputRole(node, role) || role != stageRole) {
            continue;
        }

        Guid otherStageId;
        if (keyedByStage && (!ReadOutputStageId(node, otherStageId) || otherStageId != stageId)) {
            continue;
        }

        Report(PlumeCompileMessageCode::DuplicateOutputNode, node.id, Name(),
               StageRoleNames[static_cast<usize>(request_.role)]);
    }
}

bool PlumeScriptTranslator::IsSystemStage() const noexcept {
    return request_.role == PlumeScriptRole::SystemSpawn ||
           request_.role == PlumeScriptRole::SystemUpdate;
}

bool PlumeScriptTranslator::ReadEmitterRef(const nodegraph::GraphNode& node, Guid& emitterId,
                                           int64& role) noexcept {
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                            GeneratedType<PlumeEmitterRefNodeProperties>::Schema());
    auto id = reader ? reader.Value().ReadGuid("emitterId", Guid{})
                     : Result<Guid>::Failure(reader.Error());
    auto read =
        reader ? reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Function))
               : Result<int64>::Failure(reader.Error());
    if (!id || !read) {
        outOfMemory_ = outOfMemory_ || (!id && id.Error() == ErrorCode::OutOfMemory) ||
                       (!read && read.Error() == ErrorCode::OutOfMemory);
        return false;
    }

    emitterId = id.Value();
    role = read.Value();
    return true;
}

bool PlumeScriptTranslator::LowerEmitterRef(uint32 node) noexcept {
    // 이미터 노드는 시스템 단계 그래프에만 있다(UE 시스템 그래프).
    if (!IsSystemStage() || nodes_[node].frame != 0) {
        return LowerUnsupported(node, PlumeNodeTypeName(PlumeNodeKind::EmitterRef));
    }

    const Guid id = GraphNodeOf(node).id;
    Guid emitterId;
    int64 role = 0;
    if (!ReadEmitterRef(GraphNodeOf(node), emitterId, role)) {
        emitterRefFailed_ = true;
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    const PlumeScriptRole emitterRole = request_.role == PlumeScriptRole::SystemSpawn
                                            ? PlumeScriptRole::EmitterSpawn
                                            : PlumeScriptRole::EmitterUpdate;
    if (role != static_cast<int64>(emitterRole)) {
        emitterRefFailed_ = true;
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    int32 slot = -1;
    for (usize index = 0; index < request_.emitters.Size(); ++index) {
        if (request_.emitters[index].id == emitterId) {
            slot = static_cast<int32>(index);
            break;
        }
    }

    if (slot < 0) {
        StringBuilder<> idText(allocator_);
        if (!Formatter<Guid>::Format(idText, emitterId, StringView())) {
            outOfMemory_ = true;
            return true;
        }

        Report(PlumeCompileMessageCode::EmitterNotFound, id, Name(), idText.View());
        return FailOutputs(node);
    }

    if (!RequireInputs(node)) {
        return false;
    }

    // 같은 이미터 둘째 노드는 입력(앞 노드)을 낮춘 뒤 한 번 가른다(사슬 아래쪽이 둘째다 —
    // nameChecked를 쓴다).
    const PlumeStageEmitter& emitter = request_.emitters[static_cast<usize>(slot)];
    if (!nodes_[node].nameChecked) {
        for (const int32 lowered : loweredEmitters_) {
            if (lowered == slot) {
                Report(PlumeCompileMessageCode::DuplicateEmitterRef, id, Name(), emitter.name);
                return FailOutputs(node);
            }
        }

        if (!loweredEmitters_.TryPushBack(slot)) {
            outOfMemory_ = true;
            return true;
        }

        nodes_[node].nameChecked = true;
    }

    const PlumePinTypeRef mapType{PlumeTypes::ParameterMap, false};
    const uint32 input = InputValue(node, inputMapPin_, mapType);
    // 비활성 이미터는 통과 쌍이다(UE IsNodeEnabled가 handle 활성을 본다).
    if (!emitter.enabled || values_[input].IsError()) {
        AddOutput(node, outputMapPin_, input);
        return true;
    }

    if (!nodes_[node].childTried) {
        nodes_[node].childTried = true;
        nodes_[node].child = OpenEmitterFrame(node, static_cast<uint32>(slot), emitterRole);
    }

    const uint32 child = nodes_[node].child;
    if (child == FrontNone) {
        return FailOutputs(node);
    }

    const uint32 output = frames_[child].output;
    if (nodes_[output].state == FrontNodeState::Unvisited) {
        pendingNode_ = output;
        return false;
    }

    const uint32 result = FindOutput(output, sourcePin_);
    if (result == FrontNone || values_[result].IsError()) {
        AddOutput(node, outputMapPin_, ErrorValue());
        return true;
    }

    const uint32 head = MaskBoundary(values_[result].map, true, frames_[child].calledStart);
    AddOutput(node, outputMapPin_, MakeMap(head));
    return true;
}

uint32 PlumeScriptTranslator::OpenEmitterFrame(uint32 node, uint32 slot,
                                               PlumeScriptRole emitterRole) noexcept {
    const Guid id = GraphNodeOf(node).id;
    const PlumeStageEmitter& emitter = request_.emitters[slot];
    const Guid outputId =
        emitterRole == PlumeScriptRole::EmitterSpawn ? emitter.spawnOutput : emitter.updateOutput;
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* outputNode = nullptr;
    if (emitter.document != nullptr) {
        const nodegraph::GraphReadView view(*emitter.document, request_.registry);
        graph = view.FindGraph(emitter.document->mainGraph);
        outputNode = graph != nullptr ? view.FindNode(*graph, outputId) : nullptr;
    }

    const Name outputType = kindTypes_[static_cast<uint32>(PlumeNodeKind::Output)];
    int64 role = 0;
    if (outputNode == nullptr || outputType.IsNone() || outputNode->type != outputType ||
        !ReadOutputRole(*outputNode, role) || role != static_cast<int64>(emitterRole)) {
        Report(PlumeCompileMessageCode::OutputNodeMissing, id, Name(), emitter.name, emitter.id);
        return FrontNone;
    }

    if (tooLarge_ || nodes_.Size() + graph->nodes.Size() > TranslatorMaxNodeStates) {
        if (!tooLarge_) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, id, Name(),
                   TranslatorNodeStateLimitSubject);
        }

        tooLarge_ = true;
        return FrontNone;
    }

    // 틀 입구에서 모듈 매개변수 쓰기를 가린다(UE 이미터 노드 낮추기 앞).
    const uint32 input =
        InputValue(node, inputMapPin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    // 이미터 번호를 맵 기록에 남긴다(UE History.AddVariable — 이미터 노드 뒤에서도 읽힌다).
    const uint32 masked = MaskBoundary(values_[input].map, false, 0);
    const uint32 root = MakeMap(PushEmitterId(masked, emitter.name, static_cast<int32>(slot), id));
    const uint32 parent = nodes_[node].frame;
    // 이미터 그래프에는 아직 변수 메타데이터가 없다(PU17 — 06.12.16 PU4f2c1).
    const uint32 frame = OpenFrame(*emitter.document, Span<const PlumeCompileVariable>(), *graph,
                                   parent, FrontNone, Name());
    if (frame == FrontNone) {
        return FrontNone;
    }

    // 이미터 노드는 함수 문맥을 쌓지 않는다(즉시 상수 깊이 조건이 그대로다).
    frames_[frame].depth = frames_[parent].depth;
    frames_[frame].emitter = emitter.name;
    frames_[frame].emitterSlot = static_cast<int32>(slot);
    frames_[frame].context = PlumeScriptContext::Emitter;
    frames_[frame].role = emitterRole;
    frames_[frame].emitterRef = node;
    frames_[frame].mapRoot = root;
    frames_[frame].calledStart = static_cast<uint32>(calledNames_.Size());
    frames_[frame].output =
        frames_[frame].firstNode + static_cast<uint32>(outputNode - graph->nodes.Data());
    return frame;
}

void PlumeScriptTranslator::ReportMissingEmitterRefs() noexcept {
    // 속성 오류를 낸 EmitterRef가 있으면 같은 원인을 겹쳐 알리지 않는다.
    if (!IsSystemStage() || frames_.IsEmpty() || emitterRefFailed_) {
        return;
    }

    // 비활성 EmitterRef 노드가 있으면 그 이미터는 일부러 뺀 것이다(통과 쌍).
    const Name refType = kindTypes_[static_cast<uint32>(PlumeNodeKind::EmitterRef)];
    for (usize slot = 0; slot < request_.emitters.Size(); ++slot) {
        const PlumeStageEmitter& emitter = request_.emitters[slot];
        bool lowered = !emitter.enabled;
        for (const int32 done : loweredEmitters_) {
            lowered = lowered || done == static_cast<int32>(slot);
        }

        for (const nodegraph::GraphNode& node : frames_[0].graph->nodes) {
            if (lowered) {
                break;
            }

            Guid emitterId;
            int64 role = 0;
            lowered = !refType.IsNone() && node.type == refType &&
                      node.enableState == nodegraph::NodeEnableState::Disabled &&
                      ReadEmitterRef(node, emitterId, role) && emitterId == emitter.id;
        }

        if (!lowered) {
            Report(PlumeCompileMessageCode::EmitterRefMissing, Guid{}, Name(), emitter.name,
                   emitter.id);
        }
    }
}

} // namespace rocks::plume_compiler_detail
