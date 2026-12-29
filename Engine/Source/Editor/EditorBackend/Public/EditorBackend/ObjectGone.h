#pragma once

#include <Core/Error.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// object가 이미 없어진 객체인지다(회수됐거나 파괴를 요청받음). 약한 참조에는 대상을 지운 뒤에도
// handle이 남으므로, 참조 필드의 값을 화면에 보이거나 비었는지 볼 때 쓴다. null이거나 상태를 읽지
// 못하면 거짓이다.
//
// 사용 예:
//   if (IsObjectGone(world.Objects(), world.Access(), value.reference)) { value.reference = {}; }
inline bool IsObjectGone(const ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return false;
    }

    auto lifecycle = registry.InspectLifecycle(access, object);
    return lifecycle ? lifecycle.Value() != ObjectLifecycle::Alive
                     : lifecycle.Error() == ErrorCode::StaleHandle;
}

} // namespace rocks::editor
