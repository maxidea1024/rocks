#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Plume/PlumeEngineConstants.h>

// 단계 스크립트 번역기의 스크립트 변수 기본값 모드다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md PU4f2c1, UE GetGraphDefaultMode·HandleParameterRead의 Binding·
// FailIfPreviouslyNotSet 길, 함수 호출 입구의 기본값 처리).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView ModeParticlesPrefix = "Particles.";
constexpr StringView ModeUserNamespace = "User";
constexpr StringView ModeNpcNamespace = "NPC";
// 기본값을 입구에서 푸는 모듈 깊이다(UE top-level 함수 호출 — 별칭 없는 이름은 여기서 한 번 푼다).
constexpr uint32 ModeTopLevelDepth = 1;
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

// 첫 마디가 segment인가(대소문자 무시 — 이름공간 비교).
bool ModeNamespaceIs(StringView text, StringView segment) noexcept {
    StringView rest;
    return TranslatorFirstSegmentIs(text, segment, rest);
}

} // namespace

uint32 PlumeScriptTranslator::DefaultsFrame(uint32 node, Name key) const noexcept {
    uint32 frame = nodes_[node].frame;
    if (frames_[frame].depth <= ModeTopLevelDepth || IsModuleInputName(key)) {
        return frame;
    }

    while (frames_[frame].depth > ModeTopLevelDepth) {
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
                                          Name key, Name name, StringView aliased,
                                          PlumePinTypeRef type, bool rapid, uint32 head,
                                          Guid id) noexcept {
    NameLease keyLease;
    const StringView keyText = NameText(key, keyLease);
    // 깊이 2 이상 함수의 별칭 없는 이름은 입구가 모듈 표로 풀지만, UE는 MapGet 자리에서도 제 그래프
    // 모드를 본다(FailIfPreviouslyNotSet 진단 — 7351). 제 표의 Value가 아닌 모드는 PU17까지 막는다.
    if (frame != nodes_[node].frame) {
        const PlumeCompileVariable* own = FindVariable(nodes_[node].frame, key, type.type);
        if (MapGetMode(own, type, name, aliased) != PlumeDefaultMode::Value) {
            Report(PlumeCompileMessageCode::UnsupportedFeature, id, key, keyText);
            return false;
        }
    }

    if (mode == PlumeDefaultMode::Value) {
        return true;
    }

    // 속성 이름 변수의 모드는 생성 단계 미루기(PU4f1b)와 함께 정한다(규칙 5).
    const bool attribute =
        aliased.StartsWith(ModeParticlesPrefix, StringComparison::CaseSensitive) ||
        (instance_ && IsInstanceName(aliased));
    bool supported = !attribute && mode == PlumeDefaultMode::Binding;
    if (!attribute && mode == PlumeDefaultMode::FailIfPreviouslyNotSet) {
        // 진단이 나지 않는 경우만 Value로 컴파일한다(규칙 3 — 진단은 PU17). 앞선 쓰기는 사슬
        // 쓰기와 보이는 기본값 핀 읽기의 기록이다(숨은 핀 기록은 UE에서 명시 정의가 아니다).
        uint32 written = FrontNone;
        bool set = LatestWrite(head, name, written);
        for (const FrontMapEntry& entry : implicit_) {
            set = set || (entry.name == name && !entry.hidden);
        }

        const bool dependencyFree = ModeNamespaceIs(keyText, TranslatorEngineNamespace) ||
                                    ModeNamespaceIs(keyText, ModeUserNamespace) ||
                                    ModeNamespaceIs(keyText, ModeNpcNamespace) ||
                                    FindPlumeEngineConstant(keyText) != nullptr;
        const bool staticSkipped =
            type.isStatic && (ModeNamespaceIs(keyText, ModeUserNamespace) ||
                              ModeNamespaceIs(keyText, TranslatorModuleNamespace));
        supported = set || rapid || dependencyFree || staticSkipped;
    }

    if (!supported) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, key, keyText);
    }

    return supported;
}

uint32 PlumeScriptTranslator::ReadBound(uint32 node, uint32 frame,
                                        const PlumeCompileVariable& variable, Name name,
                                        PlumeTypeId type, uint32 head, Guid id, Name pin) noexcept {
    // 스택 override 쓰기·앞 읽기가 정한 값이 먼저다(읽기 규칙 1·2 — UE LastSetChunkIdx).
    uint32 written = FrontNone;
    if (ReadWritten(name, type, head, id, pin, written)) {
        return written;
    }

    // 호출 틀은 입구에서 푼다(호출이 받은 맵 — 모듈이 bound 이름을 먼저 써도 쓰기 전 값이다). 단계·
    // 이미터 틀은 MapGet 자리에서 푼다(UE는 입구 처리가 모듈 별칭이 있는 호출에서만이다).
    uint32 readHead = head;
    const uint32 caller = frames_[frame].caller;
    if (caller != FrontNone) {
        const uint32 entry =
            InputValue(caller, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
        if (values_[entry].IsError()) {
            // 맵 오류는 이미 보고했다(binding 실패가 아니다).
            return ErrorValue();
        }

        readHead = values_[entry].map;
    }

    // binding 이름도 별칭을 푼다(UE HandleParameterRead가 ResolveAliases — StackContext.는 틀
    // 문맥 이름공간). 옛 위치 고침은 별칭 전 이름으로 본다.
    NameLease bindingLease;
    const StringView bindingText = NameText(variable.binding, bindingLease);
    const bool oldPosition = type == PlumeTypes::Vec3 && ModeIsOldPosition(bindingText);
    const PlumeTypeId readType = oldPosition ? PlumeTypes::Position : type;
    const Name bound = AliasName(node, variable.binding, id, pin);
    uint32 value = ErrorValue();
    if (!bound.IsNone()) {
        // 안쪽 읽기는 기본값 핀이 없다: 생성 단계에서 아무도 쓰지 않은 이름은 타입 0이다(UE
        // GetConstant — 속성 기본값 표를 쓰지 않는다). 그 밖은 읽기 규칙 그대로다(규칙 7도 0).
        const uint32 fallback =
            spawn_ ? ZeroValue(PlumePinTypeRef{readType, false}, id, pin) : FrontNone;
        value = ReadParameter(bound, readType, readHead, fallback, id, pin);
    }

    if (values_[value].IsError()) {
        Report(PlumeCompileMessageCode::CannotFindBinding, id, pin, bindingText);
        return value;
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

    // 정해진 값은 떨어진 값 기록에 남는다(UE ParamMapSetVariablesToChunks — 같은 입력의 다른
    // 읽기도 같은 값).
    return RecordImplicit(name, value);
}

} // namespace rocks::plume_compiler_detail
