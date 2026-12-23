#pragma once

#include "ComponentTreeItem.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// Inspector 컴포넌트 트리의 모델이다(Docs/Design/RocksStrata 47.4절 — UE
// USubobjectDataSubsystem::GatherSubobjectData). 뿌리는 Actor 행 하나이고 그 자식은 루트 컴포넌트,
// 부착되지 않은 SceneComponent, SceneComponent가 아닌 컴포넌트 순이다. 부착 자식은 부모 컴포넌트
// 아래다(다른 Actor에 부착된 컴포넌트는 Actor 행 바로 아래). 형제는 컴포넌트를 더한 순서다. 파괴
// 대기는 빠진다.
//
// 문서가 바뀌면 Rebuild로 통째로 다시 짓는다. 키는 객체 handle에서 나와 펼침·선택이 이어진다.
// 게임 스레드 전용이다.
//
// 사용 예:
//   ComponentTreeModel model(allocator);
//   if (model.Rebuild(world, actor)) {
//       for (const uint32 child : model.Item(ComponentTreeActorItem).children) { ... }
//   }
//
// 수명: 항목 참조·번호는 다음 Rebuild·Clear까지 유효하다.
class ComponentTreeModel final {
public:
    explicit ComponentTreeModel(Allocator& allocator) noexcept;

    ComponentTreeModel(ComponentTreeModel&&) noexcept = default;
    ComponentTreeModel& operator=(ComponentTreeModel&&) noexcept = default;

    // actor의 트리로 다시 짓는다. 오류(모델은 빈다): actor가 이 World의 살아 있는 Actor가 아니면
    // NotFound, 타입·이름을 읽지 못하면 그 오류, 할당 실패.
    Result<void> Rebuild(World& world, ObjectHandle actor) noexcept;
    void Clear() noexcept;

    // 보이는 Actor다(비었으면 null).
    ObjectHandle Actor() const noexcept {
        return items_.IsEmpty() ? ObjectHandle{} : items_[ComponentTreeActorItem].object;
    }

    uint32 ItemCount() const noexcept {
        return static_cast<uint32>(items_.Size());
    }

    const ComponentTreeItem& Item(uint32 index) const noexcept {
        return items_[index];
    }

    // other와 같은 트리인지다(객체·구조·이름·툴팁).
    bool IsSame(const ComponentTreeModel& other) const noexcept;

    // key·객체의 항목 번호다(없으면 ComponentTreeNoItem).
    uint32 FindByKey(uint64 key) const noexcept;
    uint32 FindByObject(ObjectHandle object) const noexcept;

private:
    uint64 UniqueKey(ObjectHandle object) const noexcept;
    // 항목을 더하고 그 번호를 낸다(이름·툴팁은 뒤에 채운다). 오류: 할당 실패.
    Result<uint32> Add(ObjectHandle object) noexcept;
    Result<void> Build(World& world, ObjectHandle actor) noexcept;
    Result<void> Describe(World& world, ComponentTreeItem& item) const noexcept;

    // 옮겨 담을 수 있게 포인터로 둔다(늘 있다).
    Allocator* allocator_;
    Array<ComponentTreeItem> items_;
    HashMap<uint64, uint32> keyIndex_;
    HashMap<ObjectHandle, uint32> objectIndex_;
};

} // namespace rocks::editor
