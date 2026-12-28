#pragma once

#include <Core/TypeKey.h>

namespace rocks {

// 노드가 보인 상태를 받는다. view는 부르는 동안만 유효하다.
using AnimationDebugReceiver = void (*)(void* user, const void* view) noexcept;

// 어떤 타입의 상태를 누구에게 줄지다(Docs/Design/AnimationGraph 22.6절). 손으로 채우지 않는다.
// AnimationGraphInstance::ForEachDebugView가 만든다.
struct AnimationDebugVisitor {
    // visitor는 이 값보다 오래 살아야 한다.
    template <typename View, typename Visitor>
    static AnimationDebugVisitor Of(Visitor& visitor) noexcept {
        return {.key = TypeKeyOf<View>(),
                .user = const_cast<void*>(static_cast<const void*>(&visitor)),
                .receive = [](void* user, const void* view) noexcept {
                    (*static_cast<Visitor*>(user))(*static_cast<const View*>(view));
                }};
    }

    const void* key = nullptr;
    void* user = nullptr;
    AnimationDebugReceiver receive = nullptr;
};

} // namespace rocks
