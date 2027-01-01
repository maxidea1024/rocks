#pragma once

#include <Core/Traits.h>
#include <Platform/FloatingPointEnvironment.h>

namespace rocks::net {

// function()을 정한 부동소수점 환경에서 부른다. 같은 값이 언제나 같은 byte가 되어야 하는 계산에
// 쓴다. 드라이버나 미들웨어가 스레드의 반올림을 바꿔 놓으면, 두 쪽의 schema 해시가 갈리거나 같은
// 값이 바뀐 것으로 보이고, 받는 쪽은 옳은 값을 손상으로 본다. 안에서 다시 불러도 된다.
template <class Function>
void WithExactReals(Function&& function) noexcept {
    // 대개는 이미 정한 환경이다. 바꿀 것이 없으니 바로 부른다.
    if (platform::IsDeterministicFloatingPointEnvironment()) {
        function();
        return;
    }

    using Stored = RemoveReferenceT<Function>;
    (void)platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { (*static_cast<Stored*>(context))(); }, &function);
}

} // namespace rocks::net
