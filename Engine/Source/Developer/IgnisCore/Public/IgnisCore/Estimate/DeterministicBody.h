#pragma once

#include <Core/Traits.h>
#include <Platform/FloatingPointEnvironment.h>

namespace rocks::ignis {

// 인자 없는 함수 객체를 platform::RunWithDeterministicFloatingPoint 안에서 부른다.
//
// 예:
//   RunDeterministicBody([&]() noexcept { result = Compute(input); });
template <class Body>
void RunDeterministicBody(Body&& body) noexcept {
    using Stored = RemoveReferenceT<Body>;
    (void)platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { (*static_cast<Stored*>(context))(); }, &body);
}

} // namespace rocks::ignis
