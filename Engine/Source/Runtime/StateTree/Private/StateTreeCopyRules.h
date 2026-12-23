#pragma once

#include <Meta/TypeSchema.h>
#include <StateTree/StateTreePropertyCopy.h>
#include <StateTree/StateTreePropertyRefType.h>

namespace rocks {

class TypeRegistry;

// property binding 호환과 복사 종류 판정이다(UE GetPropertyCompatibility·
// ResolveCopyInfoBetweenIndirections — Docs/Design/StateTree 7.7절 표, SRD52). 판정은 복사 방향의
// (소스 끝 값, 대상 끝 값)이다 — 출력 binding은 뒤집은 쌍을 넘긴다. 객체 소스 통째(ObjectHandle)는
// 부르는 쪽이 따로 본다.
//
// 사용 예:
//   const StateTreeCopyRules::Decision decision = StateTreeCopyRules::Decide(types, from, to);
//   if (!decision.compatible) { /* Error: properties are incompatible */ }
class ROCKS_STATETREE_API StateTreeCopyRules {
public:
    // 끝 값 하나의 형식 정보다(EndTypeOf가 ValueLocation에서 옮긴다).
    struct EndType {
        ValueKind kind = ValueKind::Opaque;
        TypeId target{};
        ValueKind elementKind = ValueKind::Opaque;
        TypeId elementTarget{};
        ValueKind keyKind = ValueKind::Opaque;
        TypeId keyTarget{};
        uint32 elementCount = 0;
        // Enum 끝 값의 underlying 종류다(그 밖은 Opaque).
        ValueKind underlying = ValueKind::Opaque;
        // Array<Enum> 끝 값 원소의 underlying 종류다(그 밖은 Opaque).
        ValueKind elementUnderlying = ValueKind::Opaque;
        bool bit = false;
        bool whole = false;
        // 묶음의 형식 지움 컨테이너 통째다(같은 형식의 C++ 컨테이너와 배치가 다르다 — 8.2절).
        bool erased = false;
    };

    struct Decision {
        bool compatible = false;
        StateTreeCopyKind kind = StateTreeCopyKind::Plain;
        ValueKind promoteFrom = ValueKind::Opaque;
        ValueKind promoteTo = ValueKind::Opaque;
    };

    // location 끝 값의 형식 정보다(enum의 underlying은 types에서 연다 — 열지 못하면 Opaque).
    static EndType EndTypeOf(TypeRegistry& types, const ValueLocation& location) noexcept;

    // 끝 값을 가리키는 property ref의 형식이다(8.7절). struct 통째는 어느 ref도 받지 않는다(빈
    // 형식).
    static StateTreePropertyRefType ReferenceTypeOf(const ValueLocation& location) noexcept;

    // location의 끝 값을 읽고 쓰는 함수들을 end에 채운다. 단계(stepsBegin·stepsCount)는 부르는 쪽이
    // 둔다.
    static void DescribeEnd(const ValueLocation& location, StateTreeCopyEnd& end) noexcept;

    // kind 복사가 쓰지 않는 칸을 비운다. from·to는 복사 방향의 끝이다(7.7절).
    static void KeepUsedColumns(StateTreeCopyKind kind, StateTreeCopyEnd& from,
                                StateTreeCopyEnd& to) noexcept;

    // from → to 복사를 판정한다. 참조 파생(Weak·Soft)은 types에서 형식을 열어 본다(열지 못하면
    // 호환되지 않는다).
    static Decision Decide(TypeRegistry& types, const EndType& from, const EndType& to) noexcept;

    // 수 승격 표의 쌍인지다(Bool·UInt8·Int32·UInt32·Int64·Float32·Float64 — 7.7절).
    static bool CanPromote(ValueKind from, ValueKind to) noexcept;

    // source 대상 형식의 참조가 target 대상 형식의 참조 자리에 들어갈 수 있는지다(빈 target =
    // Object — 모두 받는다).
    static bool ReferenceDerives(TypeRegistry& types, TypeId source, TypeId target) noexcept;
};

} // namespace rocks
