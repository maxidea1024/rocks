#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

// 에이전트에게 보이는 짧은 객체 번호다(`#12`). GUID 하나가 토큰 스무 개쯤이라 번호로 바꿔 말한다.
// 번호는 다시 쓰지 않는다. Actor는 엔티티 GUID도 기억하므로 지웠다가 undo로 되살려도, 레벨을
// 닫았다 다시 열어도, 에디터를 다시 켜도(AgentObjectIdStore) 같은 번호다.
//
// 사용 예:
//   const uint32 id = ids.IdOf(actor, world.GetEntityId(actor));   // 처음 보면 새 번호
//   const ObjectHandle again = ids.ObjectOf(id, world);            // 없어졌으면 빈 handle
class AgentObjectIds final {
public:
    // 엔티티가 있는 번호다.
    struct Named {
        uint32 id = 0;
        Guid entity;
    };

    explicit AgentObjectIds(Allocator& allocator) noexcept
        : byId_(allocator), byHandle_(allocator), byEntity_(allocator), named_(allocator) {
    }

    // handle의 번호다. 처음이면 새로 준다. entity가 있으면 그 엔티티의 옛 번호를 이어 쓴다. 자리를
    // 얻지 못하면 0이다.
    uint32 IdOf(ObjectHandle handle, const Guid& entity = {}) noexcept;
    // 번호의 객체가 world에 지금 있으면 그 handle이다. 모르는 번호이거나 world에 없으면 비어 있다.
    ObjectHandle ObjectOf(uint32 id, World& world) const noexcept;
    // 마지막으로 본 handle이다. 이미 사라진 객체일 수 있다.
    ObjectHandle HandleOf(uint32 id) const noexcept;

    // 레벨이 닫혔다. 객체를 모두 잊고 엔티티의 번호만 남긴다. 다음 번호는 이어서 센다 — 에이전트가
    // 기억하는 옛 번호가 다른 객체를 가리키지 않게 한다.
    void ForgetObjects() noexcept;

    // 모두 잊고 next부터 센다.
    void Reset(uint32 next) noexcept;
    // 다음에 줄 번호만 바꾼다. 이미 준 번호보다 커야 한다.
    void SetNext(uint32 next) noexcept {
        next_ = next;
    }

    // 앞선 실행이 준 번호를 되살린다. isMine이면 이 에디터의 것이라 Names에도 넣고, 같은 엔티티에
    // 번호가 여럿이면 앞으로 그 번호를 쓴다. 할당하지 못하면 그 번호만 잊는다.
    void Restore(const Named& name, bool isMine) noexcept;

    // 이 에디터가 준 엔티티 번호다. 커지는 순서다.
    Span<const Named> Names() const noexcept {
        return named_.View();
    }

    // 다음에 줄 번호다.
    uint32 Next() const noexcept {
        return next_;
    }

private:
    struct Entry {
        ObjectHandle handle;
        Guid entity;
    };

    uint32 next_ = 1;
    HashMap<uint32, Entry> byId_;
    HashMap<ObjectHandle, uint32> byHandle_;
    HashMap<Guid, uint32> byEntity_;
    Array<Named> named_;
};

} // namespace rocks::editor
