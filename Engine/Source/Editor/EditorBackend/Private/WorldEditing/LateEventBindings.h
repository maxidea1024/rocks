#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

// 삭제 한 번의 두 기록(인스턴스와 보통 Actor)이 나눠 쥐는 이벤트 연결이다. undo는 인스턴스의 기록을
// 먼저 적용하므로, 인스턴스에서 아직 없는 보통 Actor로 가는 연결은 여기에 남겨 두고 보통 Actor의
// 기록이 되살린 뒤 잇는다. 소유 스레드 전용이다.
class LateEventBindings {
public:
    explicit LateEventBindings(Allocator& allocator) noexcept : events_(allocator) {
    }

    // events 가운데 지금 이을 수 있는 것을 잇고 나머지를 남긴다. 한 이벤트 필드의 연결을 하나
    // 남기면 그 필드의 뒤 연결도 남긴다(부르는 차례가 바뀌지 않는다). 남기지 못한 연결은 Warning을
    // 남기고 버린다.
    void BindOrKeep(World& world, Span<const GraphDeferredEvent> events) noexcept;

    // 남긴 연결을 잇고 비운다. 여전히 대상이 없는 것은 버린다.
    void BindKept(World& world) noexcept;

    void Clear() noexcept {
        events_.Clear();
    }

private:
    bool KeepsField(const GraphDeferredEvent& event) const noexcept;

    Array<GraphDeferredEvent> events_;
};

} // namespace rocks::editor::detail
