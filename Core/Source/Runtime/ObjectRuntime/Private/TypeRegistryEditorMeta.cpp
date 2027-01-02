#include "TypeRegistryEditorMeta.h"

#include "TypeRegistryRegisterInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>

namespace rocks::detail {

namespace {

// 타입 등록 진단 범주다.
inline constexpr LogCategory LogTypeRegistry{"Object.TypeRegistry"};

constexpr usize AlignEditorMetaOffset(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

bool SameText(Span<const char> left, Span<const char> right) noexcept {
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

// 숫자 한정자가 맞는 대상 종류의 분류다.
enum class NumberClass : uint8 {
    None,
    Signed,
    Unsigned,
    Real,
    // struct 대상(숫자 struct — 멤버 종류는 MetaCompiler가 본다): 세 종류 모두 받는다.
    Any,
};

NumberClass ClassOf(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        return NumberClass::Signed;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        return NumberClass::Unsigned;
    case ValueKind::Float32:
    case ValueKind::Float64:
        return NumberClass::Real;
    case ValueKind::Struct:
        return NumberClass::Any;
    default:
        return NumberClass::None;
    }
}

// number가 대상 종류 kind의 값으로 맞는지다(종류·폭·유한).
bool FitsTarget(const EditNumber& number, ValueKind kind) noexcept {
    const NumberClass target = ClassOf(kind);
    switch (number.kind) {
    case EditNumber::Kind::None:
        return true;
    case EditNumber::Kind::Int: {
        if (target == NumberClass::Any) {
            return true;
        }

        if (target != NumberClass::Signed) {
            return false;
        }

        const int64 value = number.integer;
        switch (kind) {
        case ValueKind::Int8:
            return value >= NumericLimits<int8>::Min() && value <= NumericLimits<int8>::Max();
        case ValueKind::Int16:
            return value >= NumericLimits<int16>::Min() && value <= NumericLimits<int16>::Max();
        case ValueKind::Int32:
            return value >= NumericLimits<int32>::Min() && value <= NumericLimits<int32>::Max();
        default:
            return true;
        }
    }
    case EditNumber::Kind::UInt: {
        if (target == NumberClass::Any) {
            return true;
        }

        if (target != NumberClass::Unsigned) {
            return false;
        }

        const uint64 value = number.unsignedValue;
        switch (kind) {
        case ValueKind::UInt8:
            return value <= NumericLimits<uint8>::Max();
        case ValueKind::UInt16:
            return value <= NumericLimits<uint16>::Max();
        case ValueKind::UInt32:
            return value <= NumericLimits<uint32>::Max();
        default:
            return true;
        }
    }
    case EditNumber::Kind::Float:
        // Float32 필드의 한정자는 float로 반올림한 값이다(EditorMetadata 2.3절 — 생성 코드가 그렇게
        // 낸다).
        return (target == NumberClass::Real || target == NumberClass::Any) &&
               math::IsFinite(number.real) &&
               (kind != ValueKind::Float32 ||
                static_cast<double>(static_cast<float>(number.real)) == number.real);
    }

    return false;
}

// 같은 종류 두 숫자의 비교다(-1·0·1). 종류가 다르면 2(비교 불가)다.
int32 Compare(const EditNumber& left, const EditNumber& right) noexcept {
    if (left.kind != right.kind) {
        return 2;
    }

    switch (left.kind) {
    case EditNumber::Kind::Int:
        return left.integer < right.integer ? -1 : left.integer > right.integer ? 1 : 0;
    case EditNumber::Kind::UInt:
        return left.unsignedValue < right.unsignedValue   ? -1
               : left.unsignedValue > right.unsignedValue ? 1
                                                          : 0;
    case EditNumber::Kind::Float:
        return left.real < right.real ? -1 : left.real > right.real ? 1 : 0;
    case EditNumber::Kind::None:
        return 0;
    }

    return 2;
}

bool IsSet(const EditNumber& number) noexcept {
    return number.kind != EditNumber::Kind::None;
}

bool IsPositive(const EditNumber& number) noexcept {
    switch (number.kind) {
    case EditNumber::Kind::Int:
        return number.integer > 0;
    case EditNumber::Kind::UInt:
        return number.unsignedValue > 0;
    case EditNumber::Kind::Float:
        return number.real > 0.0;
    case EditNumber::Kind::None:
        return true;
    }

    return false;
}

bool SameNumber(const EditNumber& left, const EditNumber& right) noexcept {
    return left.kind == right.kind && left.integer == right.integer &&
           left.unsignedValue == right.unsignedValue &&
           (left.real == right.real || (left.real != left.real && right.real != right.real));
}

// 숫자 범위 결합 규칙(EditorMetadata 2.3절 규칙 2)을 본다.
bool ValidRanges(const FieldEditorMeta& meta) noexcept {
    const auto ordered = [](const EditNumber& low, const EditNumber& high) noexcept {
        if (!IsSet(low) || !IsSet(high)) {
            return true;
        }

        const int32 order = Compare(low, high);
        return order == -1 || order == 0;
    };
    if (!ordered(meta.min, meta.max) || !ordered(meta.sliderMin, meta.sliderMax) ||
        !ordered(meta.min, meta.sliderMin) || !ordered(meta.sliderMax, meta.max)) {
        return false;
    }

    // 실효 끌기 범위(끌기 값이 없으면 강제 값)는 아래 끝이 위 끝보다 작아야 한다(같거나 뒤집히면
    // 안 된다 — SliderMin > Max, SliderMax < Min).
    const EditNumber& low = IsSet(meta.sliderMin) ? meta.sliderMin : meta.min;
    const EditNumber& high = IsSet(meta.sliderMax) ? meta.sliderMax : meta.max;
    if (IsSet(low) && IsSet(high) && Compare(low, high) != -1) {
        return false;
    }

    // 끝을 빼는 표지는 그 끝이 있어야 한다.
    return (!HasFlag(meta.flags, FieldEditFlags::ExclusiveMin) || IsSet(meta.min)) &&
           (!HasFlag(meta.flags, FieldEditFlags::ExclusiveMax) || IsSet(meta.max));
}

bool HasFieldId(Span<const FieldSchema> fields, const Guid& id) noexcept {
    for (const FieldSchema& field : fields) {
        if (field.id == id) {
            return true;
        }
    }

    return false;
}

// 편집 조건 표 하나를 검사한다(스택 모양·연산 종류·필드 ID·원문).
bool ValidProgram(const EditConditionProgram& program, Span<const FieldSchema> fields) noexcept {
    if (program.ops.Size() > MaxEditConditionOps ||
        !IsDisplayText(program.text, MaxEditConditionBytes, false) ||
        (program.ops.Size() == 0) != (program.text.Size() == 0)) {
        return false;
    }

    usize depth = 0;
    for (const EditConditionOp& op : program.ops) {
        switch (op.code) {
        case EditConditionOpCode::LoadField:
            if (!HasFieldId(fields, op.field)) {
                return false;
            }

            ++depth;
            break;
        case EditConditionOpCode::CallFunction:
            if (op.function == Guid{} || op.functionType == Guid{}) {
                return false;
            }

            ++depth;
            break;
        case EditConditionOpCode::PushBool:
        case EditConditionOpCode::PushNull:
            ++depth;
            break;
        case EditConditionOpCode::PushInt:
        case EditConditionOpCode::PushEnum:
            if (op.number.kind != EditNumber::Kind::Int) {
                return false;
            }

            ++depth;
            break;
        case EditConditionOpCode::PushUInt:
            if (op.number.kind != EditNumber::Kind::UInt) {
                return false;
            }

            ++depth;
            break;
        case EditConditionOpCode::PushFloat:
            if (op.number.kind != EditNumber::Kind::Float || !math::IsFinite(op.number.real)) {
                return false;
            }

            ++depth;
            break;
        case EditConditionOpCode::Not:
            if (depth < 1) {
                return false;
            }

            break;
        case EditConditionOpCode::Equal:
        case EditConditionOpCode::NotEqual:
        case EditConditionOpCode::Less:
        case EditConditionOpCode::LessEqual:
        case EditConditionOpCode::Greater:
        case EditConditionOpCode::GreaterEqual:
        case EditConditionOpCode::BitTest:
        case EditConditionOpCode::And:
        case EditConditionOpCode::Or:
            if (depth < 2) {
                return false;
            }

            --depth;
            break;
        default:
            return false;
        }
    }

    return program.ops.Size() == 0 || depth == 1;
}

bool SameProgram(const EditConditionProgram& left, const EditConditionProgram& right) noexcept {
    if (!SameText(left.text, right.text) || left.ops.Size() != right.ops.Size()) {
        return false;
    }

    for (usize index = 0; index < left.ops.Size(); ++index) {
        const EditConditionOp& a = left.ops[index];
        const EditConditionOp& b = right.ops[index];
        if (a.code != b.code || a.field != b.field || a.function != b.function ||
            a.functionType != b.functionType || a.staticCall != b.staticCall ||
            a.boolean != b.boolean || !SameNumber(a.number, b.number)) {
            return false;
        }
    }

    return true;
}

bool SameGuids(Span<const Guid> left, Span<const Guid> right) noexcept {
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

bool NonZeroGuids(Span<const Guid> ids) noexcept {
    if (ids.Size() > MaxEditTypeFilters) {
        return false;
    }

    for (const Guid& id : ids) {
        if (id == Guid{}) {
            return false;
        }
    }

    return true;
}

// enum 거름 값 목록(EditorMetadata 2.11절)이다: MaxEditEnumFilters 이하이고 겹치지 않는다.
bool DistinctValues(Span<const int64> values) noexcept {
    if (values.Size() > MaxEditEnumFilters) {
        return false;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (values[earlier] == values[index]) {
                return false;
            }
        }
    }

    return true;
}

bool SameValues(Span<const int64> left, Span<const int64> right) noexcept {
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

// 타입 필드 목록(숨김·여러 줄 — 2.12절)이다: MaxTypeFieldOverrides 이하, 겹치지 않음, 모든 ID가
// fields의 노출된 필드(여러 줄이면 대상 종류가 문자열·Text)다.
bool ValidFieldOverrides(Span<const Guid> ids, Span<const FieldSchema> fields,
                         bool multiLine) noexcept {
    if (ids.Size() > MaxTypeFieldOverrides) {
        return false;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        const FieldSchema* found = nullptr;
        for (const FieldSchema& field : fields) {
            if (field.id == ids[index]) {
                found = &field;
                break;
            }
        }

        if (found == nullptr || found->editor == nullptr ||
            found->editor->exposure == EditExposure::None) {
            return false;
        }

        const ValueKind target = FieldTargetType(*found).kind;
        if (multiLine && target != ValueKind::Utf8String && target != ValueKind::Text) {
            return false;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (ids[earlier] == ids[index]) {
                return false;
            }
        }
    }

    return true;
}

// ';'로 이은 범주 경로 목록이다(비면 참, 빈 항목 없음).
bool IsCategoryList(Span<const char> list) noexcept {
    usize start = 0;
    for (usize index = 0; index <= list.Size(); ++index) {
        if (index == list.Size() || list[index] == ';') {
            const Span<const char> item(list.Data() + start, index - start);
            if (list.Size() != 0 && (item.Size() == 0 || !IsCategoryPath(item))) {
                return false;
            }

            start = index + 1;
        }
    }

    return list.Size() <= MaxCategoryListBytes;
}

// 필드 블록 거부를 원인과 함께 남긴다(생성 코드가 MetaCompiler와 다른 규칙으로 등록에서 떨어지면
// 원인을 찾을 수 있게 — 조용한 InvalidArgument를 두지 않는다).
Result<EditorMetaBlockLayout> RejectFieldMeta(const FieldSchema& field,
                                              StringView reason) noexcept {
    Log::Error(LogTypeRegistry, "Field '{Field}' editor metadata was rejected: {Reason}",
               StringView(field.name.Data(), field.name.Size()), reason);
    return Result<EditorMetaBlockLayout>::Failure(ErrorCode::InvalidArgument);
}

bool AddText(EditorMetaBlockLayout& layout, Span<const char> text) noexcept {
    return AddBytes(layout.textBytes, text.Size());
}

Span<const char> CopyText(Span<const char> text, uint8*& cursor) noexcept {
    return CopyBytes(text, cursor);
}

EditConditionProgram CopyProgram(const EditConditionProgram& program, EditConditionOp*& ops,
                                 uint8*& text) noexcept {
    EditConditionProgram copy;
    for (usize index = 0; index < program.ops.Size(); ++index) {
        ops[index] = program.ops[index];
    }

    copy.ops = {ops, program.ops.Size()};
    ops += program.ops.Size();
    copy.text = CopyText(program.text, text);
    return copy;
}

Span<const int64> CopyValues(Span<const int64> values, int64*& cursor) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        cursor[index] = values[index];
    }

    const Span<const int64> copy(cursor, values.Size());
    cursor += values.Size();
    return copy;
}

Span<const Guid> CopyGuids(Span<const Guid> ids, Guid*& guids) noexcept {
    for (usize index = 0; index < ids.Size(); ++index) {
        guids[index] = ids[index];
    }

    const Span<const Guid> copy(guids, ids.Size());
    guids += ids.Size();
    return copy;
}

// 버튼 목록이 규칙(EditorButtonMeta)을 지키는지다. 스크립트 타입의 함수는 host가 알고 있어
// functions에서 찾지 않는다.
bool ValidEditorButtons(Span<const EditorButtonMeta> buttons, Span<const FunctionSchema> functions,
                        bool script) noexcept {
    if (buttons.Size() > MaxTypeEditorButtons) {
        return false;
    }

    for (usize index = 0; index < buttons.Size(); ++index) {
        const EditorButtonMeta& button = buttons[index];
        if (button.function == Guid{} || button.name.Size() == 0 ||
            !IsDisplayText(button.name, MaxDisplayNameBytes, false) ||
            !IsDisplayText(button.displayName, MaxDisplayNameBytes, false) ||
            !IsCategoryPath(button.category) || !IsDisplayText(button.help, MaxHelpBytes, true)) {
            return false;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (buttons[earlier].function == button.function ||
                SameText(buttons[earlier].name, button.name)) {
                return false;
            }
        }

        if (script) {
            continue;
        }

        const FunctionSchema* found = nullptr;
        for (const FunctionSchema& function : functions) {
            found = function.id == button.function ? &function : found;
        }

        if (found == nullptr || (found->flags & static_cast<uint32>(FunctionFlags::Static)) != 0 ||
            found->parameters.Size() != 0 || found->result.value.kind != ValueKind::Opaque) {
            return false;
        }
    }

    return true;
}

} // namespace

bool IsDisplayText(Span<const char> text, usize maxBytes, bool allowNewline) noexcept {
    if (text.Size() > maxBytes || !StringView(text.Data(), text.Size()).ValidateUtf8()) {
        return false;
    }

    for (const char character : text) {
        const auto byte = static_cast<uint8>(character);
        if ((byte < 0x20 && !(allowNewline && byte == '\n')) || byte == 0x7F) {
            return false;
        }
    }

    return true;
}

bool IsCategoryPath(Span<const char> path) noexcept {
    if (path.Size() == 0) {
        return true;
    }

    if (path.Size() > MaxCategoryBytes || !IsDisplayText(path, MaxCategoryBytes, false)) {
        return false;
    }

    usize segments = 0;
    usize start = 0;
    for (usize index = 0; index <= path.Size(); ++index) {
        // ';'는 범주 목록 구분자라 경로에 쓸 수 없다(EditorMetadata 2.9절).
        if (index != path.Size() && path[index] == ';') {
            return false;
        }

        if (index == path.Size() || path[index] == '|') {
            const usize length = index - start;
            if (length == 0 || length > MaxCategorySegmentBytes || path[start] == ' ' ||
                path[index - 1] == ' ') {
                return false;
            }

            ++segments;
            start = index + 1;
        }
    }

    return segments <= MaxCategoryDepth;
}

usize EditorMetaBlockLayout::Place(usize offset) noexcept {
    metaOffset = AlignEditorMetaOffset(offset, metaAlign);
    usize end = metaOffset + metas * metaSize;
    guidOffset = AlignEditorMetaOffset(end, alignof(Guid));
    end = guidOffset + guids * sizeof(Guid);
    valueOffset = AlignEditorMetaOffset(end, alignof(int64));
    end = valueOffset + values * sizeof(int64);
    opOffset = AlignEditorMetaOffset(end, alignof(EditConditionOp));
    end = opOffset + ops * sizeof(EditConditionOp);
    viewOffset = AlignEditorMetaOffset(end, alignof(Span<const char>));
    end = viewOffset + views * sizeof(Span<const char>);
    buttonOffset = AlignEditorMetaOffset(end, alignof(EditorButtonMeta));
    return buttonOffset + buttons * sizeof(EditorButtonMeta);
}

Result<EditorMetaBlockLayout> ValidateFieldEditorMetas(Span<const FieldSchema> fields) noexcept {
    EditorMetaBlockLayout layout;
    layout.metaSize = sizeof(FieldEditorMeta);
    layout.metaAlign = alignof(FieldEditorMeta);
    for (const FieldSchema& field : fields) {
        const FieldEditorMeta* meta = field.editor;
        if (meta == nullptr) {
            continue;
        }

        const ValueType& target = FieldTargetType(field);
        const bool numeric = ClassOf(target.kind) != NumberClass::None;
        const bool known =
            (meta->flags & ~KnownFieldEditFlags) == 0 &&
            static_cast<uint8>(meta->exposure) <= static_cast<uint8>(EditExposure::DisplayOnly) &&
            static_cast<uint8>(meta->scope) <= static_cast<uint8>(EditScope::Instance) &&
            static_cast<uint32>(meta->units) < DisplayUnitCount;
        if (!known || (meta->scope != EditScope::Any && meta->exposure == EditExposure::None)) {
            return RejectFieldMeta(field, "unknown flag, exposure, scope or unit value");
        }

        if (!IsCategoryPath(meta->category) || !IsDisplayText(meta->help, MaxHelpBytes, true) ||
            !IsDisplayText(meta->elementTitle, MaxElementTitleBytes, false)) {
            return RejectFieldMeta(field, "category, help or element title breaks the text rules");
        }

        // 숫자 한정자·단위는 숫자 대상(숫자 struct 포함)에만, 종류·폭이 맞고 순서가 맞아야 한다. 한
        // 필드의 한정자는 한 종류다(struct 대상도 — 생성 코드는 멤버 종류 하나로 낸다).
        const EditNumber* numbers[] = {&meta->min, &meta->max, &meta->sliderMin, &meta->sliderMax,
                                       &meta->step};
        EditNumber::Kind common = EditNumber::Kind::None;
        for (const EditNumber* number : numbers) {
            if (!FitsTarget(*number, target.kind) ||
                (number->kind != EditNumber::Kind::None && common != EditNumber::Kind::None &&
                 number->kind != common)) {
                return RejectFieldMeta(field, "a numeric limit does not fit the field type");
            }

            common = number->kind != EditNumber::Kind::None ? number->kind : common;
        }

        if (!ValidRanges(*meta) || !IsPositive(meta->step) || !(meta->sliderExponent >= 0.0) ||
            !math::IsFinite(meta->sliderExponent) || (meta->sliderExponent != 0.0 && !numeric) ||
            (meta->units != DisplayUnit::None && !numeric) ||
            (HasFlag(meta->flags, FieldEditFlags::FixedUnits) &&
             meta->units == DisplayUnit::None)) {
            return RejectFieldMeta(field,
                                   "range order, step, slider exponent or units are invalid");
        }

        if (!ValidProgram(meta->enableIf, fields) || !ValidProgram(meta->showIf, fields) ||
            !NonZeroGuids(meta->allowedTypes) || !NonZeroGuids(meta->excludedTypes) ||
            (meta->optionsStatic && meta->options == Guid{}) ||
            ((meta->options == Guid{}) != (meta->optionsType == Guid{})) ||
            (meta->displayAfter != Guid{} &&
             (meta->displayAfter == field.id || !HasFieldId(fields, meta->displayAfter)))) {
            return RejectFieldMeta(
                field, "edit condition, type filter, options or DisplayAfter is invalid");
        }

        // bundle 목록(에셋 A4e2a)은 정규 목록이고, 소프트 참조·struct·내용 값(InstancedStruct·
        // PropertyBag — 리플렉션 B9n4) 값(Map은 키 소프트 참조도)에만, EditorOnly가 아닌 필드에만
        // 쓴다(쿠킹 패키지에서 빠지는 참조는 bundle 구성원이 될 수 없다 — MetaCompiler
        // RMC2202·RMC2212와 같은 규칙). 이벤트 필드는 쓰지 않는다.
        if (meta->assetBundles.Size() != 0) {
            const ValueType key = FieldKeyType(field);
            const bool carries =
                target.kind == ValueKind::SoftObjectReference || target.kind == ValueKind::Struct ||
                ValueKindHoldsContent(target.kind) ||
                (field.value.kind == ValueKind::Map && key.kind == ValueKind::SoftObjectReference);
            if (!carries || IsEventField(field) || HasFlag(field.flags, FieldFlags::EditorOnly) ||
                !IsAssetBundleList(meta->assetBundles)) {
                return RejectFieldMeta(field, "asset bundles on a field that cannot carry them");
            }
        }

        // 안쪽 객체를 만들어 담는 필드는 강한 객체 참조만이다(2.6절).
        if (HasFlag(meta->flags, FieldEditFlags::Instanced) &&
            target.kind != ValueKind::ObjectReference) {
            return RejectFieldMeta(field, "Instanced on a field that holds no object reference");
        }

        // enum 거름(2.11절): 대상 종류가 enum(Map 키 아님 — 대상은 값)이고 둘 중 하나만, 겹치지
        // 않는 값. Flags 아님·열거자 소속·Hidden·실효 후보는 enum 레코드를 아는 ResolveValueTypes가
        // 본다.
        const bool filtered = meta->allowedValues.Size() != 0 || meta->excludedValues.Size() != 0;
        if (filtered &&
            (target.kind != ValueKind::Enum ||
             (meta->allowedValues.Size() != 0 && meta->excludedValues.Size() != 0) ||
             !DistinctValues(meta->allowedValues) || !DistinctValues(meta->excludedValues))) {
            return RejectFieldMeta(field, "enum value filter on a non-enum field, both lists, "
                                          "repeated values or too many values");
        }

        ++layout.metas;
        layout.guids += meta->allowedTypes.Size() + meta->excludedTypes.Size();
        layout.values += meta->allowedValues.Size() + meta->excludedValues.Size();
        layout.ops += meta->enableIf.ops.Size() + meta->showIf.ops.Size();
        if (!AddText(layout, meta->category) || !AddText(layout, meta->help) ||
            !AddText(layout, meta->elementTitle) || !AddText(layout, meta->assetBundles) ||
            !AddText(layout, meta->enableIf.text) || !AddText(layout, meta->showIf.text)) {
            return Result<EditorMetaBlockLayout>::Failure(ErrorCode::Overflow);
        }
    }

    return Result<EditorMetaBlockLayout>::Success(layout);
}

void CopyFieldEditorMetas(const EditorMetaBlockLayout& layout, uint8* block,
                          Span<const FieldSchema> source, FieldSchema* fields,
                          uint8*& text) noexcept {
    auto* metas = reinterpret_cast<FieldEditorMeta*>(block + layout.metaOffset);
    auto* guids = reinterpret_cast<Guid*>(block + layout.guidOffset);
    auto* values = reinterpret_cast<int64*>(block + layout.valueOffset);
    auto* ops = reinterpret_cast<EditConditionOp*>(block + layout.opOffset);
    for (usize index = 0; index < source.Size(); ++index) {
        const FieldEditorMeta* meta = source[index].editor;
        if (meta == nullptr) {
            fields[index].editor = nullptr;
            continue;
        }

        FieldEditorMeta* copy = ::new (metas) FieldEditorMeta(*meta);
        ++metas;
        copy->category = CopyText(meta->category, text);
        copy->help = CopyText(meta->help, text);
        copy->elementTitle = CopyText(meta->elementTitle, text);
        copy->assetBundles = CopyText(meta->assetBundles, text);
        copy->enableIf = CopyProgram(meta->enableIf, ops, text);
        copy->showIf = CopyProgram(meta->showIf, ops, text);
        copy->allowedTypes = CopyGuids(meta->allowedTypes, guids);
        copy->excludedTypes = CopyGuids(meta->excludedTypes, guids);
        copy->allowedValues = CopyValues(meta->allowedValues, values);
        copy->excludedValues = CopyValues(meta->excludedValues, values);
        fields[index].editor = copy;
    }
}

bool ValidateFieldEnumFilter(const FieldSchema& field, const EnumSchema& schema) noexcept {
    const FieldEditorMeta* meta = field.editor;
    if (meta == nullptr || (meta->allowedValues.Size() == 0 && meta->excludedValues.Size() == 0)) {
        return true;
    }

    bool valid = !HasFlag(schema.flags, EnumFlags::Flags);
    const auto visible = [&schema](Span<const int64> values) noexcept {
        for (const int64 value : values) {
            if (!IsEnumValueOffered(nullptr, schema, value)) {
                return false;
            }
        }

        return true;
    };
    valid = valid && visible(meta->allowedValues) && visible(meta->excludedValues);
    bool offered = false;
    for (const EnumeratorSchema& item : schema.values) {
        offered = offered || IsEnumValueOffered(meta, schema, item.value);
    }

    if (valid && offered) {
        return true;
    }

    // 등록 잠금 안에서 부른다(ResolveValueTypes). 입력이 같으면 결과가 같은 결정적 검사라 원인을
    // 바로 남긴다.
    const Result<EditorMetaBlockLayout> rejected =
        RejectFieldMeta(field, "the enum value filter names a value that is not a visible "
                               "enumerator, targets a Flags enum or leaves no value");
    return static_cast<bool>(rejected);
}

bool SameFieldEditorMeta(const FieldEditorMeta* left, const FieldEditorMeta* right) noexcept {
    if (left == nullptr || right == nullptr) {
        return left == right;
    }

    return left->exposure == right->exposure && left->scope == right->scope &&
           left->flags == right->flags && SameText(left->category, right->category) &&
           SameText(left->help, right->help) && SameNumber(left->min, right->min) &&
           SameNumber(left->max, right->max) && SameNumber(left->sliderMin, right->sliderMin) &&
           SameNumber(left->sliderMax, right->sliderMax) && SameNumber(left->step, right->step) &&
           left->sliderExponent == right->sliderExponent && left->units == right->units &&
           SameProgram(left->enableIf, right->enableIf) &&
           SameProgram(left->showIf, right->showIf) && left->options == right->options &&
           left->optionsType == right->optionsType && left->optionsStatic == right->optionsStatic &&
           SameGuids(left->allowedTypes, right->allowedTypes) &&
           SameGuids(left->excludedTypes, right->excludedTypes) &&
           left->mustImplement == right->mustImplement &&
           left->displayAfter == right->displayAfter &&
           SameText(left->elementTitle, right->elementTitle) &&
           SameText(left->assetBundles, right->assetBundles) &&
           SameValues(left->allowedValues, right->allowedValues) &&
           SameValues(left->excludedValues, right->excludedValues);
}

Result<EditorMetaBlockLayout>
ValidateTypeEditorMeta(const TypeEditorMeta* meta, Span<const char> typeName, uint32 typeFlags,
                       bool isStruct, Span<const FieldSchema> fields,
                       Span<const FunctionSchema> functions) noexcept {
    EditorMetaBlockLayout layout;
    layout.metaSize = sizeof(TypeEditorMeta);
    layout.metaAlign = alignof(TypeEditorMeta);
    if (meta == nullptr) {
        return Result<EditorMetaBlockLayout>::Success(layout);
    }

    const auto reject = [&](StringView reason) noexcept {
        Log::Error(LogTypeRegistry, "Type '{Type}' editor metadata was rejected: {Reason}",
                   StringView(typeName.Data(), typeName.Size()), reason);
        return Result<EditorMetaBlockLayout>::Failure(ErrorCode::InvalidArgument);
    };
    const bool classOnly =
        meta->flags != 0 || meta->hideCategories.Size() != 0 || meta->showCategories.Size() != 0 ||
        meta->autoExpandCategories.Size() != 0 || meta->autoCollapseCategories.Size() != 0 ||
        meta->prioritizeCategories.Size() != 0 || meta->hiddenFields.Size() != 0 ||
        meta->multiLineFields.Size() != 0 || meta->buttons.Size() != 0;
    if (isStruct && classOnly) {
        return reject("a struct has only DisplayName, Category and Help");
    }

    if (HasFlag(meta->flags, TypeEditFlags::NotPlaceable) &&
        (typeFlags & static_cast<uint32>(TypeFlags::WorldOnly)) == 0) {
        return reject("NotPlaceable applies only to WorldOnly classes");
    }

    if ((meta->flags & ~KnownTypeEditFlags) != 0 ||
        !IsDisplayText(meta->displayName, MaxDisplayNameBytes, false) ||
        !IsCategoryPath(meta->category) || !IsDisplayText(meta->help, MaxHelpBytes, true) ||
        !IsCategoryList(meta->hideCategories) || !IsCategoryList(meta->showCategories) ||
        !IsCategoryList(meta->autoExpandCategories) ||
        !IsCategoryList(meta->autoCollapseCategories) ||
        !IsCategoryList(meta->prioritizeCategories)) {
        return reject("unknown flags, display text, category path or category list syntax");
    }

    // 선언 순서 목록: 그 타입 필드 표의 ID만, 겹치지 않게(EditorMetadata 1.1절).
    for (usize index = 0; index < meta->fieldOrder.Size(); ++index) {
        const Guid id = meta->fieldOrder[index];
        bool known = false;
        for (const FieldSchema& field : fields) {
            if (field.id == id) {
                known = true;
                break;
            }
        }

        bool repeated = false;
        for (usize earlier = 0; earlier < index; ++earlier) {
            repeated = repeated || meta->fieldOrder[earlier] == id;
        }

        if (!known || repeated) {
            return reject("the field order names a field the type does not have, or repeats one");
        }
    }

    // 필드 숨김·여러 줄(2.12절): 그 타입(기반 포함) 필드 표의 노출된 필드만.
    if (!ValidFieldOverrides(meta->hiddenFields, fields, false) ||
        !ValidFieldOverrides(meta->multiLineFields, fields, true)) {
        return reject("hidden or multi-line fields name an unknown, unexposed or repeated field, "
                      "a multi-line field that is not text, or too many fields");
    }

    if (!ValidEditorButtons(meta->buttons, functions,
                            (typeFlags & static_cast<uint32>(TypeFlags::Script)) != 0)) {
        return reject("an editor button repeats an ID or a name, has invalid text, or names a "
                      "function that is not a member of this class without parameters and result "
                      "value");
    }

    layout.metas = 1;
    layout.buttons = meta->buttons.Size();
    for (const EditorButtonMeta& button : meta->buttons) {
        if (!AddText(layout, button.name) || !AddText(layout, button.displayName) ||
            !AddText(layout, button.category) || !AddText(layout, button.help)) {
            return Result<EditorMetaBlockLayout>::Failure(ErrorCode::Overflow);
        }
    }

    layout.guids =
        meta->fieldOrder.Size() + meta->hiddenFields.Size() + meta->multiLineFields.Size();
    if (!AddText(layout, meta->displayName) || !AddText(layout, meta->category) ||
        !AddText(layout, meta->help) || !AddText(layout, meta->hideCategories) ||
        !AddText(layout, meta->showCategories) || !AddText(layout, meta->autoExpandCategories) ||
        !AddText(layout, meta->autoCollapseCategories) ||
        !AddText(layout, meta->prioritizeCategories)) {
        return Result<EditorMetaBlockLayout>::Failure(ErrorCode::Overflow);
    }

    return Result<EditorMetaBlockLayout>::Success(layout);
}

const TypeEditorMeta* CopyTypeEditorMeta(const EditorMetaBlockLayout& layout, uint8* block,
                                         const TypeEditorMeta* meta, uint8*& text) noexcept {
    if (meta == nullptr) {
        return nullptr;
    }

    auto* copy = ::new (block + layout.metaOffset) TypeEditorMeta(*meta);
    copy->displayName = CopyText(meta->displayName, text);
    copy->category = CopyText(meta->category, text);
    copy->help = CopyText(meta->help, text);
    copy->hideCategories = CopyText(meta->hideCategories, text);
    copy->showCategories = CopyText(meta->showCategories, text);
    copy->autoExpandCategories = CopyText(meta->autoExpandCategories, text);
    copy->autoCollapseCategories = CopyText(meta->autoCollapseCategories, text);
    copy->prioritizeCategories = CopyText(meta->prioritizeCategories, text);
    auto* guids = reinterpret_cast<Guid*>(block + layout.guidOffset);
    copy->fieldOrder = CopyGuids(meta->fieldOrder, guids);
    copy->hiddenFields = CopyGuids(meta->hiddenFields, guids);
    copy->multiLineFields = CopyGuids(meta->multiLineFields, guids);
    auto* buttons = reinterpret_cast<EditorButtonMeta*>(block + layout.buttonOffset);
    for (usize index = 0; index < meta->buttons.Size(); ++index) {
        const EditorButtonMeta& button = meta->buttons[index];
        auto* made = ::new (buttons + index) EditorButtonMeta(button);
        made->name = CopyText(button.name, text);
        made->displayName = CopyText(button.displayName, text);
        made->category = CopyText(button.category, text);
        made->help = CopyText(button.help, text);
    }

    copy->buttons = Span<const EditorButtonMeta>(buttons, meta->buttons.Size());
    return copy;
}

Result<EditorMetaBlockLayout> ValidateEnumEditorMeta(const EnumEditorMeta* meta,
                                                     usize enumerators) noexcept {
    EditorMetaBlockLayout layout;
    layout.metaSize = sizeof(EnumEditorMeta);
    layout.metaAlign = alignof(EnumEditorMeta);
    if (meta == nullptr) {
        return Result<EditorMetaBlockLayout>::Success(layout);
    }

    if (!IsDisplayText(meta->displayName, MaxDisplayNameBytes, false) ||
        !IsCategoryPath(meta->category) || !IsDisplayText(meta->help, MaxHelpBytes, true) ||
        (meta->enumeratorHelp.Size() != 0 && meta->enumeratorHelp.Size() != enumerators)) {
        return Result<EditorMetaBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    layout.metas = 1;
    layout.views = meta->enumeratorHelp.Size();
    if (!AddText(layout, meta->displayName) || !AddText(layout, meta->category) ||
        !AddText(layout, meta->help)) {
        return Result<EditorMetaBlockLayout>::Failure(ErrorCode::Overflow);
    }

    for (const Span<const char>& help : meta->enumeratorHelp) {
        if (!IsDisplayText(help, MaxHelpBytes, true)) {
            return Result<EditorMetaBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        if (!AddText(layout, help)) {
            return Result<EditorMetaBlockLayout>::Failure(ErrorCode::Overflow);
        }
    }

    return Result<EditorMetaBlockLayout>::Success(layout);
}

const EnumEditorMeta* CopyEnumEditorMeta(const EditorMetaBlockLayout& layout, uint8* block,
                                         const EnumEditorMeta* meta, uint8*& text) noexcept {
    if (meta == nullptr) {
        return nullptr;
    }

    auto* copy = ::new (block + layout.metaOffset) EnumEditorMeta(*meta);
    copy->displayName = CopyText(meta->displayName, text);
    copy->category = CopyText(meta->category, text);
    copy->help = CopyText(meta->help, text);
    auto* views = reinterpret_cast<Span<const char>*>(block + layout.viewOffset);
    for (usize index = 0; index < meta->enumeratorHelp.Size(); ++index) {
        ::new (views + index) Span<const char>(CopyText(meta->enumeratorHelp[index], text));
    }

    copy->enumeratorHelp = {views, meta->enumeratorHelp.Size()};
    return copy;
}

} // namespace rocks::detail
