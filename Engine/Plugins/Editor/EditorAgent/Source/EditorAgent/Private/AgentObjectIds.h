#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 에이전트에게 보이는 짧은 객체 번호다(`#12`). GUID 하나가 토큰 스무 개쯤이라 번호로 바꿔 말한다.
// 번호는 1부터이고 다시 쓰지 않는다. Actor는 엔티티 GUID도 기억하므로 지웠다가 undo로 되살려도
// 같은 번호다.
//
// 사용 예:
//   const uint32 id = ids.IdOf(actor, guid);   // 처음 보면 새 번호
//   const ObjectHandle again = ids.HandleOf(id);
class AgentObjectIds final {
public:
    explicit AgentObjectIds(Allocator& allocator) noexcept
        : entries_(allocator), byHandle_(allocator), byEntity_(allocator) {
    }

    // handle의 번호다. 처음이면 새로 준다. entity가 있으면 그 엔티티의 옛 번호를 이어 쓴다. 자리를
    // 얻지 못하면 0이다.
    uint32 IdOf(ObjectHandle handle, const Guid& entity = {}) noexcept;
    // 번호의 객체다. 모르는 번호면 빈 handle이다. 이미 사라진 객체의 handle일 수 있다.
    ObjectHandle HandleOf(uint32 id) const noexcept;
    // 모든 번호를 잊는다(레벨이 바뀌었다). 다음 번호는 이어서 센다 — 에이전트가 기억하는 옛 번호가
    // 다른 객체를 가리키지 않게 한다.
    void Clear() noexcept;

private:
    uint32 base_ = 0; // 첫 항목의 번호 - 1
    Array<ObjectHandle> entries_;
    HashMap<ObjectHandle, uint32> byHandle_;
    HashMap<Guid, uint32> byEntity_;
};

} // namespace rocks::editor
