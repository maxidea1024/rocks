#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/String.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyPath.h>

namespace rocks::detail {

// World의 셀 사이 참조 연결 하나다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.2절 e1-D5).
struct EntityLink {
    explicit EntityLink(Allocator& allocator) noexcept
        : subPath(allocator), path(allocator), counts(allocator) {
    }

    // 참조 주체와 그것이 든 Level이다. referrer가 null이면 버린 연결이다(Compact가 치운다).
    ObjectHandle referrer;
    ObjectHandle level;
    // 대상 Actor의 World 안 Entity ID와 그 아래 이름 사슬이다.
    Guid entity;
    String subPath;
    // referrer 안 weak 자리의 경로다.
    Array<PathStep> path;
    // 경로의 배열 단계마다 쿠킹한 원소 수다. 달라졌으면 게임이 배열을 고친 것이라 자리가 다른
    // 원소일 수 있다.
    Array<uint32> counts;
    // World가 그 자리에 마지막으로 쓴 대상이다(아직 풀지 못했으면 null).
    ObjectHandle written;
    // 같은 대상 Entity ID를 가진 다음 연결이다.
    uint32 next = 0;
};

// 대상 Entity ID로 찾는 연결 표다. World가 하나 갖고 소유 스레드에서만 쓴다. 값만 들고 객체에 닿지
// 않는다(풀기·쓰기는 World의 AdoptEntityLinks가 한다).
class ROCKS_WORLD_API EntityLinkTable {
public:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit EntityLinkTable(Allocator& allocator) noexcept : links_(allocator), heads_(allocator) {
    }

    // link를 끝에 넣는다. 할당 실패면 표는 그대로다.
    Result<void> Add(EntityLink&& link) noexcept;

    // entity를 대상으로 하는 첫 연결의 번호다(없으면 None). 다음은 link.next다.
    uint32 First(const Guid& entity) const noexcept;

    Span<EntityLink> Links() noexcept {
        return links_.View();
    }

    Span<const EntityLink> Links() const noexcept {
        return links_.View();
    }

    // 버린 연결(referrer가 null)을 치우고 색인을 다시 만든다. 번호가 바뀐다. 할당하지 않는다.
    void Compact() noexcept;

    void Clear() noexcept;

private:
    Array<EntityLink> links_;
    HashMap<Guid, uint32> heads_;
};

} // namespace rocks::detail
