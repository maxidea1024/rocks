#pragma once

#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

// 에셋 객체에서 재생 자료를 읽는 코드가 함께 쓴다.
namespace rocks::animation_runtime_detail {

// handle이 가리키는 T를 빌려 fn(값)을 부른다.
template <class T, class Fn>
Result<void> WithObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = registry.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return fn(static_cast<const T&>(*value.Value()));
}

} // namespace rocks::animation_runtime_detail
