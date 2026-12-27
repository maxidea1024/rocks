#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 레벨 선택을 Actor와 컴포넌트로 나눠 읽는다(Docs/Design/RocksStrata 47장 STD292). 컴포넌트를 고른
// 선택은 `[Actor, 컴포넌트…]`이므로(UE도 컴포넌트를 고르면 소유 Actor가 함께 골라진다) 원소가 모두
// Actor라고 보면 안 된다. 선택을 읽는 곳은 이 객체로 나눠 읽는다.
//
// 순서는 고른 순서 그대로다(마지막이 가장 최근). 파괴 대기거나 이 World의 Actor·컴포넌트가 아닌
// 원소는 빠진다. 다시 Read하면 앞 목록을 덮고 쥔 저장소를 다시 쓴다(프레임마다 불러도 된다).
//
// 사용 예:
//   LevelSelectionView selected(allocator);
//   if (auto read = selected.Read(world, document.Selection().Elements()); !read) { ... }
//   if (selected.Components().IsEmpty()) { /* Actor만 골랐다 */ }
//
// 게임 스레드 전용이다.
class ROCKS_EDITORBACKEND_API LevelSelectionView {
public:
    explicit LevelSelectionView(Allocator& allocator) noexcept;

    // selection을 나눠 담는다. 오류: 할당 실패 OutOfMemory(목록은 비어 있다).
    Result<void> Read(World& world, Span<const ObjectHandle> selection) noexcept;
    void Clear() noexcept;

    Span<const ObjectHandle> Actors() const noexcept {
        return actors_.View();
    }

    Span<const ObjectHandle> Components() const noexcept {
        return components_.View();
    }

    // 이 목록에 든 Actor나 컴포넌트인지다.
    bool Contains(ObjectHandle handle) const noexcept {
        return index_.Contains(handle);
    }

    // 고른 것이 actor 하나뿐인지다(그 컴포넌트가 함께 골라졌어도 참이다).
    bool IsOnlyActor(ObjectHandle actor) const noexcept;

    // 옮길 SceneComponent를 out에 담는다(먼저 비운다, 고른 순서 — 47.1절 정규화). 컴포넌트를
    // 골랐으면 그 가운데 SceneComponent만이고, 조상 컴포넌트가 함께 골라진 것은 뺀다. 아니면
    // Actor의 루트 컴포넌트이고, 조상 Actor가 함께 골라졌거나 루트가 없는 것과 레벨 스크립트는
    // 뺀다. Read한 World를 준다. 오류: 할당 실패 OutOfMemory(out은 비어 있다).
    Result<void> ManipulationRoots(World& world, Array<ObjectHandle>& out) const noexcept;

private:
    // component의 부착 조상이 함께 골라졌는지다(컴포넌트 선택이면 조상 컴포넌트, 루트는 조상
    // Actor).
    bool HasSelectedAncestor(World& world, ObjectHandle component) const noexcept;

    Array<ObjectHandle> actors_;
    Array<ObjectHandle> components_;
    HashSet<ObjectHandle> index_;
};

} // namespace rocks::editor
