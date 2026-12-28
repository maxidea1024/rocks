#include "ScriptClasses.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Platform/Memory.h>

// Sparks 등록 편집 블록(ScriptRuntime 35장 32.109절 EI6f3a3b2 — f3-D4)의 범위 찾기·블록 채우기·
// reload 비교다.
namespace rocks::detail {

namespace {

bool ScriptEditorSameNumber(const EditNumber& left, const EditNumber& right) noexcept {
    if (left.kind != right.kind) {
        return false;
    }

    switch (left.kind) {
    case EditNumber::Kind::Int:
        return left.integer == right.integer;
    case EditNumber::Kind::UInt:
        return left.unsignedValue == right.unsignedValue;
    case EditNumber::Kind::Float:
        // bit 비교다 — 0.0과 -0.0은 다르다고 본다(쓸데없는 revision 하나일 뿐 동작은 맞다).
        return platform::MemoryEquals(&left.real, &right.real, sizeof(left.real));
    default:
        return true;
    }
}

bool ScriptEditorSameText(Span<const char> left, Span<const char> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || platform::MemoryEquals(left.Data(), right.Data(), left.Size()));
}

#if ROCKS_WITH_EDITOR_DATA
// 편집 블록의 범주다(f3-D4 — UE Blueprint 변수의 기본 범주).
constexpr char ScriptEditorCategory[] = "Default";

// float32 필드의 double 범위를 float로 옮긴다(32.109절 f3b2-D2). verifier가 크기를 반올림 한계
// 미만으로 지키므로(32.108절 R1) FLT_MAX를 넘는 값은 최근접 짝수 반올림의 결과인 ±FLT_MAX로 둔다 —
// 그 값의 C++ float 변환은 정의되지 않는다.
double ScriptEditorFloat32(double value) noexcept {
    const double limit = static_cast<double>(NumericLimits<float>::Max());
    if (value > limit) {
        return limit;
    }

    if (value < -limit) {
        return -limit;
    }

    return static_cast<double>(static_cast<float>(value));
}

// raw 범위 값을 값 종류 kind의 EditNumber로 옮긴다. 범위 종류가 값 종류와 맞지 않으면 false다.
bool ScriptEditorNumber(sparks::BytecodeEditNumberKind rangeKind, uint64 raw, ValueKind kind,
                        EditNumber& out) noexcept {
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        if (rangeKind != sparks::BytecodeEditNumberKind::Int) {
            return false;
        }

        out.kind = EditNumber::Kind::Int;
        out.integer = static_cast<int64>(raw);
        return true;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        if (rangeKind != sparks::BytecodeEditNumberKind::UInt) {
            return false;
        }

        out.kind = EditNumber::Kind::UInt;
        out.unsignedValue = raw;
        return true;
    case ValueKind::Float32:
    case ValueKind::Float64: {
        if (rangeKind != sparks::BytecodeEditNumberKind::Float) {
            return false;
        }

        const double value = platform::BitCast<double>(raw);
        out.kind = EditNumber::Kind::Float;
        out.real = kind == ValueKind::Float32 ? ScriptEditorFloat32(value) : value;
        return true;
    }
    default:
        return false;
    }
}
#endif

} // namespace

const sparks::BytecodeEditRange* FindScriptEditRange(const sparks::BytecodeModule& module,
                                                     sparks::BytecodeEditOwner owner,
                                                     uint32 field) noexcept {
    // 표는 owner 다음 field 번호 오름차순이다(verifier — 32.107절 f3b-D1).
    const auto before = [&](const sparks::BytecodeEditRange& range) noexcept {
        return static_cast<uint8>(range.owner) < static_cast<uint8>(owner) ||
               (range.owner == owner && range.field < field);
    };
    usize low = 0;
    usize high = module.editRanges.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (before(module.editRanges[middle])) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < module.editRanges.Size() && module.editRanges[low].owner == owner &&
        module.editRanges[low].field == field) {
        return &module.editRanges[low];
    }

    return nullptr;
}

#if ROCKS_WITH_EDITOR_DATA
bool MakeScriptFieldEditor(const sparks::BytecodeModule& module, sparks::BytecodeEditOwner owner,
                           uint32 field, ValueKind kind, FieldEditorMeta& out) noexcept {
    out = FieldEditorMeta{};
    out.exposure = EditExposure::Edit;
    out.scope = EditScope::Any;
    out.category = Span<const char>(ScriptEditorCategory, sizeof(ScriptEditorCategory) - 1);
    const sparks::BytecodeEditRange* range = FindScriptEditRange(module, owner, field);
    if (range == nullptr) {
        return true;
    }

    return ((range->flags & sparks::BytecodeEditMinSet) == 0 ||
            ScriptEditorNumber(range->kind, range->min, kind, out.min)) &&
           ((range->flags & sparks::BytecodeEditMaxSet) == 0 ||
            ScriptEditorNumber(range->kind, range->max, kind, out.max));
}
#endif

#if ROCKS_WITH_EDITOR_DATA
StringView ScriptMethodName(StringView className, StringView function) noexcept {
    const usize prefix = className.ByteCount() + 1; // `<Class>.`
    return function.ByteCount() > prefix
               ? StringView(function.Data() + prefix, function.ByteCount() - prefix)
               : StringView();
}

StringView FindScriptButton(const ScriptClassRecord& start, const Guid& function) noexcept {
    for (const ScriptClassRecord* record = &start; record != nullptr; record = record->base) {
        // 본문만 바뀐 reload는 기록을 그대로 두므로 지금 모듈의 표를 본다.
        const sparks::BytecodeModule& module = record->module->Module();
        for (const sparks::BytecodeEditorButton& button : module.editorButtons) {
            if (button.classIndex == record->classIndex &&
                Guid{button.id.high, button.id.low} == function) {
                return ScriptMethodName(module.String(module.classes[button.classIndex].name),
                                        module.String(module.functions[button.function].name));
            }
        }
    }

    return StringView();
}

Result<void> MakeScriptEditorButtons(const sparks::BytecodeModule& bytecode, uint32 classIndex,
                                     StringView className, Array<EditorButtonMeta>& out,
                                     StringBuilderBase& reason) noexcept {
    for (const sparks::BytecodeEditorButton& button : bytecode.editorButtons) {
        if (button.classIndex != classIndex) {
            continue;
        }

        const StringView name =
            ScriptMethodName(className, bytecode.String(bytecode.functions[button.function].name));
        if (button.id.IsZero()) {
            reason.AppendFormat("Sparks class '{}' editor button '{}' has no stable ID yet; build "
                                "the package so that its ID is issued",
                                className, name);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (out.Size() == MaxTypeEditorButtons) {
            reason.AppendFormat("Sparks class '{}' has more than {} editor buttons", className,
                                static_cast<uint64>(MaxTypeEditorButtons));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (name.ByteCount() > MaxDisplayNameBytes) {
            reason.AppendFormat("Sparks class '{}' editor button '{}' has a name longer than {} "
                                "bytes",
                                className, name, static_cast<uint64>(MaxDisplayNameBytes));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        EditorButtonMeta meta;
        meta.function = Guid{button.id.high, button.id.low};
        meta.name = Span<const char>(name.Data(), name.ByteCount());
        meta.category = Span<const char>(ScriptEditorCategory, sizeof(ScriptEditorCategory) - 1);
        if (auto pushed = out.TryPushBack(meta); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}
#endif

bool SameScriptFieldEditor(const FieldEditorMeta* left, const FieldEditorMeta* right) noexcept {
    if (left == right) {
        return true;
    }

    if (left == nullptr || right == nullptr) {
        return false;
    }

    // Sparks 블록이 채우는 칸이다(f3b2-D2). 엔진 C++ 기반 필드는 기반이 그대로면 같은 포인터다.
    return left->exposure == right->exposure && left->scope == right->scope &&
           left->flags == right->flags && ScriptEditorSameText(left->category, right->category) &&
           ScriptEditorSameText(left->help, right->help) &&
           ScriptEditorSameNumber(left->min, right->min) &&
           ScriptEditorSameNumber(left->max, right->max);
}

} // namespace rocks::detail
