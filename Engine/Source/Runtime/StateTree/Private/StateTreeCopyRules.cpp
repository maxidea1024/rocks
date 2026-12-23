#include "StateTreeCopyRules.h"

#include <Base/Guid.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>

// property binding 호환 판정이다(Docs/Design/StateTree 7.7절).
namespace rocks {

namespace {

static_assert(sizeof(ClassRef<Object>) == sizeof(Guid) &&
                  alignof(ClassRef<Object>) == alignof(Guid),
              "ClassRef<T> holds only a TypeId for every T");

// 크기만큼 byte 복사하는 같은 형식 값이다(7.7절 Plain 행).
bool IsPlainKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Guid:
    case ValueKind::AssetId:
    case ValueKind::Name:
    case ValueKind::ClassReference:
    case ValueKind::Digest256:
    case ValueKind::Enum:
        return true;
    default:
        return false;
    }
}

bool IsReferenceKind(ValueKind kind) noexcept {
    return kind == ValueKind::WeakObjectReference || kind == ValueKind::SoftObjectReference;
}

// 값 종류·대상 형식·내부 형식·키·N이 모두 같다.
bool SameType(const StateTreeCopyRules::EndType& from,
              const StateTreeCopyRules::EndType& to) noexcept {
    return from.kind == to.kind && from.target == to.target && from.elementKind == to.elementKind &&
           from.elementTarget == to.elementTarget && from.keyKind == to.keyKind &&
           from.keyTarget == to.keyTarget && from.elementCount == to.elementCount;
}

// 승격에 쓰는 수 종류다(enum은 underlying).
ValueKind NumericKind(ValueKind kind, ValueKind underlying) noexcept {
    return kind == ValueKind::Enum ? underlying : kind;
}

StateTreeCopyRules::Decision Make(StateTreeCopyKind kind, ValueKind from = ValueKind::Opaque,
                                  ValueKind to = ValueKind::Opaque) noexcept {
    StateTreeCopyRules::Decision decision;
    decision.compatible = true;
    decision.kind = kind;
    decision.promoteFrom = from;
    decision.promoteTo = to;
    return decision;
}

void ClearArrayPromotion(StateTreeCopyEnd& end) noexcept {
    end.elementAddress = nullptr;
    end.elementOps = nullptr;
    end.elementSlotAccess = nullptr;
    end.arrayResize = nullptr;
}

ValueKind EnumUnderlying(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.AcquireValueType(type, TypeKind::Enum);
    return lease ? lease.Value().Enum().underlying : ValueKind::Opaque;
}

} // namespace

StateTreeCopyRules::EndType StateTreeCopyRules::EndTypeOf(TypeRegistry& types,
                                                          const ValueLocation& location) noexcept {
    EndType type;
    type.kind = location.Kind();
    type.target = location.TargetType();
    type.elementKind = location.ElementKind();
    type.elementTarget = location.ElementTargetType();
    type.keyKind = location.KeyKind();
    type.keyTarget = location.KeyTargetType();
    type.elementCount = location.ElementCount();
    type.bit = location.IsBit();
    type.whole = location.IsWholeValue();
    type.erased = location.ErasedCopy() != nullptr;
    if (type.kind == ValueKind::Enum) {
        type.underlying = EnumUnderlying(types, type.target);
    }

    if (type.kind == ValueKind::Array && type.elementKind == ValueKind::Enum) {
        type.elementUnderlying = EnumUnderlying(types, type.elementTarget);
    }

    return type;
}

StateTreePropertyRefType
StateTreeCopyRules::ReferenceTypeOf(const ValueLocation& location) noexcept {
    if (location.IsWholeValue()) {
        return StateTreePropertyRefType{};
    }

    if (location.Kind() == ValueKind::Array) {
        return StateTreePropertyRefType{ValueKind::Array, TypeId{}, location.ElementKind(),
                                        location.ElementTargetType()};
    }

    return StateTreePropertyRefType{location.Kind(), location.TargetType(), ValueKind::Opaque,
                                    TypeId{}};
}

void StateTreeCopyRules::DescribeEnd(const ValueLocation& location,
                                     StateTreeCopyEnd& end) noexcept {
    end.whole = location.IsWholeValue();
    end.ops = location.Ops();
    end.readBit = location.ReadBit();
    end.writeBit = location.WriteBit();
    end.elementAddress = location.ElementAddress();
    end.elementOps = location.ElementOps();
    end.elementSlotAccess = location.ElementSlotAccess();
    end.slotAccess = location.SlotAccess();
    end.erasedCopy = location.ErasedCopy();
    end.arrayResize = location.ArrayResize();
}

void StateTreeCopyRules::KeepUsedColumns(StateTreeCopyKind kind, StateTreeCopyEnd& from,
                                         StateTreeCopyEnd& to) noexcept {
    // 배열 승격 칸은 PromoteArray만 쓴다. 길이 함수는 대상 배열 것만 쓴다.
    if (kind != StateTreeCopyKind::PromoteArray) {
        ClearArrayPromotion(from);
        ClearArrayPromotion(to);
    }

    from.arrayResize = nullptr;
    // 상자 복사 함수는 BagContainer의 대상 것만 쓴다.
    from.erasedCopy = nullptr;
    if (kind != StateTreeCopyKind::BagContainer) {
        to.erasedCopy = nullptr;
    }
}

bool StateTreeCopyRules::CanPromote(ValueKind from, ValueKind to) noexcept {
    switch (from) {
    case ValueKind::Bool:
        return to == ValueKind::UInt8 || to == ValueKind::Int32 || to == ValueKind::UInt32 ||
               to == ValueKind::Int64 || to == ValueKind::Float32 || to == ValueKind::Float64;
    case ValueKind::UInt8:
        return to == ValueKind::Int32 || to == ValueKind::UInt32 || to == ValueKind::Int64 ||
               to == ValueKind::Float32 || to == ValueKind::Float64;
    case ValueKind::Int32:
    case ValueKind::UInt32:
        return to == ValueKind::Int64 || to == ValueKind::Float32 || to == ValueKind::Float64;
    case ValueKind::Float32:
        return to == ValueKind::Int32 || to == ValueKind::Int64 || to == ValueKind::Float64;
    case ValueKind::Float64:
        return to == ValueKind::Int32 || to == ValueKind::Int64 || to == ValueKind::Float32;
    default:
        return false;
    }
}

bool StateTreeCopyRules::ReferenceDerives(TypeRegistry& types, TypeId source,
                                          TypeId target) noexcept {
    if (target == TypeId{} || source == target) {
        return true;
    }

    if (source == TypeId{}) {
        return false;
    }

    auto sourceType = types.AcquireReferenceTarget(source);
    auto targetType = types.AcquireReferenceTarget(target);
    return sourceType && targetType && sourceType.Value().SatisfiesReference(targetType.Value());
}

StateTreeCopyRules::Decision StateTreeCopyRules::Decide(TypeRegistry& types, const EndType& from,
                                                        const EndType& to) noexcept {
    // struct 통째 ↔ 같은 struct 형식 멤버다(UE CopyStruct).
    if (from.whole || to.whole) {
        const EndType& member = from.whole ? to : from;
        const EndType& whole = from.whole ? from : to;
        if (!member.whole && !member.bit && member.kind == ValueKind::Struct &&
            member.target == whole.target) {
            return Make(StateTreeCopyKind::Struct);
        }

        return Decision{};
    }

    // bit 끝 값: Bool ↔ Bool은 Bit, bit Bool 소스는 수로 승격한다(UE CopyBool·PromoteBoolTo*).
    if (from.bit || to.bit) {
        if (from.kind == ValueKind::Bool && to.kind == ValueKind::Bool) {
            return Make(StateTreeCopyKind::Bit);
        }

        if (from.bit && CanPromote(ValueKind::Bool, NumericKind(to.kind, to.underlying)) &&
            to.kind != ValueKind::Enum) {
            return Make(StateTreeCopyKind::Promote, ValueKind::Bool, to.kind);
        }

        return Decision{};
    }

    if (SameType(from, to)) {
        // 묶음의 형식 지움 컨테이너는 상자끼리만 통째로 옮긴다. 한쪽만 형식 지움이면 Array는
        // 원소마다 옮기고, Map·Set은 C++ 쪽에 형식 없이 넣는 길이 없어 호환되지 않는다(SRD57).
        if (from.erased && to.erased) {
            return Make(StateTreeCopyKind::BagContainer);
        }

        if (from.erased || to.erased) {
            return from.kind == ValueKind::Array ? Make(StateTreeCopyKind::PromoteArray)
                                                 : Decision{};
        }

        return Make(IsPlainKind(from.kind) ? StateTreeCopyKind::Plain : StateTreeCopyKind::Complex);
    }

    // Enum 소스 → underlying과 같은 정수 대상이다(UE enum underlying SameType).
    if (from.kind == ValueKind::Enum && to.kind == from.underlying) {
        return Make(StateTreeCopyKind::Plain);
    }

    // 클래스 id를 Guid로 받는다(11.11절 — 두 형식의 배치가 같다).
    if (from.kind == ValueKind::ClassReference && to.kind == ValueKind::Guid) {
        return Make(StateTreeCopyKind::Plain);
    }

    // Weak·Soft 참조 파생이다(S가 T의 파생 — 두 형식의 배치가 같다).
    if (IsReferenceKind(from.kind) && from.kind == to.kind &&
        ReferenceDerives(types, from.target, to.target)) {
        return Make(StateTreeCopyKind::Complex);
    }

    // 수 승격·강등이다(Enum 대상은 같은 enum 소스만 — 수 → enum 없음).
    const ValueKind numericFrom = NumericKind(from.kind, from.underlying);
    if (to.kind != ValueKind::Enum && CanPromote(numericFrom, to.kind)) {
        return Make(StateTreeCopyKind::Promote, numericFrom, to.kind);
    }

    // Array<A> → Array<B>다(원소 승격 또는 Weak 파생 — UE bPromoteArrayCopy).
    if (from.kind == ValueKind::Array && to.kind == ValueKind::Array) {
        const ValueKind elementFrom = NumericKind(from.elementKind, from.elementUnderlying);
        if (to.elementKind != ValueKind::Enum && CanPromote(elementFrom, to.elementKind)) {
            return Make(StateTreeCopyKind::PromoteArray, elementFrom, to.elementKind);
        }

        if (from.elementKind == ValueKind::WeakObjectReference &&
            to.elementKind == ValueKind::WeakObjectReference &&
            ReferenceDerives(types, from.elementTarget, to.elementTarget)) {
            return Make(StateTreeCopyKind::PromoteArray);
        }
    }

    return Decision{};
}

} // namespace rocks
