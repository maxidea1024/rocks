#pragma once

#include <Base/Compiler.h>
#include <Object/EditObjects.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashMap.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/PreparedReferences.h>
#include <Object/PreparedStructElements.h>

// undo 참조 기록의 적용 준비다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a):
// ApplyUndo의 대상 하나(SwapTarget)가 값 자리와 같은 묶음 게시 구간에서 참조 필드를 바꾼다.
namespace rocks::detail {

// UndoReferenceValue의 내부 칸에 닿는 통로다(EditUndoReferences.cpp만 쓴다).
struct UndoReferenceAccess;

// 두 필드가 같은 FieldId·같은 모양(종류·값·원소·키 형식·원소 상한)인지다(AssignDetachedValues와
// CN-D32 다시 묶기 — 값 기록·참조 기록이 함께 쓴다).
inline bool SameFieldShape(const FieldSchema& left, const FieldSchema& right) noexcept {
    const auto same = [](const ValueType& a, const ValueType& b) noexcept {
        return a.kind == b.kind && a.type == b.type;
    };
    return left.id == right.id && left.kind == right.kind && same(left.value, right.value) &&
           same(left.element, right.element) && same(left.key, right.key) &&
           left.maxElements == right.maxElements;
}

// 대상 하나의 참조 필드 교환 준비다. 준비는 객체를 바꾸지 않는다: 단일 참조는 자리를 찾고(되쓰기 —
// ReadOnly 허용), 컨테이너는 살아 있는 컨테이너에 준비 사본을 묶은 뒤 사본 내용을 기록과 맞바꾼다.
// StructRefArray는 기록 블록을 추가 원소로 넣고, 게시가 떼어 낸 옛 블록을 Commit이 기록에 준다.
// struct 필드는 게시가 멤버마다 기록 사본과 바로 맞바꾼다.
// 간선 변경(옛·새 내용의 다중집합 차이)과 새 대상 재확인을 Targets()·Edges()로 내고, 구간 안
// Publish 뒤 Commit이 기록을 적용 전 내용으로 바꾼다. 실패하면 Abandon이 기록을 그대로 돌려 놓는다.
// 단위는 이동할 수 없어 Reserve가 한 번 확보한 자리를 대상마다 다시 쓴다.
class UndoReferencePlan {
public:
    explicit UndoReferencePlan(Allocator& allocator) noexcept;
    ~UndoReferencePlan();

    UndoReferencePlan(const UndoReferencePlan&) = delete;
    UndoReferencePlan& operator=(const UndoReferencePlan&) = delete;

    // 대상 하나의 참조 필드 수 상한만큼 자리를 확보한다(한 번만 부른다 — 할당 실패 OutOfMemory).
    Result<void> Reserve(usize count) noexcept;

    // object의 참조 필드를 준비한다(앞 준비는 버린다 — Abandon을 먼저 부른다). 오류: 빈 기록·
    // 필드 ID가 다른 기록·다른 allocator의 컨테이너 기록 InvalidArgument, 다른 형식의 컨테이너
    // TypeMismatch, 경로 오류(새 단일
    // 대상의 생존·기대 타입 포함), 할당 실패. 실패해도 이미 맞바꾼 사본은 Abandon이 되돌린다.
    Result<void> Prepare(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle object, Span<const Guid> fields,
                         Span<UndoReferenceValue* const> records) noexcept;

    Span<const BatchTargetCheck> Targets() const noexcept {
        return targets_.View();
    }

    Span<const BatchEdgeChange> Edges() const noexcept {
        return edges_.View();
    }

    // 구간 안에서 준비한 자리를 바꾼다(무할당·무실패).
    void Publish(ObjectBatchPublish& batch) noexcept;

    // 게시하고 구간을 닫은 뒤: 기록을 적용 전 내용으로 두고 사본(옛 버퍼·옛 Map)을 반환한다.
    void Commit() noexcept;

    // 게시하지 않았을 때: 맞바꾼 사본 내용을 기록에 돌려 놓고 사본을 반환한다.
    void Abandon() noexcept;

private:
    struct Unit;

    // StructRefArray 필드 하나를 준비한다(17.11절 ST4c3a2): 배열에 묶고 기록 블록을 추가 원소로
    // 넣은 뒤 간선 변경을 붙인다. 실패하면 Abandon이 블록을 기록에 돌려 놓는다.
    Result<void> PrepareElements(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle object, PropertyPath path, Unit& unit) noexcept;

    // 강한 참조를 담은 struct 필드 하나를 준비한다(17.11절 ST4c3a3): 살아 있는 값의 자리를 찾고
    // 바뀌는 참조 자리의 간선 변경을 붙인다. 기록은 게시 전까지 그대로다.
    Result<void> PrepareStruct(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle object, Unit& unit) noexcept;

    struct Unit {
        explicit Unit(Allocator& allocator) noexcept : stage(allocator), elements(allocator) {
        }

        PreparedReference single;
        PreparedReferences stage;
        PreparedStructElements elements;
        UndoReferenceValue* record = nullptr;
        ObjectHandle previous{};
        // struct 필드의 살아 있는 값 자리다(객체 저장소 안 — 게시까지 옮겨 가지 않는다).
        void* place = nullptr;
        bool swapped = false;
        // 단일 참조가 지금 값과 같아 바꾸지 않는다(게시·재확인·간선 없음).
        bool unchanged = false;
    };

    Allocator* allocator_;
    Unit* units_ = nullptr;
    usize capacity_ = 0;
    usize count_ = 0;
    Array<BatchTargetCheck> targets_;
    Array<BatchEdgeChange> edges_;
    HashMap<ObjectHandle, usize> counts_;
};

} // namespace rocks::detail

#endif
