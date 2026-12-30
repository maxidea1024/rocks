#pragma once

#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// object의 값을 읽기로 빌려 read(const T&)를 부른다. read는 Result<void>를 준다. 빌린 동안에는 같은
// 객체를 쓰기로 빌릴 수 없다. 오류: 객체가 없거나 T가 아님, read의 오류.
//
// 사용 예:
//   auto done = ReadObject<Skeleton>(registry, access, skeleton, [&](const Skeleton& value)
//   noexcept {
//       return CollectCurveInfoNames(value.curves.View(), names);
//   });
template <class T, class Read>
Result<void> ReadObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, Read&& read) noexcept {
    auto borrowed = registry.Resolve<T>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    return value ? read(static_cast<const T&>(*value.Value()))
                 : Result<void>::Failure(value.Error());
}

// object의 값을 쓰기로 빌려 write(T&)를 부른다. 실행 취소 기록은 부르는 쪽이 한다(EditRecorded).
template <class T, class Write>
Result<void> WriteObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle object, Write&& write) noexcept {
    auto borrowed = registry.ResolveForWrite<T>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    return value ? write(*value.Value()) : Result<void>::Failure(value.Error());
}

} // namespace rocks::editor
