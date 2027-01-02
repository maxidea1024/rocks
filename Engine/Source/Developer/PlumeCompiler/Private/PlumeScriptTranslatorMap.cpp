#include "PlumeScriptTranslator.h"
#include "PlumeSystemCollections.h"
#include "PlumeTranslatorNames.h"

#include <Base/NumericLimits.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <Plume/PlumeAttributeDefaults.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 매개변수 맵 이력·읽기·쓰기·출력 커밋이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.4절, UE FNiagaraParameterMapHistory·HandleParameterRead·
// ParameterMapSet).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView MapParticlesPrefix = "Particles.";
// UE 타입 기본값의 quat w 성분(x·y·z·w)이다(GetHlslDefaultForType — 항등).
constexpr usize MapQuatW = 3;

// 외부 상수 이름공간이다(UE IsExternalConstantNamespace — 입자 단계는 IsParentName 이름도).
constexpr StringView MapConstantNamespaces[] = {"Engine.", "User.", "NPC.", "Array."};
// 시스템 틀의 별칭 없는 Emitter.X도 인스턴스 이름공간 이름이다(layout에 없으면 uniform).
constexpr StringView MapEmitterPrefix = "Emitter.";
constexpr StringView MapSystemPrefix = "System.";
// 시스템 단계 인스턴스 매개변수 이름공간(8.15.2절)과 그 열이 놓이는 데이터셋 번호다.
constexpr StringView MapOwnerNamespace = "Owner";
constexpr uint16 MapParameterDataSet = 1;
constexpr StringView MapParameterLimitSubject = "instance parameter components";
constexpr StringView MapParameterSetSubject = "instance parameter data set";

bool MapStartsWithAny(StringView text, Span<const StringView> prefixes) noexcept {
    for (const StringView prefix : prefixes) {
        if (text.StartsWith(prefix, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

// 시뮬레이션 단계 반복 정보 엔진 상수인가(08.32.6절 PUD513).
bool MapIsSimStageConstant(StringView text) noexcept {
    auto value = PlumeFindEngineValue(text);
    return value && (value.Value() == PlumeEngineValue::SimStageIterationIndex ||
                     value.Value() == PlumeEngineValue::SimStageNumIterations ||
                     value.Value() == PlumeEngineValue::SimStageLoopIndex ||
                     value.Value() == PlumeEngineValue::SimStageNumLoops);
}

bool MapIsAttribute(StringView text) noexcept {
    return text.StartsWith(MapParticlesPrefix, StringComparison::CaseSensitive);
}

} // namespace

int32 PlumeScriptTranslator::FindStatic(Name name, int32 fallback) const noexcept {
    for (const PlumeStaticValue& value : request_.staticValues) {
        if (value.name == name) {
            return value.value;
        }
    }

    return fallback;
}

bool PlumeScriptTranslator::Discarded(Name name) const noexcept {
    return FindDiscarded(name) != nullptr;
}

const PlumeScriptAttribute* PlumeScriptTranslator::FindDiscarded(Name name) const noexcept {
    for (const PlumeScriptAttribute& discarded : request_.discardedAttributes) {
        if (discarded.name == name) {
            return &discarded;
        }
    }

    return nullptr;
}

const FrontAttribute* PlumeScriptTranslator::FindAttribute(Name name) const noexcept {
    for (const FrontAttribute& attribute : attributes_) {
        if (attribute.name == name) {
            return &attribute;
        }
    }

    return nullptr;
}

bool PlumeScriptTranslator::ReadWritten(Name name, PlumeTypeId type, uint32 head, Guid node,
                                        Name pin, uint32& value) noexcept {
    // 1. 맵 사슬에 쓴 값, 2. 앞선 읽기가 정한 기본값(떨어진 값 기록 — PUD62).
    if (!LatestWrite(head, name, value)) {
        if (!FindImplicit(name, value)) {
            return false;
        }

        // 보이는 기본값 핀 읽기는 숨은 기록도 명시 정의로 만든다(UE는 맵 읽기마다
        // RecordParamMapDefinedAttributeToNamespaceVar를 부르고 bDefaultExplicit를 |=로 합친다 —
        // 7896). 코드 노드 읽기는 그 길이 아니다.
        if (!recordHidden_ && !codeRead_) {
            for (FrontMapEntry& entry : implicit_) {
                if (entry.name == name) {
                    entry.hidden = false;
                }
            }
        }
    }

    if (!values_[value].IsError() && values_[value].type != type) {
        ReportName(PlumeCompileMessageCode::TypeMismatch, node, pin, name);
        value = ErrorValue();
    }

    return true;
}

uint32 PlumeScriptTranslator::ReadParameter(Name name, PlumeTypeId type, uint32 head,
                                            uint32 defaultValue, Guid node, Name pin) noexcept {
    NameLease lease;
    const StringView text = NameText(name, lease);
    // 시스템·이미터 단계는 입자 이름공간을 읽지 못한다(UE IsValidNamespaceForReading — PU4e1).
    if (instance_ && MapIsAttribute(text)) {
        Report(PlumeCompileMessageCode::InvalidReadNamespace, node, pin, text);
        return ErrorValue();
    }

    // DirectSet 단계의 thread 번호는 입자 행이 아니다(범위 밖·살아 있지 않은 행 — PUD507).
    if (stageBlocksParticles_ && MapIsAttribute(text)) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, node, pin, text);
        return ErrorValue();
    }

    // 수식 속성(Particles.Initial.·Particles.Previous. — 6.12.9절 PU4d2)은 쓸 수 없으므로 사슬보다
    // 먼저 본다.
    if (MapIsAttribute(text)) {
        Name source;
        const FrontModifier modifier = ModifierOf(text, source, node, pin);
        if (modifier != FrontModifier::None) {
            return ReadModified(name, text, modifier, source, type, head, defaultValue, node, pin);
        }
    }

    uint32 written = FrontNone;
    if (ReadWritten(name, type, head, node, pin, written)) {
        return written;
    }
    // 3. 실행 행 번호.
    if (text == TranslatorExecIndexName) {
        if (type != PlumeTypes::Int) {
            Report(PlumeCompileMessageCode::ConstantTypeMismatch, node, pin, text);
            return ErrorValue();
        }

        const PlumeIrValue index = builder_.ExecIndex();
        return MakeValue(type, Span<const PlumeIrValue>(&index, 1));
    }

    // 보간 생성 link 자리(Spawn 문맥의 Interpolation.* — 08.18.3절).
    if (PlumeLinkSlot slot = PlumeLinkSlot::SpawnInterp; LinkSlotNamed(text, slot)) {
        return LinkSlotRead(slot, type, node, pin);
    }

    // 6. 남김 mask(쓰지 않았으면 참, Update link 문맥은 생성 쪽 마스크 자리).
    if (name == dataInstanceAlive_) {
        if (type != PlumeTypes::Bool) {
            ReportName(PlumeCompileMessageCode::TypeMismatch, node, pin, name);
            return ErrorValue();
        }

        if (request_.spawnLink == PlumeSpawnLink::Update) {
            return LinkSlotValue(PlumeLinkSlot::SpawnAlive);
        }

        const PlumeIrValue alive = builder_.ConstantBool(true);
        return MakeValue(type, Span<const PlumeIrValue>(&alive, 1));
    }

    // 4. 외부 상수(입자 단계는 System.·Emitter.·이미터 이름 이름공간도).
    if (IsExternalName(text)) {
        return ReadExternal(text, type, node, pin);
    }

    // 인스턴스 이름공간: layout에 있으면(모으기 번역은 아직 모른다) 속성, 없으면 uniform이다
    // (06.12.11 PU4e1 읽기 규칙 6).
    if (instance_ && (IsInstanceName(text) ||
                      text.StartsWith(MapEmitterPrefix, StringComparison::CaseSensitive))) {
        if (!collect_ && FindAttribute(name) == nullptr) {
            return ReadExternal(text, type, node, pin);
        }

        const uint32 value = ReadAttribute(name, text, type, defaultValue, node, pin);
        return spawn_ ? RecordImplicit(name, value) : value;
    }

    // 5. 입자 속성(생성 단계 기본값은 기록한다).
    if (MapIsAttribute(text)) {
        const uint32 value = ReadAttribute(name, text, type, defaultValue, node, pin);
        return spawn_ ? RecordImplicit(name, value) : value;
    }

    // 7. 그 밖은 기본값 입력, 없으면 0(기록한다).
    if (defaultValue != FrontNone) {
        return RecordImplicit(name, Retype(defaultValue, PlumePinTypeRef{type, false}, node, pin));
    }

    return RecordImplicit(name, ZeroValue(PlumePinTypeRef{type, false}, node, pin));
}

bool PlumeScriptTranslator::ReadsAttribute(StringView text) const noexcept {
    // ReadParameter의 속성 길과 같은 조건이다(수식 속성도 입자 이름공간이다).
    return MapIsAttribute(text) ||
           (instance_ && (IsInstanceName(text) ||
                          text.StartsWith(MapEmitterPrefix, StringComparison::CaseSensitive)));
}

uint32 PlumeScriptTranslator::RecordDefault(Name name, uint32 value) noexcept {
    if (values_[value].IsError() || codeRead_) {
        return value;
    }

    bool found = false;
    for (FrontMapEntry& entry : implicit_) {
        if (entry.name == name) {
            entry.value = value;
            entry.hidden = recordHidden_;
            found = true;
        }
    }

    return found ? value : RecordImplicit(name, value);
}

bool PlumeScriptTranslator::FindImplicit(Name name, uint32& value) const noexcept {
    for (const FrontMapEntry& entry : implicit_) {
        if (entry.name == name) {
            value = entry.value;
            return true;
        }
    }

    return false;
}

uint32 PlumeScriptTranslator::RecordImplicit(Name name, uint32 value) noexcept {
    // 코드 읽기는 앞선 기록을 읽기만 하고 새로 정하지 않는다(뒤 MapGet이 제 연결 기본값을 얻는다
    // — UE ParamMapSetVariablesToChunks는 MapGet 기본값만 기록한다, PUD80).
    if (values_[value].IsError() || codeRead_) {
        return value;
    }

    FrontMapEntry entry;
    entry.name = name;
    entry.value = value;
    entry.hidden = recordHidden_;
    if (!implicit_.TryPushBack(entry)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return value;
}

bool PlumeScriptTranslator::NoteSpawnTouch(Name name, uint32 head, bool deferred) noexcept {
    // UE 히스토리 첫 접촉(GetDefaultValuePin — PerVariableWriteHistory 처음)이다: 앞선 사슬
    // 쓰기·읽기(떨어진 값 기록)가 있으면 이 읽기는 첫 접촉이 아니다.
    uint32 existing = FrontNone;
    if (LatestWrite(head, name, existing) || FindImplicit(name, existing)) {
        return true;
    }

    for (const Name touched : spawnTouched_) {
        if (touched == name) {
            return true;
        }
    }

    if (!spawnTouched_.TryPushBack(name) || (deferred && !spawnDeferred_.TryPushBack(name))) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

uint32 PlumeScriptTranslator::ReadStaticParameter(uint32 node, Name name, PlumeTypeId type,
                                                  uint32 head, uint32 defaultValue,
                                                  StringView rapidName, Guid id,
                                                  Name pin) noexcept {
    uint32 written = FrontNone;
    if (LatestWrite(head, name, written)) {
        if (values_[written].IsError()) {
            return written;
        }

        if (values_[written].type != type) {
            ReportName(PlumeCompileMessageCode::TypeMismatch, id, pin, name);
            return ErrorValue();
        }

        if (!values_[written].isStatic) {
            Report(PlumeCompileMessageCode::StaticNotResolved, id, pin, StringView());
            return ErrorValue();
        }

        return written;
    }

    int32 fallback = 0;
    StaticOf(defaultValue, fallback);
    // 즉시 상수 후보는 즉시 상수 이름으로 찾는다(스택이 static 모듈 입력을 이 이름으로 정한다 —
    // UE ERapidIterationParameterMode::StaticVariables). pool에 없는 이름은 staticValues에도 없다.
    if (!rapidName.IsEmpty()) {
        auto found = request_.registry.Names().TryFind(rapidName);
        return MakeStatic(type, found ? FindStatic(found.Value(), fallback) : fallback);
    }

    return MakeStatic(type, CallerOf(node) == FrontNone ? FindStatic(name, fallback) : fallback);
}

uint32 PlumeScriptTranslator::ReadExternal(StringView text, PlumeTypeId type, Guid node,
                                           Name pin) noexcept {
    // 같은 외부 이름을 포트로 읽었으면 숫자 읽기는 TypeMismatch다(9.8.3절 같은 근원 — 포트 읽기는
    // uniform 테이블을 지나지 않는다).
    if (PortParameterNamed(text)) {
        Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
        return ErrorValue();
    }

    // 단계 반복 정보는 시뮬레이션 단계 스크립트만 읽는다(08.32.6절 PUD513).
    if (!stage_ && MapIsSimStageConstant(text)) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, node, pin, text);
        return ErrorValue();
    }

    // 표 타입 검사는 별칭 전 이름으로 한다(Engine.<이름>.X → Engine.Emitter.X — PU4e1).
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(text);
    StringBuilder<> tableName(allocator_);
    if (constant == nullptr && EngineTableName(text, tableName)) {
        constant = FindPlumeEngineConstant(tableName.View());
    }

    if (constant != nullptr) {
        auto constantType = PlumeEngineConstantType(*constant);
        if (!constantType) {
            if (constantType.Error() == ErrorCode::OutOfMemory) {
                outOfMemory_ = true;
            }

            Report(PlumeCompileMessageCode::InternalError, node, pin, text);
            return ErrorValue();
        }

        if (constantType.Value() != type) {
            Report(PlumeCompileMessageCode::ConstantTypeMismatch, node, pin, text);
            return ErrorValue();
        }
    }

    if (IsInstanceParameter(text, type)) {
        return ParameterValue(text, type, node, pin);
    }

    // 같은 이름이 이미 매개변수면 이 읽기는 열이 될 수 없는 다른 타입(포트·객체)이다.
    for (const PlumeCompiledParameter& parameter : parameters_) {
        if (NameTextEquals(parameter.name.View(), text)) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
            return ErrorValue();
        }
    }

    return UniformValue(text, type, false, Span<const uint8>(), node, pin);
}

bool PlumeScriptTranslator::IsInstanceParameter(StringView text, PlumeTypeId type) const noexcept {
    if (request_.role != PlumeScriptRole::SystemSpawn &&
        request_.role != PlumeScriptRole::SystemUpdate) {
        return false;
    }

    // 데이터셋 열이 될 수 없는 타입(포트·객체 — PU8)은 uniform 그대로다. half 성분 타입은 float
    // 열로 넓힌다(Docs/Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md
    // 12.12.10절 PUD548 — uniform이면 묶음 첫 인스턴스 값을 모두가 읽는다).
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return false;
    }

    StringView rest;
    if (TranslatorFirstSegmentIs(text, TranslatorUserNamespace, rest)) {
        return true;
    }

    // 컬렉션 읽기도 인스턴스마다 다른 저장소(컴포넌트 override)와 tile을 읽는다(PUD539·PUD541).
    if (detail::IsPlumeCollectionName(text)) {
        return true;
    }

    StringView member;
    StringView tail;
    if (!TranslatorFirstSegmentIs(text, TranslatorEngineNamespace, rest) ||
        !rest.Split(TranslatorNameSeparator, member, tail, StringComparison::CaseSensitive)) {
        return false;
    }

    if (EqualsIgnoringAsciiCase(member, MapOwnerNamespace) ||
        EqualsIgnoringAsciiCase(member, TranslatorSystemNamespace) ||
        EqualsIgnoringAsciiCase(member, TranslatorEmitterNamespace)) {
        return true;
    }

    for (const PlumeStageEmitter& emitter : request_.emitters) {
        if (EqualsIgnoringAsciiCase(member, emitter.name)) {
            return true;
        }
    }

    return false;
}

uint32 PlumeScriptTranslator::ParameterValue(StringView text, PlumeTypeId type, Guid node,
                                             Name pin) noexcept {
    for (usize index = 0; index < parameters_.Size(); ++index) {
        if (!NameTextEquals(parameters_[index].name.View(), text)) {
            continue;
        }

        if (parameters_[index].type != type) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
            return ErrorValue();
        }

        return parameterValues_[index];
    }

    // 같은 이름의 외부 uniform(기본값이 빈 것 — 즉시 상수는 기본값이 있다)은 열이 될 수 없는 다른
    // 타입으로 먼저 읽은 것이다.
    for (const PlumeCompiledUniform& uniform : uniforms_) {
        if (uniform.defaultValue.IsEmpty() && NameTextEquals(uniform.name.View(), text)) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
            return ErrorValue();
        }
    }

    Array<PlumeIrType> types(allocator_);
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !ComponentTypes(type, types)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
        return ErrorValue();
    }

    // 첫 매개변수면 데이터셋 1을 입력 0개로 선언한다(매개변수가 없는 스크립트는 데이터셋 하나).
    // 데이터셋 0 하나만 앞서 선언하므로 새 번호는 MapParameterDataSet이어야 한다.
    if (!parameterSetDeclared_) {
        if (builder_.AddDataSet(PlumeVmDataSetLayout{}) != MapParameterDataSet) {
            Report(PlumeCompileMessageCode::InternalError, node, pin, MapParameterSetSubject);
            return ErrorValue();
        }

        parameterSetDeclared_ = true;
    }

    // half 성분은 float 열로 넓혀 그 변수 float 열 끝에 둔다(PlumeHalfColumns::Float — 성분 차례는
    // float → int32 → half 그대로).
    const uint16 floats = static_cast<uint16>(layout->floatOffsets.Size());
    const uint16 ints = static_cast<uint16>(layout->int32Offsets.Size());
    const uint16 halves = static_cast<uint16>(layout->halfOffsets.Size());
    if (static_cast<uint32>(parameterFloats_) + floats + halves > NumericLimits<uint16>::Max() ||
        static_cast<uint32>(parameterInts_) + ints > NumericLimits<uint16>::Max()) {
        Report(PlumeCompileMessageCode::ScriptTooLarge, node, pin, MapParameterLimitSubject);
        return ErrorValue();
    }

    builder_.ExtendInputs(MapParameterDataSet, PlumeVmComponentKind::Float,
                          static_cast<uint16>(floats + halves));
    builder_.ExtendInputs(MapParameterDataSet, PlumeVmComponentKind::Int32, ints);
    Array<PlumeIrValue> components(allocator_);
    bool ok = true;
    for (uint16 index = 0; index < floats; ++index) {
        ok = ok &&
             components.TryPushBack(builder_.Input(MapParameterDataSet, PlumeVmComponentKind::Float,
                                                   static_cast<uint16>(parameterFloats_ + index)));
    }

    for (uint16 index = 0; index < ints; ++index) {
        const uint16 column = static_cast<uint16>(parameterInts_ + index);
        ok =
            ok && components.TryPushBack(types[floats + index] == PlumeIrType::Bool
                                             ? builder_.InputBool(MapParameterDataSet, column)
                                             : builder_.Input(MapParameterDataSet,
                                                              PlumeVmComponentKind::Int32, column));
    }

    for (uint16 index = 0; index < halves; ++index) {
        ok = ok && components.TryPushBack(
                       builder_.Input(MapParameterDataSet, PlumeVmComponentKind::Float,
                                      static_cast<uint16>(parameterFloats_ + floats + index)));
    }

    parameterFloats_ = static_cast<uint16>(parameterFloats_ + floats + halves);
    parameterInts_ = static_cast<uint16>(parameterInts_ + ints);
    PlumeCompiledParameter parameter(allocator_);
    parameter.type = type;
    const uint32 value = ok ? MakeValue(type, components.View()) : FrontNone;
    if (!ok || !parameter.name.TryAppend(text) || !parameters_.TryPushBack(Move(parameter)) ||
        !parameterValues_.TryPushBack(value)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return value;
}

uint32 PlumeScriptTranslator::UniformValue(StringView text, PlumeTypeId type, bool rapid,
                                           Span<const uint8> defaultBytes, Guid node,
                                           Name pin) noexcept {
    for (usize index = 0; index < uniforms_.Size(); ++index) {
        if (!NameTextEquals(uniforms_[index].name.View(), text)) {
            continue;
        }

        if (uniforms_[index].type != type) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
            return ErrorValue();
        }

        return uniformValues_[index];
    }

    Array<PlumeIrType> types(allocator_);
    if (!ComponentTypes(type, types)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
        return ErrorValue();
    }

    PlumeCompiledUniform uniform(allocator_);
    uniform.type = type;
    uniform.slotCount = static_cast<uint32>(types.Size());
    Array<PlumeIrValue> components(allocator_);
    for (usize index = 0; index < types.Size(); ++index) {
        const uint32 slot = builder_.AddUniform(types[index]);
        if (index == 0) {
            uniform.firstSlot = slot;
        }

        if (!components.TryPushBack(builder_.Uniform(slot))) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    // 즉시 상수 기본값은 처음 읽은 곳의 기본값 byte, 없으면 타입 0이다(6.12.7절).
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    bool filled = true;
    if (rapid && !defaultBytes.IsEmpty()) {
        filled = static_cast<bool>(uniform.defaultValue.TryAppend(defaultBytes));
    } else if (rapid && layout != nullptr) {
        filled = static_cast<bool>(uniform.defaultValue.TryResize(layout->valueBytes));
    }

    const uint32 value = MakeValue(type, components.View());
    if (!filled || !uniform.name.TryAppend(text) || !uniforms_.TryPushBack(Move(uniform)) ||
        !uniformValues_.TryPushBack(value)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return value;
}

uint32 PlumeScriptTranslator::ReadAttribute(Name name, StringView text, PlumeTypeId type,
                                            uint32 defaultValue, Guid node, Name pin) noexcept {
    // DirectSet 단계는 Input 노드 Attribute 용도·수식 이름으로도 입자를 읽지 못한다(PUD507 —
    // ReadParameter와 같은 검사, 이 길은 그것을 거치지 않는다).
    if (stageBlocksParticles_ && MapIsAttribute(text)) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, node, pin, text);
        return ErrorValue();
    }

    // Input 노드 Attribute 용도도 수식 이름을 가른다(맵 사슬이 없으므로 head는 없다 — PU4d2).
    Name source;
    const FrontModifier modifier = ModifierOf(text, source, node, pin);
    if (modifier != FrontModifier::None) {
        return ReadModified(name, text, modifier, source, type, FrontNone, defaultValue, node, pin);
    }

    // 영속 ID 검사는 갱신 단계 AttributeNotWritten보다 먼저다(06.12.11 PU4e2).
    if (PersistentIdsMissing(text, node, pin)) {
        return ErrorValue();
    }

    if (spawn_ && !instance_ &&
        (text == TranslatorParticleIdName || text == TranslatorParticleUniqueIdName)) {
        return SpawnIdentity(name, text, type, node, pin);
    }

    if (!NoteRead(name)) {
        return ErrorValue();
    }

    // 생성 단계: 아직 쓰지 않은 속성은 기본값이다.
    if (spawn_) {
        if (defaultValue != FrontNone) {
            return Retype(defaultValue, PlumePinTypeRef{type, false}, node, pin);
        }

        return AttributeDefault(text, type, node, pin);
    }

    // 갱신 단계: 데이터셋 입력이다.
    const FrontAttribute* attribute = FindAttribute(name);
    if (attribute == nullptr) {
        // 처음 번역은 쓰는 속성을 아직 모른다(두 번째 번역이 판정한다). if 합치기의 쓰지 않은
        // 쪽은 사용자 읽기가 아니고, 어느 커밋도 쓰지 않은 속성이라 그 값은 커밋 출력에 닿지
        // 않는다(닿으면 쓴 속성이다 — PU4d4d). 다듬기가 버린 속성도 남길 출력에 닿지 않는다.
        if (collect_ || codeMergeRead_ || Discarded(name)) {
            return ZeroValue(PlumePinTypeRef{type, false}, node, pin);
        }

        // 시스템 합성의 모으기 컴파일은 갱신만 읽는 속성을 미룬다(입자 생성이 기본값을 쓴다 —
        // 6.12.13절 PU4f1b, UE BuildMissingDefaults).
        if (DefersMissing(text)) {
            return ReadMissing(name, text, type, defaultValue, node, pin);
        }

        Report(PlumeCompileMessageCode::AttributeNotWritten, node, pin, text);
        return ErrorValue();
    }

    if (attribute->type != type) {
        Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
        return ErrorValue();
    }

    // 갱신이 먼저 읽고 나중에 쓰는 속성도 생성 기본값을 남긴다(값은 데이터셋 입력 그대로 — UE
    // GetDefaultValuePin, 6.12.13절 PU4f1b).
    if (!collect_ && !codeMergeRead_ && DefersMissing(text) &&
        !RecordMissing(name, text, type, defaultValue, node, pin)) {
        return ErrorValue();
    }

    return AttributeInput(*attribute);
}

bool PlumeScriptTranslator::PersistentIdsMissing(StringView text, Guid node, Name pin) noexcept {
    if (instance_ || text != TranslatorParticleIdName ||
        FindAttribute(particleIdName_) != nullptr) {
        return false;
    }

    Report(PlumeCompileMessageCode::PersistentIdsRequired, node, pin, text);
    return true;
}

uint32 PlumeScriptTranslator::SpawnIdentity(Name name, StringView text, PlumeTypeId type, Guid node,
                                            Name pin) noexcept {
    const bool unique = text == TranslatorParticleUniqueIdName;
    const PlumeTypeId expected = unique ? PlumeTypes::Int : PlumeTypes::Id;
    if (type != expected) {
        ReportName(PlumeCompileMessageCode::TypeMismatch, node, pin, name);
        return ErrorValue();
    }

    uint32& cached = unique ? spawnUniqueId_ : spawnId_;
    if (cached != FrontNone) {
        return cached;
    }

    if (!unique) {
        const PlumeIrValue acquired = builder_.AcquireId(0);
        const PlumeIrValue parts[] = {builder_.Project(acquired, 0), builder_.Project(acquired, 1)};
        cached = MakeValue(PlumeTypes::Id, Span<const PlumeIrValue>(parts));
        return cached;
    }

    // UE Context.Map.Particles.UniqueID = Engine_Emitter_TotalSpawnedParticles + ExecIndex()(별칭
    // 뒤 이름 — 이미터 이름이 없으면 Engine.Emitter.TotalSpawnedParticles).
    const StringView emitter = frames_[0].emitter;
    StringBuilder<> total(allocator_);
    if (!total.TryAppend(TranslatorEngineNamespace) || !total.TryAppend(TranslatorNameSeparator) ||
        !total.TryAppend(emitter.IsEmpty() ? TranslatorEmitterNamespace : emitter) ||
        !total.TryAppend(TranslatorNameSeparator) ||
        !total.TryAppend(TranslatorTotalSpawnedMember)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    const uint32 spawned = ReadExternal(total.View(), PlumeTypes::Int, node, pin);
    if (values_[spawned].IsError()) {
        return spawned;
    }

    const PlumeIrValue operands[] = {Components(spawned)[0], builder_.ExecIndex()};
    const PlumeIrValue sum = builder_.Compute(PlumeVmOp::AddI, operands);
    cached = MakeValue(PlumeTypes::Int, Span<const PlumeIrValue>(&sum, 1));
    return cached;
}

uint32 PlumeScriptTranslator::AttributeInput(const FrontAttribute& attribute) noexcept {
    // clearEachFrame 구조체(SpawnInfo)는 입력을 읽지 않고 성분마다 0이다 — 갱신 읽기·Initial·
    // Previous·쓰지 않은 커밋의 통과 값 모두(06.12.23절 PUD124, UE NiagaraClearEachFrame).
    // Update link 문맥은 입력을 읽는다(link가 생성 끝 값으로 바꾼다 — UE MapUpdate.Particles 복사,
    // 08.18.2절).
    if (PlumeTypeRegistry::ClearsEachFrame(attribute.type) &&
        request_.spawnLink != PlumeSpawnLink::Update) {
        return ZeroValue(PlumePinTypeRef{attribute.type, false}, Guid{}, Name());
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(attribute.storage);
    Array<PlumeIrType> types(allocator_);
    if (layout == nullptr || !ComponentTypes(attribute.type, types)) {
        return ErrorValue();
    }

    Array<PlumeIrValue> components(allocator_);
    bool ok = true;
    usize component = 0;
    for (usize index = 0; index < layout->floatOffsets.Size(); ++index, ++component) {
        ok = ok && components.TryPushBack(
                       builder_.Input(0, PlumeVmComponentKind::Float,
                                      static_cast<uint16>(attribute.floatStart + index)));
    }

    for (usize index = 0; index < layout->int32Offsets.Size(); ++index, ++component) {
        const uint16 column = static_cast<uint16>(attribute.intStart + index);
        ok = ok &&
             components.TryPushBack(types[component] == PlumeIrType::Bool
                                        ? builder_.InputBool(0, column)
                                        : builder_.Input(0, PlumeVmComponentKind::Int32, column));
    }

    for (usize index = 0; index < layout->halfOffsets.Size(); ++index, ++component) {
        ok = ok &&
             components.TryPushBack(builder_.Input(
                 0, PlumeVmComponentKind::Half, static_cast<uint16>(attribute.halfStart + index)));
    }

    if (!ok) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return MakeValue(attribute.type, components.View());
}

bool PlumeScriptTranslator::DefersMissing(StringView text) const noexcept {
    return request_.deferMissingAttributes &&
           (request_.role == PlumeScriptRole::ParticleUpdate ||
            request_.role == PlumeScriptRole::ParticleEvent ||
            request_.role == PlumeScriptRole::ParticleSimulationStage) &&
           MapIsAttribute(text);
}

bool PlumeScriptTranslator::IsExternalName(StringView text) const noexcept {
    return MapStartsWithAny(text, Span<const StringView>(MapConstantNamespaces)) ||
           (!instance_ && IsParentName(text));
}

Name PlumeScriptTranslator::MapGetDefaultPin(uint32 node, Name output) noexcept {
    const Span<const nodegraph::PinDescriptor> pins = Pins(node);
    usize outputIndex = 0;
    bool found = false;
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        if (pin.key == output) {
            found = true;
            break;
        }

        ++outputIndex;
    }

    if (!found) {
        return Name();
    }

    usize inputIndex = 0;
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction != nodegraph::PinDirection::Input || pin.key == sourcePin_) {
            continue;
        }

        if (inputIndex == outputIndex) {
            return pin.key;
        }

        ++inputIndex;
    }

    return Name();
}

PlumeDefaultMode
PlumeScriptTranslator::GraphModeOf(uint32 node, Name output, PlumePinTypeRef type,
                                   const PlumeCompileVariable*& variable) noexcept {
    variable = FindVariable(nodes_[node].frame, output, type.type);
    return variable != nullptr ? variable->mode : PlumeDefaultMode::Value;
}

bool PlumeScriptTranslator::MissingDefaultFrom(uint32 node, Name output, Name pin,
                                               PlumeTypeId pinType, PlumeTypeId type, uint32 depth,
                                               PlumeMissingAttribute& missing) noexcept {
    // 핀마다 그 그래프 테이블의 모드다(UE HandleReadUnknownMissingDefault를 되풀이마다 다시
    // 부른다): Binding은 binding 이름에서 멈추고(되풀이하지 않는다), Custom은 연결된 맵 읽기 이름을
    // 더해 외부 상수가 아니면 그 기본값 핀으로 되풀이한다. Value·빈 binding·FailIfPreviouslyNotSet·
    // 변수 없음은 연결을 따라가지 않는다. 이름은 커밋이 푼다(즉시 묶음 속성·외부 상수 — 규칙 5).
    const PlumeCompileVariable* variable = nullptr;
    const PlumeDefaultMode mode =
        GraphModeOf(node, output, PlumePinTypeRef{pinType, false}, variable);
    if (mode == PlumeDefaultMode::Binding && !variable->binding.IsNone() &&
        !missing.bindings.TryPushBack(PlumeMissingBinding{variable->binding, pinType})) {
        outOfMemory_ = true;
        return false;
    }

    const FrontSource source = ResolveSource(node, pin);
    PlumeNodeKind kind = PlumeNodeKind::Input;
    if (mode == PlumeDefaultMode::Custom && source.kind == FrontSource::Kind::Node &&
        KindOf(source.node, kind) && kind == PlumeNodeKind::MapGet) {
        const nodegraph::PinDescriptor* output = FindPin(source.node, source.pin);
        const Name bound =
            AliasName(source.node, source.pin, GraphNodeOf(source.node).id, source.pin);
        if (output != nullptr && !bound.IsNone()) {
            const PlumeTypeId boundType = PlumePinTypeOf(output->type).type;
            if (!missing.bindings.TryPushBack(PlumeMissingBinding{bound, boundType})) {
                outOfMemory_ = true;
                return false;
            }

            NameLease lease;
            if (IsExternalName(NameText(bound, lease))) {
                return true;
            }

            // 검증이 순환을 막으므로 깊이는 노드 수를 넘지 못한다(넘으면 계약 위반 — 크게
            // 알린다).
            const Name inner = MapGetDefaultPin(source.node, source.pin);
            if (!inner.IsNone() && depth + 1 > nodes_.Size()) {
                Report(PlumeCompileMessageCode::GraphCycle, GraphNodeOf(source.node).id, inner,
                       StringView());
                return false;
            }

            if (!inner.IsNone() && !MissingDefaultFrom(source.node, source.pin, inner, boundType,
                                                       type, depth + 1, missing)) {
                return false;
            }
        }
    }

    // 안쪽 핀의 저장 값이 먼저다(연결된 핀도 자신의 저장 값이 있다 — UE 핀 기본값). 연결 없는 핀은
    // 근원 자리(비활성 노드 통과 입력 포함)의 저장 값이다.
    if (!missing.defaultValue.IsEmpty() || pinType != type ||
        source.kind == FrontSource::Kind::Error) {
        return true;
    }

    const uint32 storedNode = source.kind == FrontSource::Kind::Default ? source.node : node;
    const Name storedPin = source.kind == FrontSource::Kind::Default ? source.pin : pin;
    Span<const uint8> bytes;
    bool valid = true;
    if (FindStoredValue(storedNode, storedPin, bytes, valid) && valid &&
        !missing.defaultValue.TryAppend(bytes)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::RecordMissing(Name name, StringView text, PlumeTypeId type,
                                          uint32 defaultValue, Guid node, Name pin) noexcept {
    for (const PlumeMissingAttribute& missing : missing_) {
        if (missing.name != name) {
            continue;
        }

        if (missing.type != type) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
            return false;
        }

        return true;
    }

    PlumeMissingAttribute missing(allocator_);
    missing.name = name;
    missing.type = type;
    if (readDefaultNode_ != FrontNone) {
        // 맵 읽기: 첫 접촉 핀이다. 묶음은 핀 연결과 MapGet 그래프 테이블의 원래 모드로 정하고
        // (UE InitializeParameterMapDefaults — 06.12.20절 PUD116 규칙 3), 기본값은 핀부터 UE
        // 순회다(규칙 4).
        const PlumeCompileVariable* variable = nullptr;
        const PlumeDefaultMode mode = GraphModeOf(readDefaultNode_, readDefaultOutput_,
                                                  PlumePinTypeRef{type, false}, variable);
        const bool linked =
            ResolveSource(readDefaultNode_, readDefaultPin_).kind != FrontSource::Kind::Default;
        missing.hasPin = true;
        missing.immediate = !linked && mode != PlumeDefaultMode::Binding &&
                            mode != PlumeDefaultMode::FailIfPreviouslyNotSet;
        if (!MissingDefaultFrom(readDefaultNode_, readDefaultOutput_, readDefaultPin_, type, type,
                                0, missing)) {
            return false;
        }
    } else if (defaultValue != FrontNone && !values_[defaultValue].IsError()) {
        // Input 노드 Attribute 용도·코드 노드 맵 읽기: 저장 기본값이다(연결 기본값·모드가 없다 —
        // 즉시 묶음). 기본값 입력이 없는 읽기(binding 안쪽 읽기)는 핀 없는 첫 접촉이다(규칙 2).
        missing.hasPin = true;
        const FrontValue& entry = values_[defaultValue];
        if (entry.stored && entry.type == type &&
            !missing.defaultValue.TryAppend(
                storedBytes_.View().Slice(entry.storedOffset, entry.storedSize))) {
            outOfMemory_ = true;
            return false;
        }
    }

    if (!missing_.TryPushBack(Move(missing))) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

uint32 PlumeScriptTranslator::ReadMissing(Name name, StringView text, PlumeTypeId type,
                                          uint32 defaultValue, Guid node, Name pin) noexcept {
    if (!RecordMissing(name, text, type, defaultValue, node, pin)) {
        return ErrorValue();
    }

    // 모으기 번역의 값이다(최종 갱신은 데이터셋에서 읽는다): 기본값 입력, 없으면 읽기 규칙 5.
    if (defaultValue != FrontNone) {
        return Retype(defaultValue, PlumePinTypeRef{type, false}, node, pin);
    }

    return AttributeDefault(text, type, node, pin);
}

bool PlumeScriptTranslator::MissingDefault(const FrontAttribute& attribute, StringView text,
                                           uint32 head, Guid node, uint32& value) noexcept {
    for (const PlumeMissingAttribute& missing : request_.missingDefaults) {
        if (missing.name != attribute.name) {
            continue;
        }

        // 계약 위반은 크게 드러낸다(조용히 표 기본값으로 바꾸지 않는다).
        if (missing.type != attribute.type) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, Name(), text);
            value = ErrorValue();
            return true;
        }

        // UE BuildMissingDefaults(생성 본문 뒤): binding 이름은 UniqueVarToChunk(즉시 묶음 속성 —
        // 생성 본문이 끝난 때의 맵 값), 다음 외부 상수다. 그 밖(미룸 속성·지역 이름)은 다음
        // 이름이다(06.12.20절 PUD116 규칙 5).
        const PlumePinTypeRef type{attribute.type, false};
        for (const PlumeMissingBinding& binding : missing.bindings) {
            NameLease lease;
            const StringView bound = NameText(binding.name, lease);
            uint32 found = FrontNone;
            if (ImmediateValue(binding.name, head, node, found)) {
                // UE 조회는 이름·타입 쌍이다(타입이 다르면 다음 이름).
                if (!values_[found].IsError() && values_[found].type != attribute.type) {
                    continue;
                }
            } else if (request_.localSpace && binding.type == PlumeTypes::Position &&
                       EqualsIgnoringAsciiCase(bound, TranslatorSimulationPositionName)) {
                // 시뮬레이션 위치는 로컬 공간이면 0이다(UE HandleBoundConstantVariableToDataSetRead
                // — AttributeDefault와 같다).
                found = ZeroValue(PlumePinTypeRef{binding.type, false}, node, Name());
            } else if (IsExternalName(bound)) {
                found = ReadParameter(binding.name, binding.type, head, FrontNone, node, Name());
            } else {
                continue;
            }

            value = Retype(found, type, node, Name());
            return true;
        }

        value = MissingFallback(missing, text, node);
        return true;
    }

    return false;
}

bool PlumeScriptTranslator::ImmediateValue(Name bound, uint32 head, Guid node,
                                           uint32& value) noexcept {
    // 즉시 묶음은 1차 데이터셋 속성만이다(수식 속성은 UE 초기값 묶음, 엔진 배정 id는 원본·엔진
    // 값 길 — 둘 다 UniqueVarToChunk에 없다).
    NameLease lease;
    const StringView text = NameText(bound, lease);
    if (!MapIsAttribute(text) || EngineManagedAttribute(text)) {
        return false;
    }

    // 생성 단계 히스토리가 먼저다(UE 첫 묶음 — 쓰기만 한 속성·binding 안쪽 읽기는 핀 없음 =
    // 즉시). 첫 읽기가 미룸이면 즉시 묶음이 아니다.
    for (const Name deferred : spawnDeferred_) {
        if (deferred == bound) {
            return false;
        }
    }

    if (LatestWrite(head, bound, value) || FindImplicit(bound, value)) {
        return true;
    }

    // 생성이 닿지 않은 속성은 다른 단계 히스토리다: 미룬 원소면 그 묶음, 갱신이 쓰기만 한 속성은
    // 핀 없는 즉시 묶음이다.
    for (const PlumeMissingAttribute& missing : request_.missingDefaults) {
        if (missing.name != bound) {
            continue;
        }

        if (!missing.immediate) {
            return false;
        }

        value = MissingFallback(missing, text, node);
        return true;
    }

    const FrontAttribute* attribute = FindAttribute(bound);
    if (attribute == nullptr) {
        return false;
    }

    value = AttributeDefault(text, attribute->type, node, Name());
    return true;
}

uint32 PlumeScriptTranslator::MissingFallback(const PlumeMissingAttribute& missing, StringView text,
                                              Guid node) noexcept {
    const PlumePinTypeRef type{missing.type, false};
    if (!missing.defaultValue.IsEmpty()) {
        return BytesValue(type, missing.defaultValue.View(), node, Name());
    }

    // 핀이 있으면 UE MapGet 핀이 속성 기본값으로 채워진 값(읽기 규칙 5), 없으면 UE 타입
    // 기본값이다(PUD116 규칙 6).
    return missing.hasPin ? AttributeDefault(text, missing.type, node, Name())
                          : TypeDefaultValue(missing.type, node, Name());
}

uint32 PlumeScriptTranslator::TypeDefaultValue(PlumeTypeId type, Guid node, Name pin) noexcept {
    // 핀 없는 즉시 묶음 읽기의 UE 값이다(GetConstant → GetHlslDefaultForType 11082 — 색 1, quat
    // 항등, 그 밖 0).
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
        return ErrorValue();
    }

    Array<uint8> bytes(allocator_);
    if (!bytes.TryResize(layout->valueBytes)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    const auto setFloat = [&](usize component, float value) noexcept {
        platform::MemoryCopy(bytes.Data() + layout->floatOffsets[component], &value, sizeof(value));
    };
    if (type == PlumeTypes::Color) {
        for (usize component = 0; component < layout->floatOffsets.Size(); ++component) {
            setFloat(component, 1.0f);
        }
    } else if (type == PlumeTypes::Quat) {
        setFloat(MapQuatW, 1.0f);
    }

    // 그 밖(행렬 (float4x4)0·enum (int)0 포함)은 0이다.

    return BytesValue(PlumePinTypeRef{type, false}, bytes.View(), node, pin);
}

uint32 PlumeScriptTranslator::AttributeDefault(StringView text, PlumeTypeId type, Guid node,
                                               Name pin) noexcept {
    const PlumeAttributeDefault* entry = FindPlumeAttributeDefault(text);
    if (entry == nullptr || entry->type != type) {
        return ZeroValue(PlumePinTypeRef{type, false}, node, pin);
    }

    if (!entry->source.IsEmpty()) {
        // 위치 기본값 근원 SimulationPosition은 로컬 공간이면 0이다(UE GetConstant — PU4e1).
        if (request_.localSpace && entry->source == TranslatorSimulationPositionName) {
            return ZeroValue(PlumePinTypeRef{type, false}, node, pin);
        }

        return ReadExternal(entry->source, type, node, pin);
    }

    Array<PlumeIrType> types(allocator_);
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !ComponentTypes(type, types)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
        return ErrorValue();
    }

    Array<PlumeIrValue> components(allocator_);
    bool ok = true;
    const usize floats = layout->floatOffsets.Size();
    for (usize index = 0; index < types.Size(); ++index) {
        if (index < floats) {
            ok = ok && components.TryPushBack(builder_.ConstantFloat(entry->floats[index]));
        } else {
            const int32 value = entry->ints[index - floats];
            ok = ok && components.TryPushBack(types[index] == PlumeIrType::Bool
                                                  ? builder_.ConstantBool(value != 0)
                                                  : builder_.ConstantInt(value));
        }
    }

    if (!ok) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return MakeValue(type, components.View());
}

uint32 PlumeScriptTranslator::WriteParameter(uint32 at, uint32 head, Name name, Name original,
                                             uint32 value, Guid node, Name pin,
                                             bool staticWrite) noexcept {
    NameLease lease;
    const StringView text = NameText(name, lease);
    // 입자 단계의 별칭 전 System.·Emitter.는 외부 상수다(UE IsExternalConstantNamespace — 이름공간
    // 검사보다 먼저, 별칭 전 이름).
    if (!instance_) {
        NameLease originalLease;
        const StringView originalText = NameText(original, originalLease);
        if (originalText.StartsWith(MapSystemPrefix, StringComparison::CaseSensitive) ||
            originalText.StartsWith(MapEmitterPrefix, StringComparison::CaseSensitive)) {
            Report(PlumeCompileMessageCode::ExternalConstantWrite, node, pin, originalText);
            return head;
        }
    }

    if (MapStartsWithAny(text, Span<const StringView>(MapConstantNamespaces))) {
        Report(PlumeCompileMessageCode::ExternalConstantWrite, node, pin, text);
        return head;
    }

    // 막힌 이름공간 쓰기는 Warning이고 그 쓰기를 버린다(UE InvalidNamespaceWriteSeverity — PUD86).
    if (WriteForbidden(at, text)) {
        Report(PlumeCompileMessageCode::InvalidWriteNamespace, node, pin, text);
        return head;
    }

    // 입자 스크립트의 Particles. 포트 쓰기는 막는다(포트는 데이터셋 열이 될 수 없고 그 이름을 읽는
    // 길도 없다 — PUD256).
    if (!instance_ && values_[value].IsPort() && IsDataSetName(text)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, values_[value].type);
        return head;
    }

    // DirectSet 단계는 입자 속성을 쓰지 못한다(PUD507).
    if (stageBlocksParticles_ && MapIsAttribute(text)) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, node, pin, text);
        return head;
    }

    Name source;
    const bool modified =
        MapIsAttribute(text) && ModifierOf(text, source, node, pin) != FrontModifier::None;
    // 수식 속성은 엔진이 채운다(PUD72).
    if (text == TranslatorParticleIdName || text == TranslatorParticleUniqueIdName || modified) {
        Report(PlumeCompileMessageCode::EngineManagedWrite, node, pin, text);
        return head;
    }

    // DirectSet 단계는 입자를 남기거나 죽이지 못한다(입자 데이터셋을 출력하지 않음 — PUD507).
    if (stageBlocksParticles_ && name == dataInstanceAlive_) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, node, pin, text);
        return head;
    }

    const FrontValue written = values_[value];
    if (!written.IsError() && name == dataInstanceAlive_ && written.type != PlumeTypes::Bool) {
        Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
        return head;
    }

    if (!written.IsError()) {
        // static 여부도 타입이다(UE static int와 int는 다른 타입 — 10.17.2절).
        for (uint32 entry = head; entry != FrontNone; entry = entries_[entry].parent) {
            const FrontMapEntry& earlierEntry = entries_[entry];
            const FrontValue& earlier = values_[earlierEntry.value];
            if (earlierEntry.name == name && !earlier.IsError() &&
                (earlier.type != written.type || earlierEntry.staticWrite != staticWrite)) {
                Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
                return head;
            }
        }

        const FrontAttribute* attribute = IsDataSetName(text) ? FindAttribute(name) : nullptr;
        if (attribute != nullptr && attribute->type != written.type) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
            return head;
        }
    }

    FrontMapEntry entry;
    entry.parent = head;
    entry.name = name;
    entry.value = value;
    entry.staticWrite = staticWrite;
    if (!entries_.TryPushBack(entry)) {
        outOfMemory_ = true;
        return head;
    }

    return static_cast<uint32>(entries_.Size() - 1);
}

bool PlumeScriptTranslator::LatestWrite(uint32 head, Name name, uint32& value) const noexcept {
    for (uint32 entry = head; entry != FrontNone; entry = entries_[entry].parent) {
        if (entries_[entry].name == name) {
            value = entries_[entry].value;
            return true;
        }
    }

    return false;
}

bool PlumeScriptTranslator::CommitStatics(uint32 head, Guid node) noexcept {
    // 사슬의 같은 이름 쓰기를 모두 본다(가장 늦은 쓰기만이 아니다 — UE는 쓰기마다 비교, NHT:6409).
    for (uint32 entry = head; entry != FrontNone; entry = entries_[entry].parent) {
        const FrontMapEntry& write = entries_[entry];
        const FrontValue& value = values_[write.value];
        NameLease lease;
        const StringView text = NameText(write.name, lease);
        if (!write.staticWrite || value.IsError() || !value.isStatic || !IsDataSetName(text)) {
            continue;
        }

        PlumeStaticVariableWrite* recorded = nullptr;
        for (PlumeStaticVariableWrite& earlier : staticWritten_) {
            recorded = earlier.name == write.name ? &earlier : recorded;
        }

        if (recorded == nullptr) {
            if (!staticWritten_.TryPushBack(
                    PlumeStaticVariableWrite{write.name, value.type, value.staticValue})) {
                return false;
            }
        } else if (recorded->value != value.staticValue) {
            Report(PlumeCompileMessageCode::StaticVariableInconsistent, node, Name(), text);
        }
    }

    return true;
}

bool PlumeScriptTranslator::Commit(uint32 head, Guid node) noexcept {
    if (!CommitStatics(head, node) || !NotePortWrites(head)) {
        outOfMemory_ = true;
        return true;
    }

    // 쓴 데이터셋 속성(가장 늦은 쓰기만 — 시스템·이미터 단계는 인스턴스 이름).
    for (uint32 entry = head; entry != FrontNone; entry = entries_[entry].parent) {
        NameLease lease;
        const FrontMapEntry& write = entries_[entry];
        // 포트 쓰기는 사슬에만 남는다(layout 열·사슬 쓰기 기록이 아니다 — 9.8.4절 쓰기).
        if (!IsDataSetName(NameText(write.name, lease)) || values_[write.value].IsError() ||
            values_[write.value].IsPort()) {
            continue;
        }

        // 다듬기가 버린 속성 쓰기는 커밋하지 않는다(06.12.11 PU4e2b).
        bool seen = Discarded(write.name);
        for (const PlumeScriptAttribute& attribute : written_) {
            seen = seen || attribute.name == write.name;
        }

        if (!seen &&
            !written_.TryPushBack(PlumeScriptAttribute{write.name, values_[write.value].type})) {
            outOfMemory_ = true;
            return true;
        }

        // 입자 생성 단계의 사슬 쓰기는 갱신 단계 FailIfPreviouslyNotSet 읽기의 앞선 쓰기다(UE
        // ValidateFailIfPreviouslyNotSet — 보이는 입력 핀 쓰기, 06.12.20절 PUD116 규칙 7).
        bool chained = !spawn_ || instance_ || Discarded(write.name);
        for (const Name name : chainWritten_) {
            chained = chained || name == write.name;
        }

        if (!chained && !chainWritten_.TryPushBack(write.name)) {
            outOfMemory_ = true;
            return true;
        }
    }

    uint32 alive = FrontNone;
    PlumeIrValue mask = builder_.ConstantBool(true);
    if (LatestWrite(head, dataInstanceAlive_, alive) && !values_[alive].IsError()) {
        // 쓰기가 bool만 받는다(WriteParameter) — 성분은 bool 하나다.
        mask = Components(alive)[0];
        writesAlive_ = true;
    } else if (request_.spawnLink == PlumeSpawnLink::Update) {
        // 쓰지 않았으면 처음 값 = 생성 쪽 마스크 자리다(UE MapUpdate.DataInstance 옮기기).
        const uint32 initial = LinkSlotValue(PlumeLinkSlot::SpawnAlive);
        if (!values_[initial].IsError()) {
            mask = Components(initial)[0];
        }
    }

    // 이벤트 쓰기는 입자 데이터셋 출력 앞이다(UE 스크립트 끝 WriteDataSet — 08.21.3절).
    CommitEvents();
    // DirectSet 단계는 입자 데이터셋을 출력하지 않는다(입자 쓰기는 위에서 막았다 — PUD507).
    if (stageBlocksParticles_) {
        return true;
    }

    builder_.AcquireIndex(0, mask);
    if (collect_) {
        return true;
    }

    uint32 idValue = FrontNone;

    for (const FrontAttribute& attribute : attributes_) {
        uint32 value = FrontNone;
        NameLease lease;
        const StringView text = NameText(attribute.name, lease);
        Name source;
        const FrontModifier modifier =
            MapIsAttribute(text) ? ModifierOf(text, source, node, Name()) : FrontModifier::None;
        if (modifier != FrontModifier::None) {
            // 수식 속성은 쓰기가 없고 원본 값으로 커밋한다(6.12.9절 PU4d2).
            value = CommitModified(attribute, modifier, source, head, node);
            if (value == FrontNone) {
                continue;
            }
        } else if (!LatestWrite(head, attribute.name, value)) {
            // 생성 단계 엔진 배정 값(UE AcquireID·UniqueID 계수기 — PU4e2), 그 밖의 생성 단계는
            // 앞선 읽기가 정한 값(떨어진 값 기록 — PUD62), 없으면 기본값 표다.
            if (spawn_ && !instance_ &&
                (text == TranslatorParticleIdName || text == TranslatorParticleUniqueIdName)) {
                value = SpawnIdentity(attribute.name, text, attribute.type, node, Name());
            } else if (!spawn_) {
                value = AttributeInput(attribute);
            } else if (!FindImplicit(attribute.name, value)) {
                // 갱신만 읽는 속성은 합성이 넘긴 기본값이다(6.12.13절 PU4f1b).
                if (!MissingDefault(attribute, text, head, node, value)) {
                    value = AttributeDefault(text, attribute.type, node, Name());
                }
            } else if (!values_[value].IsError() && values_[value].type != attribute.type) {
                // 타입이 다른 읽기는 그 자리에서 TypeMismatch로 알렸다.
                continue;
            }
        }

        if (values_[value].IsError()) {
            continue;
        }

        // 영속 ID는 커밋 뒤 ID 표를 갱신한다(UE UpdateID — index 성분).
        if (!instance_ && attribute.name == particleIdName_) {
            idValue = value;
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(attribute.storage);
        const Span<const PlumeIrValue> components = Components(value);
        if (layout == nullptr) {
            continue;
        }

        usize component = 0;
        for (usize index = 0; index < layout->floatOffsets.Size(); ++index) {
            builder_.Output(0, PlumeVmComponentKind::Float,
                            static_cast<uint16>(attribute.floatStart + index),
                            components[component++]);
        }

        for (usize index = 0; index < layout->int32Offsets.Size(); ++index) {
            builder_.Output(0, PlumeVmComponentKind::Int32,
                            static_cast<uint16>(attribute.intStart + index),
                            components[component++]);
        }

        for (usize index = 0; index < layout->halfOffsets.Size(); ++index) {
            builder_.Output(0, PlumeVmComponentKind::Half,
                            static_cast<uint16>(attribute.halfStart + index),
                            components[component++]);
        }
    }

    if (idValue != FrontNone) {
        builder_.UpdateId(0, Components(idValue)[0]);
    }

    return true;
}

} // namespace rocks::plume_compiler_detail
