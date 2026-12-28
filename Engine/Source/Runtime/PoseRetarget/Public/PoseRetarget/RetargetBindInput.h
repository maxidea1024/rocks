#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <IkRig/IkHierarchyInput.h>

namespace rocks {

class RetargetBinding;

// 리타깃을 연결할 두 메시의 뼈대다. 연결하면서 복사한다.
struct RetargetBindInput {
    IkHierarchyInput source;
    IkHierarchyInput target;
    // 이미 만든 연결이다. 같은 rig를 같은 뼈대에 연결한 것이 있으면 함께 쓴다. 그래야 프로필을 바꿀
    // 때 솔버의 기억이 이어진다. 그 연결을 만든 allocator는 새 연결보다도 오래 살아야 한다.
    // RetargetBindingSet이 채운다.
    Span<const SharedPtr<const RetargetBinding>> siblings{};
};

} // namespace rocks
