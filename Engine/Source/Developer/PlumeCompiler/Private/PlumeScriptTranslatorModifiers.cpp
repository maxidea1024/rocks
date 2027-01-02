#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeAttributeDefaults.h>

// 단계 스크립트 번역기의 수식 속성(Particles.Initial.·Particles.Previous.)이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md PU4d2, UE IsInitialValue·
// IsPreviousValue·GetSourceForInitialValue·HandlePreviousValuesForSpawn·BuildMissingDefaults).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView ModifierInitialSegment = "Initial";
constexpr StringView ModifierPreviousSegment = "Previous";

// text가 Particles.<수식어>.<꼬리>면 수식어를 돌려주고 tail을 채운다(수식어 대소문자 무시 — UE
// 비교와 같다). 꼬리가 없으면 보통 이름이다.
FrontModifier ModifierSplit(StringView text, StringView& tail) noexcept {
    StringView first;
    StringView rest;
    if (!text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive) ||
        first != TranslatorParticlesNamespace) {
        return FrontModifier::None;
    }

    StringView second;
    if (!rest.Split(TranslatorNameSeparator, second, tail, StringComparison::CaseSensitive) ||
        tail.IsEmpty()) {
        return FrontModifier::None;
    }

    if (EqualsIgnoringAsciiCase(second, ModifierInitialSegment)) {
        return FrontModifier::Initial;
    }

    return EqualsIgnoringAsciiCase(second, ModifierPreviousSegment) ? FrontModifier::Previous
                                                                    : FrontModifier::None;
}

// 같은 code·subject 메시지가 이미 있는가(커밋이 읽기 자리에서 알린 결함을 다시 알리지 않게).
bool ModifierReported(Span<const PlumeCompileMessage> messages, PlumeCompileMessageCode code,
                      StringView subject) noexcept {
    for (const PlumeCompileMessage& message : messages) {
        if (message.code == code && message.subject.View() == subject) {
            return true;
        }
    }

    return false;
}

} // namespace

FrontModifier PlumeScriptTranslator::ModifierOf(StringView text, Name& source, Guid node,
                                                Name pin) noexcept {
    StringView tail;
    const FrontModifier modifier = ModifierSplit(text, tail);
    source = Name();
    if (modifier == FrontModifier::None) {
        return modifier;
    }

    StringBuilder<> sourceText(allocator_);
    if (!sourceText.TryAppend(TranslatorParticlesNamespace) ||
        !sourceText.TryAppend(TranslatorNameSeparator) || !sourceText.TryAppend(tail)) {
        outOfMemory_ = true;
        return modifier;
    }

    auto interned = request_.registry.Names().TryIntern(sourceText.View());
    if (!interned) {
        outOfMemory_ = outOfMemory_ || interned.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, node, pin, sourceText.View());
        return modifier;
    }

    source = interned.Value();
    return modifier;
}

bool PlumeScriptTranslator::EventOverwritesModifier(FrontModifier modifier) const noexcept {
    // 시뮬레이션 단계는 수식 열을 덮어쓰지 않는다(UE SimStage bCopyPreviousParams 거짓 —
    // 08.32.6절).
    if (stage_) {
        return false;
    }

    if (modifier == FrontModifier::Previous) {
        return request_.eventSpawn;
    }

    return modifier == FrontModifier::Initial && request_.eventSpawn &&
           request_.updateInitialValues;
}

bool PlumeScriptTranslator::EngineManagedAttribute(StringView text) const noexcept {
    StringView tail;
    return ModifierSplit(text, tail) != FrontModifier::None || text == TranslatorParticleIdName ||
           text == TranslatorParticleUniqueIdName;
}

bool PlumeScriptTranslator::NoteRead(Name name) noexcept {
    for (const Name read : read_) {
        if (read == name) {
            return true;
        }
    }

    if (!read_.TryPushBack(name)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::NoteCommitted(Name name, PlumeTypeId type) noexcept {
    // 다듬기가 버린 수식 속성은 커밋하지 않는다(06.12.11 PU4e2b).
    if (Discarded(name)) {
        return true;
    }

    for (const PlumeScriptAttribute& attribute : written_) {
        if (attribute.name == name) {
            return true;
        }
    }

    if (!written_.TryPushBack(PlumeScriptAttribute{name, type})) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

PlumeTypeId PlumeScriptTranslator::ModifierSourceType(Name source, StringView sourceText,
                                                      uint32 head) const noexcept {
    uint32 value = FrontNone;
    if ((LatestWrite(head, source, value) || FindImplicit(source, value)) &&
        !values_[value].IsError()) {
        return values_[value].type;
    }

    const FrontAttribute* attribute = FindAttribute(source);
    if (attribute != nullptr) {
        return attribute->type;
    }

    const PlumeAttributeDefault* entry = FindPlumeAttributeDefault(sourceText);
    return entry != nullptr ? entry->type : PlumeTypeId();
}

bool PlumeScriptTranslator::ModifierSourceUnsupported(StringView text, StringView sourceText,
                                                      Guid node, Name pin) noexcept {
    StringView innerTail;
    if (ModifierSplit(sourceText, innerTail) != FrontModifier::None) {
        // Particles.Initial.Previous.X 같은 이중 수식이다.
        if (!ModifierReported(messages_.View(), PlumeCompileMessageCode::UnsupportedFeature,
                              text)) {
            Report(PlumeCompileMessageCode::UnsupportedFeature, node, pin, text);
        }

        return true;
    }

    // 영속 ID가 꺼진 Particles.ID 원본은 PersistentIdsRequired다(06.12.11 PU4e2 — 보통 읽기와 같은
    // subject, 한 번).
    if (!instance_ && sourceText == TranslatorParticleIdName &&
        FindAttribute(particleIdName_) == nullptr) {
        if (!ModifierReported(messages_.View(), PlumeCompileMessageCode::PersistentIdsRequired,
                              sourceText)) {
            Report(PlumeCompileMessageCode::PersistentIdsRequired, node, pin, sourceText);
        }

        return true;
    }

    return false;
}

uint32 PlumeScriptTranslator::ReadModified(Name name, StringView text, FrontModifier modifier,
                                           Name source, PlumeTypeId type, uint32 head,
                                           uint32 defaultValue, Guid node, Name pin) noexcept {
    if (source == Name()) {
        return ErrorValue();
    }

    NameLease sourceLease;
    const StringView sourceText = NameText(source, sourceLease);
    if (ModifierSourceUnsupported(text, sourceText, node, pin)) {
        return ErrorValue();
    }

    // 수식을 읽으면 원본도 읽은 것이다(속성 다듬기가 원본을 지우지 않게 — UE
    // NiagaraAttributeTrimmer).
    if (!NoteRead(name) || !NoteRead(source)) {
        return ErrorValue();
    }

    // 이 단계가 커밋하는 수식 속성은 쓰는 속성처럼 layout에 모은다(생성은 둘, 갱신은 Previous,
    // 처리기는 끝에 덮어쓰는 열 — 08.21.3절).
    const bool commits = event_ || stage_ ? EventOverwritesModifier(modifier)
                                          : spawn_ || modifier == FrontModifier::Previous;
    if (commits && !NoteCommitted(name, type)) {
        return ErrorValue();
    }

    // 수식 속성 자체가 layout에 있으면 그 타입, 원본 타입을 알면 그 타입과 같아야 한다.
    const FrontAttribute* own = FindAttribute(name);
    const PlumeTypeId sourceType = ModifierSourceType(source, sourceText, head);
    if ((own != nullptr && own->type != type) || (sourceType.IsValid() && sourceType != type)) {
        Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
        return ErrorValue();
    }

    // 생성 단계: 그 시점 원본 읽기와 같다(쓴 값, 떨어진 값 기록, 읽는 핀의 기본값 입력, 기본값
    // 표 — PUD71). 원본 읽기라 떨어진 값 기록도 원본 이름으로 남는다(PUD62).
    if (spawn_) {
        return ReadParameter(source, type, head, defaultValue, node, pin);
    }

    // 갱신 단계: Previous는 원본의 데이터셋 입력, Initial은 수식 속성 자체의 데이터셋 입력이다.
    // 처리기·시뮬레이션 단계는 둘 다 저장된 열 그대로다(갱신의 Previous 바꿈 없음 — 08.21.3절·
    // 08.32.6절).
    const bool previous = modifier == FrontModifier::Previous && !event_ && !stage_;
    const FrontAttribute* attribute = previous ? FindAttribute(source) : own;
    if (attribute == nullptr) {
        if (collect_ || Discarded(previous ? source : name)) {
            // 처음 번역은 layout을 아직 모른다(두 번째 번역이 판정한다). 다듬기가 버린 열은 남길
            // 출력에 닿지 않는다.
            return ZeroValue(PlumePinTypeRef{type, false}, node, pin);
        }

        Report(PlumeCompileMessageCode::AttributeNotWritten, node, pin,
               previous ? sourceText : text);
        return ErrorValue();
    }

    if (attribute->type != type) {
        Report(PlumeCompileMessageCode::TypeMismatch, node, pin, text);
        return ErrorValue();
    }

    return AttributeInput(*attribute);
}

uint32 PlumeScriptTranslator::CommitModified(const FrontAttribute& attribute,
                                             FrontModifier modifier, Name source, uint32 head,
                                             Guid node) noexcept {
    NameLease lease;
    const StringView text = NameText(attribute.name, lease);
    if (source == Name()) {
        return FrontNone;
    }

    NameLease sourceLease;
    const StringView sourceText = NameText(source, sourceLease);
    if (ModifierSourceUnsupported(text, sourceText, node, Name())) {
        return FrontNone;
    }

    const PlumeTypeId sourceType = ModifierSourceType(source, sourceText, head);
    if (sourceType.IsValid() && sourceType != attribute.type) {
        if (!ModifierReported(messages_.View(), PlumeCompileMessageCode::TypeMismatch, text)) {
            Report(PlumeCompileMessageCode::TypeMismatch, node, Name(), text);
        }

        return FrontNone;
    }

    // 처리기는 덮어쓰지 않는 열을 입력 그대로 넘기고(attributesWritten에 없다), 덮어쓰는 열은
    // 끝의 원본 값이다(쓴 값, 없으면 원본 입력 — UE HandlePreviousValuesForSpawn·
    // EventSpawnInitialAttribWrites, 08.21.3절).
    if ((event_ || stage_) && !EventOverwritesModifier(modifier)) {
        return AttributeInput(attribute);
    }

    // 갱신 Initial은 입력을 그대로 넘긴다(새 값을 쓰지 않으므로 attributesWritten에 없다).
    if (!spawn_ && !event_ && modifier == FrontModifier::Initial) {
        return AttributeInput(attribute);
    }

    uint32 value = FrontNone;
    if (spawn_) {
        // 생성 끝의 원본 값이다(UE HandlePreviousValuesForSpawn·BuildMissingDefaults의 끝 복사):
        // 쓴 값, 떨어진 값 기록, 기본값 표 순이다.
        if (!LatestWrite(head, source, value) && !FindImplicit(source, value)) {
            value = AttributeDefault(sourceText, attribute.type, node, Name());
        }
    } else if (!event_ || !LatestWrite(head, source, value)) {
        // 갱신 Previous·처리기가 쓰지 않은 원본은 원본의 시작 값(데이터셋 입력)이다(처리기가 쓴
        // 원본은 위 LatestWrite의 끝 값).
        const FrontAttribute* sourceAttribute = FindAttribute(source);
        if (sourceAttribute == nullptr) {
            if (!ModifierReported(messages_.View(), PlumeCompileMessageCode::AttributeNotWritten,
                                  sourceText)) {
                Report(PlumeCompileMessageCode::AttributeNotWritten, node, Name(), sourceText);
            }

            return FrontNone;
        }

        value = AttributeInput(*sourceAttribute);
    }

    if (!NoteCommitted(attribute.name, attribute.type)) {
        return FrontNone;
    }

    return value;
}

} // namespace rocks::plume_compiler_detail
