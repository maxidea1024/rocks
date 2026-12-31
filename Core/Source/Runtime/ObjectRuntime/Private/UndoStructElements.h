#pragma once

#include <Base/Compiler.h>
#include <Object/EditObjects.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashMap.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/PreparedStructElements.h>

// StructRefArray 필드와 강한 참조를 담은 struct 필드의 undo 기록이다(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.11절 ST4c3a2·ST4c3a3). 원소 블록을 멤버마다 복사해 기록하고, 적용은
// 블록 소유를 배열과 맞바꾼다. 블록 안의 강한 참조는 handle 값일 뿐이다(간선도 root도 아니다).
// struct 필드는 자리를 옮길 수 없으므로 사본 하나를 기록하고, 적용은 멤버마다 살아 있는 값과
// 맞바꾼다. struct가 담은 ObjectRefArray·StructRefArray 멤버는 사본도 같은 배열이고(ST4c3a4),
// 적용은 배열 객체를 그대로 두고 버퍼만 맞바꾼다.
namespace rocks::detail {

// PreparedStructElements의 묶음 정보와 블록을 undo 기록과 주고받는 통로다.
struct PreparedStructElementsAccess {
    static const StructRefArrayStorage& Storage(const PreparedStructElements& stage) noexcept {
        return *stage.storage_;
    }

    static const StructElementOps* Element(const PreparedStructElements& stage) noexcept {
        return stage.element_;
    }

    static Allocator* ElementAllocator(const PreparedStructElements& stage) noexcept {
        return stage.elementAllocator_;
    }

    static const TypeLease& ElementType(const PreparedStructElements& stage) noexcept {
        return stage.elementType_;
    }

    // Install로 넣은 블록이다(게시·Withdraw 전까지).
    static Span<void* const> Added(const PreparedStructElements& stage) noexcept {
        return stage.added_.View();
    }

    // 묶을 때 있던 원소를 모두 지우고 blocks를 추가 원소로 넣는다(blocks는 빈다). 막 묶은
    // 준비물에만 쓴다. 검증 hook은 부르지 않는다(기록 당시 유효했던 값). 오류: 원소 수 Overflow,
    // 할당 실패. 그때 준비물과 blocks는 그대로다.
    static Result<void> Install(PreparedStructElements& stage, Array<void*>& blocks) noexcept;

    // 게시하지 않은 Install의 블록을 blocks에 돌려 놓는다(할당하지 않는다).
    static void Withdraw(PreparedStructElements& stage, Array<void*>& blocks) noexcept;

    // 게시로 떼어 낸 옛 원소 블록을 blocks로 옮긴다(소멸하지 않는다 — 원소 순서 그대로).
    static void TakeRemoved(PreparedStructElements& stage, Array<void*>& blocks) noexcept;
};

// 원소 struct를 멤버마다 복사할 수 있는지다(17.11절 ST4c3a2 대상 규칙).
bool CanRecordStructElement(const StructView& type) noexcept;

// stage의 원소가 element·type으로 기록한 블록과 같은 형인지다(같은 struct 등록과 같은
// 크기·정렬 — 연산 표는 배열을 만든 모듈마다 다를 수 있다, CN-D32).
bool MatchesRecordedElements(const PreparedStructElements& stage, const StructElementOps& element,
                             const TypeLease& type) noexcept;

// 막 묶은 stage의 원소를 모두 복사해 blocks 끝에 붙인다. 호출자가 owner를 encode 고정으로
// 묶어 둔다. 오류: 할당·멤버 복사 실패(그때 붙인 블록은 blocks에 남는다 — 호출자가 반환한다).
Result<void> CloneStructElements(const PreparedStructElements& stage,
                                 Array<void*>& blocks) noexcept;

// 블록을 역순으로 소멸하고 반환한다(blocks는 빈다).
void DestroyStructElements(Array<void*>& blocks, const StructElementOps& element,
                           Allocator& allocator) noexcept;

// 원소 블록 안의 강한 참조 자리 하나를 받는 함수다. field는 참조를 담은 멤버의 스키마이고 target은
// 기대 타입이다. handle을 바꿔도 된다(블록이 배열에 들어 있지 않을 때만).
using StructReferenceVisitor = void (*)(void* user, ObjectHandle& handle, const FieldSchema& field,
                                        TypeId target) noexcept;

// 블록의 강한 참조 자리를 멤버 순서로 방문한다(null 포함, 할당하지 않는다).
void VisitStructReferences(const StructView& type, void* block, StructReferenceVisitor visit,
                           void* user) noexcept;

// Install 뒤 다시 묶은 stage의 묶음 게시 선언을 붙인다: 지울 원소와 넣을 원소의 handle 다중집합
// 차이만 선언한다. 살아 있는 대상은 모두 멤버의 기대 타입을 확인하고, 그대로 남는 대상은 죽어
// 있어도 받는다. 오류: 새로 들어오는 죽은 대상 StaleHandle, 기대 타입이 아니면 TypeMismatch, 할당
// 실패.
Result<void> AppendStructReferenceChanges(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          const PreparedStructElements& stage,
                                          HashMap<ObjectHandle, usize>& counts,
                                          Array<BatchTargetCheck>& targets,
                                          Array<BatchEdgeChange>& edges) noexcept;

// struct 필드 값 하나를 기록하고 멤버마다 맞바꿀 수 있는지다(CanRecordStructElement에 더해 값
// 멤버의 무할당 교환을 요구한다). 강한 참조가 없는 struct는 거짓이다(값 상자로 기록한다).
bool CanRecordStruct(const StructView& type) noexcept;

// source를 allocator에 만든 새 블록으로 멤버마다 복사한다. 호출자가 owner를 encode 고정으로 묶어
// 둔다. 오류: 할당·멤버 복사 실패(그때 남는 블록은 없다).
Result<void*> CloneStruct(const StructView& type, void* source, Allocator& allocator) noexcept;

// CloneStruct의 블록을 소멸하고 반환한다.
void DestroyStruct(const StructView& type, void* block, Allocator& allocator) noexcept;

// live(객체 안 값)를 recorded(사본)로 바꾸는 묶음 게시 선언을 붙인다. 자리마다 비교해 handle이 같은
// 자리는 그대로 둔다(대상이 죽어 있어도 받는다). 배열 멤버는 배열마다 옛·새 handle의 다중집합
// 차이를 선언한다(counts는 그 계산의 임시 자리다). 오류: 새 대상이 죽었으면 StaleHandle, 기대
// 타입이 아니면 TypeMismatch, 두 배열의 allocator가 다르면 InvalidArgument, 할당 실패.
Result<void> AppendStructSwapChanges(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     const StructView& type, void* live, void* recorded,
                                     HashMap<ObjectHandle, usize>& counts,
                                     Array<BatchTargetCheck>& targets,
                                     Array<BatchEdgeChange>& edges) noexcept;

// 구간 안에서 live와 recorded의 멤버를 맞바꾼다(무할당·무실패). AppendStructSwapChanges로 선언한 뒤
// 두 값이 바뀌지 않았어야 한다.
void SwapStructMembers(ObjectBatchPublish& batch, const StructView& type, void* live,
                       void* recorded) noexcept;

} // namespace rocks::detail

#endif
