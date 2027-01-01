#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;
struct GraphExternal;

} // namespace rocks

namespace rocks::editor {

class ObjectRemapTable;
class StructuralStep;
class TransactionHistory;

} // namespace rocks::editor

// 없앤 객체를 그래프로 쥐는 기록들이 함께 쓰는 조각이다(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.11절, Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절).
namespace rocks::editor::detail {

// 회수가 끝나 붙잡힌 노드인지다(아니면 회수 대기 — 외부 Borrow 등).
bool IsReclaimed(World& world, ObjectHandle node) noexcept;

// 노드들의 부착 자식 순서다. 그래프는 노드 순서로 자식을 다시 이으므로 되살린 뒤 맞춘다.
class ChildOrders {
public:
    explicit ChildOrders(Allocator& allocator) noexcept;

    // nodes 가운데 자식이 둘 이상인 SceneComponent의 순서를 새로 담는다. 오류: 할당 실패, With의
    // 오류(SceneComponent가 아닌 노드는 건너뛴다).
    Result<void> Capture(World& world, Span<const ObjectHandle> nodes) noexcept;
    // 담은 순서로 맞춘다. 되살아나지 않은 부모와 자식(클래스에서 사라진 선언 부분)은 건너뛰고, 그
    // 밖의 실패는 Warning이다(순서만 다르다).
    void Restore(World& world) const noexcept;
    void Empty() noexcept;
    // 쥔 handle을 바꾸고 바뀌었는지를 돌려준다.
    bool RemapObjects(const ObjectRemapTable& table) noexcept;

private:
    // parent의 자식은 children_[start, start + count)다.
    struct Order {
        ObjectHandle parent{};
        uint32 start = 0;
        uint32 count = 0;
    };

    Array<Order> orders_;
    Array<ObjectHandle> children_;
};

// 고정하지 못한 수와 첫 오류다.
struct PinFailures {
    usize count = 0;
    ErrorCode error = ErrorCode::None;
};

// "없음" 동안 쥐는 강한 import다. 바깥 대상이 없앤 객체의 강한 참조로만 살던 것이어도 되살릴 때까지
// 회수되지 않게 한다(UE FTransaction::AddReferencedObjects). 약한 import는 쥐지 않는다. 다른 구조
// 단계가 덮는 대상은 기록부가 놓게 한다.
class ImportPins {
public:
    explicit ImportPins(Allocator& allocator) noexcept;

    // externals의 강한 대상을 새로 쥔다.
    PinFailures Pin(World& world, Span<const GraphExternal> externals) noexcept;
    // covering이 덮는 대상의 고정을 놓는다.
    void ReleaseCovered(const StructuralStep& covering) noexcept;
    // history가 덮지 않는 대상만 다시 쥔다.
    PinFailures Refresh(World& world, const TransactionHistory& history) noexcept;
    // 고정만 놓는다(대상 목록은 남아 Refresh가 다시 쥔다).
    void ReleaseAll() noexcept;
    void Empty() noexcept;
    bool RemapObjects(const ObjectRemapTable& table) noexcept;

    Span<const ObjectHandle> Targets() const noexcept {
        return targets_.View();
    }

private:
    Array<ObjectHandle> targets_;
    Array<RootRef<Object>> pins_;
};

} // namespace rocks::editor::detail
