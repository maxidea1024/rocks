#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/String.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyPath.h>

namespace rocks::detail {

// 같은 key를 가진 연결의 앞뒤 번호다(EntityLinkTable::None이면 끝).
struct EntityLinkChain {
    uint32 next = NumericLimits<uint32>::Max();
    uint32 previous = NumericLimits<uint32>::Max();
};

// 채울 대상을 기다리는 weak 자리 하나다. 스트리밍 셀 사이의 참조(Docs/Design/ScriptRuntime/
// 52-EI4e.ko.md 52.2절 e1-D5)와, 일부만 만든 prefab이 옆의 Actor를 가리키던 자리
// (Docs/Design/GameNetworking 6.59절)다.
struct EntityLink {
    explicit EntityLink(Allocator& allocator) noexcept
        : subPath(allocator), path(allocator), counts(allocator) {
    }

    // 참조를 담은 객체, 그것이 든 Level과 Actor다. referrer가 null이면 버린 연결이다(Compact가
    // 치운다). Actor 안의 것이 아니면 actor가 null이다.
    ObjectHandle referrer;
    ObjectHandle level;
    ObjectHandle actor;
    // 대상 Actor의 World 안 Entity ID와 그 아래 이름 사슬이다.
    Guid entity;
    String subPath;
    // referrer 안 weak 자리의 경로다.
    Array<PathStep> path;
    // 경로의 배열 단계마다 연결을 만들 때의 원소 수다. 달라졌으면 게임이 배열을 고친 것이라 자리가
    // 다른 원소일 수 있다.
    Array<uint32> counts;
    // World가 그 자리에 마지막으로 쓴 대상이다(아직 풀지 못했으면 null).
    ObjectHandle written;
    // 같은 대상 Entity ID와 같은 actor의 연결이다. 표가 관리한다.
    EntityLinkChain byEntity;
    EntityLinkChain byActor;
};

// 대상 Entity ID와, 참조를 담은 Actor로 찾는 연결 표다. World가 하나 갖고 소유 스레드에서만 쓴다.
// 값만 들고 객체에 닿지 않는다(풀기와 쓰기는 World가 한다).
class ROCKS_WORLD_API EntityLinkTable {
public:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit EntityLinkTable(Allocator& allocator) noexcept
        : links_(allocator), entities_(allocator), actors_(allocator) {
    }

    // link를 끝에 넣는다. 할당 실패면 표는 그대로다.
    Result<void> Add(EntityLink&& link) noexcept;

    // entity를 대상으로 하는 첫 연결의 번호다(없으면 None). 다음은 link.byEntity.next다.
    uint32 First(const Guid& entity) const noexcept;
    // actor 안의 객체가 담은 첫 연결의 번호다(없으면 None). 다음은 link.byActor.next다.
    uint32 FirstOf(ObjectHandle actor) const noexcept;

    Span<EntityLink> Links() noexcept {
        return links_.View();
    }

    Span<const EntityLink> Links() const noexcept {
        return links_.View();
    }

    // index번째를 뺀다. 값은 표의 크기와 무관하다. 마지막 것이 그 자리로 온다. follow가 가리키던
    // 것의 새 번호를 돌려준다. follow는 None이거나 index가 아닌 번호다.
    //
    // 사용 예(훑으면서 빼기):
    //   for (uint32 at = table.First(entity); at != EntityLinkTable::None;) {
    //       const uint32 next = table.Links()[at].byEntity.next;
    //       at = drop ? table.Remove(at, next) : next;
    //   }
    uint32 Remove(uint32 index, uint32 follow = None) noexcept;
    // actor 안의 객체가 담은 연결을 모두 뺀다.
    void RemoveOf(ObjectHandle actor) noexcept;

    // 버린 연결(referrer가 null)을 뺀다. 번호가 바뀐다. 할당하지 않는다.
    void Compact() noexcept;
    // 연결의 actor를 바꾼 뒤에 부른다. actor로 찾는 색인을 다시 만든다. actor가 바뀐 채로 Remove나
    // Compact를 부르지 않는다. 할당하지 않는다.
    void ReindexActors() noexcept;

    void Clear() noexcept;

private:
    Array<EntityLink> links_;
    HashMap<Guid, uint32> entities_;
    HashMap<ObjectHandle, uint32> actors_;
};

} // namespace rocks::detail
