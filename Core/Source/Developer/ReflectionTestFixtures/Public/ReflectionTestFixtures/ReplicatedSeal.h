#pragma once

#include <Core/Result.h>
#include <Object/ValueCopy.h>

namespace rocks::reflection_fixture {

// 복제하지 않는 멤버다. 형식은 복사할 수 있지만 stubborn이면 그 값의 복사가 실패한다. 복사할 수
// 없는 struct를 담은 InstancedStruct와 같다. 사본도 없어질 때 onDestroy를 부른다.
struct ReplicatedSeal {
    ReplicatedSeal() noexcept = default;
    ~ReplicatedSeal() {
        if (onDestroy != nullptr) {
            onDestroy(user);
        }
    }

    ReplicatedSeal(const ReplicatedSeal&) noexcept = default;
    ReplicatedSeal& operator=(const ReplicatedSeal&) noexcept = default;

    bool stubborn = false;
    void (*onDestroy)(void* user) noexcept = nullptr;
    void* user = nullptr;
};

} // namespace rocks::reflection_fixture

template <>
struct rocks::detail::ValueCopy<rocks::reflection_fixture::ReplicatedSeal> {
    static constexpr bool Supported = true;

    static Result<void> Copy(reflection_fixture::ReplicatedSeal& destination,
                             const reflection_fixture::ReplicatedSeal& source,
                             Allocator&) noexcept {
        if (source.stubborn) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        destination = source;
        return Result<void>::Success();
    }
};
