#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Plume/PlumeEngineConstants.h>

// 단계 스크립트 번역기의 스크립트 변수 기본값 모드다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md PU4f2c1, UE GetGraphDefaultMode·HandleParameterRead의 Binding·
// FailIfPreviouslyNotSet 길, 함수 호출 입구의 기본값 처리).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView ModeNpcNamespace = "NPC";
// UE GetOldPositionTypeVariables다: vec3 변수가 이 이름에 묶이면 position으로 읽는다(옛 자산의
// vec3 입력이 지금 position인 이름에 묶인 경우 — 시뮬레이션 공간 값은 같은 float 셋이다).
constexpr StringView ModeOldPositionNames[] = {
    "Particles.Position",    "Particles.Initial.Position",        "Particles.Previous.Position",
    "StackContext.Position", "StackContext.Initial.Position",     "StackContext.Previous.Position",
    "Engine.Owner.Position", "Engine.Emitter.SimulationPosition",
};

bool ModeIsOldPosition(StringView text) noexcept {
    for (const StringView name : ModeOldPositionNames) {
        if (text == name) {
            return true;
        }
    }

    return false;
}

// 모듈 별칭에 따라 바뀌는 이름인가(AliasName 규칙 — 첫 마디 Module, 엔진 이름이 아니면 둘째 마디
// Module). UE 입구는 이런 이름만 그 호출 문맥에서 푼다(bIsAliased).
bool ModeIsModuleAliased(StringView text) noexcept {
    StringView first;
    StringView rest;
    if (!text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive)) {
        return false;
    }

    if (EqualsIgnoringAsciiCase(first, TranslatorModuleNamespace)) {
        return true;
    }

    if (EqualsIgnoringAsciiCase(first, TranslatorEngineNamespace)) {
        return false;
    }

    StringView second;
    StringView tail;
    return rest.Split(TranslatorNameSeparator, second, tail, StringComparison::CaseSensitive) &&
           EqualsIgnoringAsciiCase(second, TranslatorModuleNamespace);
}

// 첫 마디가 segment인가(대소문자 무시 — 이름공간 비교).
bool ModeNamespaceIs(StringView text, StringView segment) noexcept {
    StringView rest;
    return TranslatorFirstSegmentIs(text, segment, rest);
}

} // namespace

uint32 PlumeScriptTranslator::DefaultsFrame(uint32 node, Name key) const noexcept {
    uint32 frame = nodes_[node].frame;
    NameLease keyLease;
    if (frames_[frame].depth <= TranslatorTopLevelDepth ||
        ModeIsModuleAliased(NameText(key, keyLease))) {
        return frame;
    }

    while (frames_[frame].depth > TranslatorTopLevelDepth) {
        frame = frames_[frame].parent;
    }

    return frame;
}

const PlumeCompileVariable* PlumeScriptTranslator::FindVariable(uint32 frame, Name key,
                                                                PlumeTypeId type) noexcept {
    const Span<const PlumeCompileVariable> variables = frames_[frame].variables;
    if (variables.IsEmpty()) {
        return nullptr;
    }

    // 매개변수 이름은 byte 비교다(Name 동등 비교는 대소문자를 무시한다 — PUD103과 같다).
    NameLease keyLease;
    const StringView keyText = NameText(key, keyLease);
    for (const PlumeCompileVariable& variable : variables) {
        if (variable.type != type) {
            continue;
        }

        NameLease lease;
        if (NameText(variable.name, lease) == keyText) {
            return &variable;
        }
    }

    return nullptr;
}

PlumeDefaultMode PlumeScriptTranslator::MapGetMode(const PlumeCompileVariable* variable,
                                                   PlumePinTypeRef type, Name name,
                                                   StringView aliased) const noexcept {
    if (variable == nullptr) {
        return PlumeDefaultMode::Value;
    }

    switch (variable->mode) {
    case PlumeDefaultMode::Binding:
        // 빈 binding은 Value다(UE DefaultBinding.IsValid 검사). static 읽기, 외부 상수 이름·남김
        // mask는 binding을 보지 않는다(UE static 길·외부 상수 길이 binding보다 먼저다).
        return variable->binding.IsNone() || type.isStatic || IsExternalName(aliased) ||
                       name == dataInstanceAlive_
                   ? PlumeDefaultMode::Value
                   : PlumeDefaultMode::Binding;
    case PlumeDefaultMode::Custom:
        // static 읽기는 기본값 모드를 순회에 쓰지 않는다(UE MakeStaticVariableDirect).
        return type.isStatic ? PlumeDefaultMode::Value : PlumeDefaultMode::Custom;
    default:
        break;
    }

    return variable->mode;
}

bool PlumeScriptTranslator::ModeSupported(uint32 node, uint32 frame, PlumeDefaultMode mode,
                                          PlumeDefaultMode ownMode, Name key, Name name,
                                          StringView aliased, PlumePinTypeRef type, bool rapid,
                                          uint32 head, Guid id) noexcept {
    NameLease keyLease;
    const StringView keyText = NameText(key, keyLease);
    // 깊이 2 이상 함수의 별칭 없는 이름은 입구가 모듈 테이블로 풀지만, UE는 MapGet 자리에서도 제
    // 그래프 모드를 본다(FailIfPreviouslyNotSet 진단 — 7351). 제 테이블의 Value가 아닌 모드는
    // PU17까지 막는다.
    if (frame != nodes_[node].frame && ownMode != PlumeDefaultMode::Value) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, key, keyText);
        return false;
    }

    if (mode == PlumeDefaultMode::Value) {
        return true;
    }

    // Custom은 기본값 핀이 연결된 읽기다(연결 없는 Custom은 LowerMapGet이 Value로 읽는다 — 06.12.17
    // 규칙 1·2). 속성 판정은 읽기 길과 같다(ReadsAttribute — 시스템·이미터 단계 Emitter. 접두
    // 포함). 속성 이름 변수(PUD108 — 06.12.17 PU4f2d1b): 생성 단계는 Binding·연결 Custom을
    // 받는다(수식 속성·엔진 배정 id는 원본·엔진 값 길이 먼저라 막는다). uniform으로 읽는 인스턴스
    // 이름의 Binding은 값에 닿지 않아 막는다(연결 Custom은 분류가 DefaultPinLinkIgnored로 알린다).
    // 입자 갱신 단계 속성은 LowerMapGet이 모드 없이 읽는다(06.12.20절 PUD116 — static 읽기만 여기
    // 온다).
    // 시스템·이미터 갱신 단계 Custom은 연결 그래프를 컴파일하지 않고, Binding은 막는다.
    // FailIfPreviouslyNotSet은 아래 규칙이 속성과 그 밖 이름을 함께 정한다.
    const bool attribute = ReadsAttribute(aliased);
    const bool custom = mode == PlumeDefaultMode::Custom;
    const bool binding = mode == PlumeDefaultMode::Binding;
    bool supported = binding || custom;
    if (attribute) {
        const bool uniformRead = instance_ && !collect_ && FindAttribute(name) == nullptr;
        if (uniformRead || !spawn_) {
            supported = custom;
        } else {
            supported = (binding || custom) && !EngineManagedAttribute(aliased);
        }
    }

    if (mode == PlumeDefaultMode::FailIfPreviouslyNotSet) {
        // 진단이 나지 않는 경우만 Value로 컴파일한다(규칙 3 — 진단은 PU17). 앞선 쓰기는 사슬
        // 쓰기와 보이는 기본값 핀 읽기의 기록이다(숨은 핀 기록은 UE에서 명시 정의가 아니다).
        // 속성 이름도 같다(06.12.16절 규칙 5 개정 — PUD409): 앞서 설정되었으면 보통 속성 읽기다
        // (UE는 모드를 읽기에 쓰지 않고 진단만 한다 — 7360–7368). 수식 속성은 원본 이름으로 찾는다.
        const Name search = FailIfNotSetSearchName(name, aliased, id, key);
        if (search.IsNone()) {
            return false;
        }

        uint32 written = FrontNone;
        bool set = LatestWrite(head, search, written);
        for (const FrontMapEntry& entry : implicit_) {
            set = set || (entry.name == search && !entry.hidden);
        }

        // 입자 갱신 단계 속성(여기는 static 읽기만 온다)은 입자 생성의 사슬 쓰기 이름도 본다
        // (6.12.20절 규칙 7 — 데이터셋 읽기 길과 같은 판정).
        if (attribute && !spawn_ && !instance_) {
            for (const Name spawned : request_.spawnWrittenAttributes) {
                set = set || spawned == search;
            }
        }

        const bool dependencyFree = ModeNamespaceIs(keyText, TranslatorEngineNamespace) ||
                                    ModeNamespaceIs(keyText, TranslatorUserNamespace) ||
                                    ModeNamespaceIs(keyText, ModeNpcNamespace) ||
                                    FindPlumeEngineConstant(keyText) != nullptr;
        const bool staticSkipped =
            type.isStatic && (ModeNamespaceIs(keyText, TranslatorUserNamespace) ||
                              ModeNamespaceIs(keyText, TranslatorModuleNamespace));
        supported = set || rapid || dependencyFree || staticSkipped;
    }

    if (!supported) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, key, keyText);
    }

    return supported;
}

Name PlumeScriptTranslator::FailIfNotSetSearchName(Name name, StringView text, Guid id,
                                                   Name pin) noexcept {
    Name source;
    if (!ReadsAttribute(text) || ModifierOf(text, source, id, pin) == FrontModifier::None) {
        return name;
    }

    return source;
}

bool PlumeScriptTranslator::DefaultPinHidden(Name key,
                                             const PlumeCompileVariable* variable) const noexcept {
    // UE SynchronizeDefaultInputPin: 엔진 이름은 늘 숨고(418–423), 그래프 테이블의 원래 모드가
    // Binding·FailIfPreviouslyNotSet이면 숨는다(448–454).
    NameLease keyLease;
    if (ModeNamespaceIs(NameText(key, keyLease), TranslatorEngineNamespace)) {
        return true;
    }

    return variable != nullptr && (variable->mode == PlumeDefaultMode::Binding ||
                                   variable->mode == PlumeDefaultMode::FailIfPreviouslyNotSet);
}

PlumeTypeId PlumeScriptTranslator::BindingReadType(Name binding, PlumeTypeId type) const noexcept {
    NameLease lease;
    return type == PlumeTypes::Vec3 && ModeIsOldPosition(NameText(binding, lease))
               ? PlumeTypes::Position
               : type;
}

uint32 PlumeScriptTranslator::ReadBound(uint32 node, uint32 frame,
                                        const PlumeCompileVariable& variable, Name name,
                                        PlumeTypeId type, uint32 head, Guid id, Name pin) noexcept {
    // 스택 override 쓰기·앞 읽기가 정한 값이 먼저다(읽기 규칙 1·2 — UE LastSetChunkIdx).
    uint32 written = FrontNone;
    if (ReadWritten(name, type, head, id, pin, written)) {
        return written;
    }

    // 옛 위치 고침은 별칭 전 이름으로 본다.
    NameLease bindingLease;
    const StringView bindingText = NameText(variable.binding, bindingLease);
    const PlumeTypeId readType = BindingReadType(variable.binding, type);
    const bool oldPosition = readType != type;
    // binding 이름이 컴파일 상수면 그 값이다(UE 안쪽 HandleParameterRead가
    // GetLiteralConstantVariable· HandleBoundConstantVariableToDataSetRead를 사슬보다 먼저 본다 —
    // 별칭 전 이름, 맵 읽기).
    uint32 value = FrontNone;
    if (ReadCompileConstant(node, variable.binding, PlumePinTypeRef{readType, false}, id, pin, true,
                            value)) {
        if (values_[value].IsError()) {
            // 상수 오류는 이미 보고했다(binding 실패가 아니다).
            return value;
        }
    } else {
        value = ReadBindingName(frame, variable.binding, readType, head, id, pin);
        if (value == FrontNone) {
            // 맵 오류는 이미 보고했다(binding 실패가 아니다).
            return ErrorValue();
        }

        if (values_[value].IsError()) {
            Report(PlumeCompileMessageCode::CannotFindBinding, id, pin, bindingText);
            return value;
        }
    }

    if (oldPosition) {
        // position 값을 같은 성분의 vec3로 받는다(시뮬레이션 공간 float 셋).
        Array<PlumeIrValue> parts(allocator_);
        if (!parts.TryAppend(Components(value))) {
            outOfMemory_ = true;
            return ErrorValue();
        }

        value = MakeValue(PlumeTypes::Vec3, parts.View());
    }

    // 생성 단계 속성의 binding 값은 속성 읽기 길(ReadAttribute)을 지나지 않으므로 읽은 속성에 직접
    // 넣는다(PUD108 — 앞 쓰기가 정한 값은 읽은 속성이 아니다). 입자 생성 단계에서 정해진 값은 단계
    // 끝 생성 값이므로 쓴 속성이기도 하다(UE 입구가 맵에 쓴다 — 합성 layout에 든다). 인스턴스
    // 이름은 layout이 쓴 이름에서 오고 그 밖은 uniform이다(PU4e1 규칙 6 — 그대로).
    NameLease nameLease;
    if (ReadsAttribute(NameText(name, nameLease)) &&
        (!NoteRead(name) || (spawn_ && !instance_ && !NoteCommitted(name, type)))) {
        return ErrorValue();
    }

    // 정해진 값은 떨어진 값 기록에 남는다(UE ParamMapSetVariablesToChunks — 같은 입력의 다른
    // 읽기도 같은 값).
    return RecordImplicit(name, value);
}

uint32 PlumeScriptTranslator::ReadBindingName(uint32 frame, Name binding, PlumeTypeId type,
                                              uint32 head, Guid id, Name pin) noexcept {
    // 호출 틀은 입구에서 푼다(호출이 받은 맵 — 모듈이 bound 이름을 먼저 써도 쓰기 전 값이다). 단계·
    // 이미터 틀은 MapGet 자리에서 푼다(UE는 입구 처리가 모듈 별칭이 있는 호출에서만이다).
    uint32 readHead = head;
    const uint32 caller = frames_[frame].caller;
    if (caller != FrontNone) {
        const uint32 entry =
            InputValue(caller, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
        if (values_[entry].IsError()) {
            return FrontNone;
        }

        readHead = values_[entry].map;
    }

    // binding 이름도 기본값 틀 문맥으로 별칭을 푼다(UE 입구 HandleParameterRead가 그 호출 문맥의
    // ResolveAliases — StackContext.는 틀 문맥 이름공간).
    const Name bound = AliasNameIn(frame, binding, id, pin);
    if (bound.IsNone()) {
        return ErrorValue();
    }

    // 안쪽 읽기는 기본값 핀이 없다: 생성 단계에서 아무도 쓰지 않은 속성은 타입 0이다(UE GetConstant
    // — 속성 기본값 테이블을 쓰지 않는다). 그 밖은 읽기 규칙 그대로다(규칙 7도 0). 0은 그 길에서만
    // 만든다.
    uint32 fallback = FrontNone;
    uint32 existing = FrontNone;
    NameLease boundLease;
    if (spawn_ && !LatestWrite(readHead, bound, existing) && !FindImplicit(bound, existing) &&
        ReadsAttribute(NameText(bound, boundLease))) {
        fallback = ZeroValue(PlumePinTypeRef{type, false}, id, pin);
    }

    // 안쪽 읽기의 기록은 숨은 기록이다(UE 기본값 핀 nullptr — 명시 정의가 아니다).
    const bool hidden = recordHidden_;
    recordHidden_ = true;
    const uint32 value = ReadParameter(bound, type, readHead, fallback, id, pin);
    recordHidden_ = hidden;
    return value;
}

} // namespace rocks::plume_compiler_detail
