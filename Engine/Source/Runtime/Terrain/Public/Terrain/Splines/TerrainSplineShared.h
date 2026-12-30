#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 배열이 든 spline 값을 여러 사본이 나눠 쥐는, 바꾸지 않는 값이다(Docs/Design/Terrain 8.13.2절).
// TerrainSplineNetwork는 조작마다 통째로 여러 번 복사하므로 사본이 할당하지 않게 한다. 같은지는
// 내용으로 본다. 비어 있으면 T::Default()의 값이다.
//
// T에는 이동 생성, static const T& Default() noexcept와 bool IsSame(const T&) const noexcept가
// 있다.
//
// 사용 예:
//   TerrainSplinePointMesh mesh;
//   (void)mesh.mesh.TryAssign(crossing, StringView());
//   auto shared = TerrainSplineShared<TerrainSplinePointMesh>::Make(Move(mesh));
//   values.mesh = shared.Value();
//   values.mesh->mesh.IsNull();
//
// 스레드: 값은 바뀌지 않으므로 사본을 다른 스레드에서 읽어도 된다.
template <class T>
class TerrainSplineShared {
public:
    TerrainSplineShared() noexcept = default;

    // value를 쥔다. 기본값과 같으면 할당하지 않고 비운다. 오류: 할당 실패.
    static Result<TerrainSplineShared> Make(T&& value) noexcept {
        TerrainSplineShared shared;
        if (value.IsSame(T::Default())) {
            return Result<TerrainSplineShared>::Success(Move(shared));
        }

        auto made = SharedPtr<T>::TryMake(TerrainAllocator(), Move(value));
        if (!made) {
            return Result<TerrainSplineShared>::Failure(made.Error());
        }

        shared.value_ = Move(made.Value());
        return Result<TerrainSplineShared>::Success(Move(shared));
    }

    const T& Get() const noexcept {
        return value_.Get() == nullptr ? T::Default() : *value_.Get();
    }

    const T* operator->() const noexcept {
        return &Get();
    }

    const T& operator*() const noexcept {
        return Get();
    }

    friend bool operator==(const TerrainSplineShared& left,
                           const TerrainSplineShared& right) noexcept {
        return left.value_.Get() == right.value_.Get() || left.Get().IsSame(right.Get());
    }

private:
    SharedPtr<const T> value_;
};

} // namespace rocks
