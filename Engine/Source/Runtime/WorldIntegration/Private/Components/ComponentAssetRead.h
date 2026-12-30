#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// object를 T로 빌려 read(값)을 부른다. 로드 통지가 에셋 범위 안에서 재생 자료를 읽을 때 쓴다. 오류:
// T가 아니면 TypeMismatch, 빌리기 오류, read의 오류.
//
// 사용 예(AssetManager::With 안):
//   auto read = ReadComponentAsset<AnimationGraph>(registry, object,
//                                                  [&](const AnimationGraph& graph) noexcept {
//                                                      return ReadGraph(graph, out);
//                                                  });
template <class T, class Fn>
Result<void> ReadComponentAsset(ObjectRegistry& registry, ObjectHandle object, Fn&& read) noexcept {
    auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? read(static_cast<const T&>(*value.Value()))
                 : Result<void>::Failure(value.Error());
}

} // namespace rocks
