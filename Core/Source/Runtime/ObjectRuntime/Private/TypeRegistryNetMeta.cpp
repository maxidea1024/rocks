#include "TypeRegistryNetMeta.h"

#include "TypeRegistryRegisterInternal.h"

#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::detail {

namespace {

// 타입 등록 진단 범주다.
inline constexpr LogCategory LogNetFieldRegistration{"Object.TypeRegistry"};

void LogNetFieldRejected(const FieldSchema& field, StringView reason) noexcept {
    Log::Error(LogNetFieldRegistration, "Replicated field {Field} was rejected: {Reason}",
               StringView(field.name.Data(), field.name.Size()), reason);
}

// 거부 이유다. 맞으면 빈 문자열이다. valueOnly면 값 지정자만 받는다.
StringView MetaProblem(const FieldNetMeta& net, bool valueOnly) noexcept {
    if (net.condition > NetFieldCondition::InitialOnly || net.quantize > NetQuantizeMode::Scale) {
        return "the condition or quantize mode is unknown";
    }

    if (valueOnly && (net.condition != NetFieldCondition::None || net.predicted || net.atViewTime ||
                      net.split || net.delta || net.order != 0 || net.group.Size() != 0)) {
        return "a struct member or RPC parameter takes only value specifiers";
    }

    if (net.group.Size() != 0 && !IsAsciiIdentifier(net.group)) {
        return "the group name is not an ASCII identifier";
    }

    if (net.predicted &&
        (net.condition == NetFieldCondition::SkipOwner ||
         net.condition == NetFieldCondition::InitialOnly || net.group.Size() != 0)) {
        return "a predicted field must always reach the owning connection";
    }

    if (net.atViewTime && net.condition == NetFieldCondition::InitialOnly) {
        return "a field that never changes cannot wait for its view time";
    }

    if (!math::IsFinite(net.realMinimum) || !math::IsFinite(net.realMaximum) ||
        !math::IsFinite(net.precision) || net.precision < 0.0 ||
        net.realMinimum > net.realMaximum) {
        return "the range or precision is not a finite ordered value";
    }

    return {};
}

StringView NetMetaProblem(const FieldSchema& field, NetMetaPlace place) noexcept {
    if (IsEventField(field) || HasFlag(field.flags, FieldFlags::EditorOnly)) {
        return "an event or EditorOnly field cannot be replicated";
    }

    if (field.net->split && field.value.kind != ValueKind::Struct) {
        return "only a struct field can be split";
    }

    if (field.net->delta && (field.value.kind != ValueKind::Struct || field.net->split)) {
        return "only a struct field that is not split can leave members out";
    }

    if (field.net->edge && place != NetMetaPlace::InputMember) {
        return "only a member of an input struct can be a press";
    }

    return MetaProblem(*field.net, place != NetMetaPlace::ClassField);
}

} // namespace

usize NetMetaBlockLayout::Place(usize start) noexcept {
    offset = (start + alignof(FieldNetMeta) - 1) & ~(alignof(FieldNetMeta) - 1);
    return offset + metas * sizeof(FieldNetMeta);
}

StringView ParameterNetMetaProblem(const FieldNetMeta& net) noexcept {
    return net.edge ? StringView("an RPC parameter cannot be a press") : MetaProblem(net, true);
}

Result<NetMetaBlockLayout> ValidateFieldNetMetas(Span<const FieldSchema> fields,
                                                 NetMetaPlace place) noexcept {
    NetMetaBlockLayout layout;
    for (const FieldSchema& field : fields) {
        if (field.net == nullptr) {
            continue;
        }

        const StringView problem = NetMetaProblem(field, place);
        if (!problem.IsEmpty()) {
            LogNetFieldRejected(field, problem);
            return Result<NetMetaBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        ++layout.metas;
        if (layout.textBytes > NumericLimits<usize>::Max() - field.net->group.Size()) {
            return Result<NetMetaBlockLayout>::Failure(ErrorCode::Overflow);
        }

        layout.textBytes += field.net->group.Size();
    }

    return Result<NetMetaBlockLayout>::Success(layout);
}

bool ValidateNetFieldOps(const FieldSchema& field, const RuntimeFieldOps& ops) noexcept {
    StringView problem;
    if (field.net == nullptr) {
        problem = ops.onReplicated != nullptr ? "OnReplicated needs Replicated" : "";
    } else if (ops.external != nullptr || ops.referenceSlot != NoReferenceSlot) {
        problem = "a field stored outside the object cannot be replicated";
    } else if (ops.storage == nullptr) {
        problem = "a replicated field needs a storage thunk";
    } else if (ops.onReplicated != nullptr && ops.onReplicated->call == nullptr) {
        problem = "the OnReplicated handler has no function";
    } else if (ops.onReplicated != nullptr && ops.onReplicated->previousOps != nullptr &&
               ops.onReplicated->previousOps->copy == nullptr) {
        problem = "the OnReplicated handler takes a previous value that cannot be copied";
    }

    if (problem.IsEmpty()) {
        return true;
    }

    LogNetFieldRejected(field, problem);
    return false;
}

void CopyFieldNetMetas(const NetMetaBlockLayout& layout, uint8* block,
                       Span<const FieldSchema> source, FieldSchema* fields, uint8*& text) noexcept {
    auto* metas = reinterpret_cast<FieldNetMeta*>(block + layout.offset);
    for (usize index = 0; index < source.Size(); ++index) {
        const FieldNetMeta* meta = source[index].net;
        if (meta == nullptr) {
            fields[index].net = nullptr;
            continue;
        }

        FieldNetMeta* copy = ::new (metas) FieldNetMeta(*meta);
        ++metas;
        copy->group = CopyBytes(meta->group, text);
        fields[index].net = copy;
    }
}

void NumberNetFields(Span<const FieldSchema> fields, Span<const FieldSchema> baseFields,
                     const uint32* baseNumbers, uint32 baseCount, uint32* order,
                     uint32* numbers) noexcept {
    uint32 count = baseCount;
    for (usize index = 0; index < fields.Size(); ++index) {
        numbers[index] = NetFieldIndexNone;
        if (fields[index].net == nullptr) {
            continue;
        }

        uint32 inherited = NetFieldIndexNone;
        for (usize baseIndex = 0; baseCount != 0 && baseIndex < baseFields.Size(); ++baseIndex) {
            if (baseFields[baseIndex].id == fields[index].id) {
                inherited = baseNumbers[baseIndex];
                break;
            }
        }

        // 상속 대조(SameFieldNetMeta)를 지났으므로 기반의 필드는 모두 여기서 번호를 받는다.
        order[inherited != NetFieldIndexNone ? inherited : count++] = static_cast<uint32>(index);
    }

    algo::Sort(Span<uint32>(order + baseCount, count - baseCount),
               [fields](uint32 left, uint32 right) noexcept {
                   const uint32 a = fields[left].net->order;
                   const uint32 b = fields[right].net->order;
                   return a != b ? a < b : left < right;
               });
    for (uint32 number = 0; number < count; ++number) {
        numbers[order[number]] = number;
    }
}

bool SameFieldNetMeta(const FieldNetMeta* left, const FieldNetMeta* right) noexcept {
    if (left == nullptr || right == nullptr) {
        return left == right;
    }

    return left->condition == right->condition && left->quantize == right->quantize &&
           left->predicted == right->predicted && left->atViewTime == right->atViewTime &&
           left->split == right->split && left->delta == right->delta &&
           left->edge == right->edge && left->hasRange == right->hasRange &&
           left->order == right->order &&
           StringView(left->group.Data(), left->group.Size()) ==
               StringView(right->group.Data(), right->group.Size()) &&
           left->integerMinimum == right->integerMinimum &&
           left->integerSpan == right->integerSpan && left->realMinimum == right->realMinimum &&
           left->realMaximum == right->realMaximum && left->precision == right->precision &&
           left->componentBits == right->componentBits && left->maxCount == right->maxCount &&
           left->maxElementBytes == right->maxElementBytes;
}

} // namespace rocks::detail
