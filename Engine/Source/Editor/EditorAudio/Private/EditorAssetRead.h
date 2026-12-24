#pragma once

#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// 대표 에셋을 T로 읽는다. 다른 형식이면 null이다. 부르는 쪽이 패키지를 열어 둔 동안만 쓴다.
//
// 사용 예:
//   auto mix = ReadAs<ControlMix>(registry, access, asset);
//   if (mix && mix.Value() != nullptr) { /* mix.Value()->stages */ }
template <class T>
Result<const T*> ReadAs(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle asset) noexcept {
    auto borrowed = registry.Resolve<T>(access, asset);
    if (!borrowed) {
        return borrowed.Error() == ErrorCode::TypeMismatch
                   ? Result<const T*>::Success(nullptr)
                   : Result<const T*>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? Result<const T*>::Success(value.Value())
                 : Result<const T*>::Failure(value.Error());
}

} // namespace rocks::editor
