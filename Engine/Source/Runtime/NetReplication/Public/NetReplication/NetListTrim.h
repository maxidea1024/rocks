#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>

namespace rocks::net {

// 패스마다 비우고 다시 채우는 목록이 한 번 몰렸을 때의 크기를 끝까지 쥐지 않게 한다
// (Docs/Design/GameNetworking 7.34절). Window패스 동안 용량의 8분의 1도 쓰지 않았으면 가장 많이 쓴
// 것의 두 배로 줄인다. 쓰는 양이 고르면 할당하지 않는다. 용량이 LeastItems 이하면 두고 본다.
//
// 사용 예:
//   Array<MovedActor> moved_;
//   NetListTrim trim_;
//   const usize used = moved_.Size();
//   moved_.Clear();
//   trim_.EndPass(used, moved_); // 패스마다 한 번
class NetListTrim {
public:
    static constexpr uint32 Window = 64;
    static constexpr usize LeastItems = 4096;

    // 이 패스에 쓴 칸은 많아야 used다. lists는 비어 있어야 한다. 새로 잡을 메모리가 없으면 그대로
    // 두고 다음 Window에 다시 본다.
    template <class... Lists>
    void EndPass(usize used, Lists&... lists) noexcept {
        most_ = math::Max(most_, used);
        if (++passes_ < Window) {
            return;
        }

        (Trim(lists), ...);
        passes_ = 0;
        most_ = 0;
    }

private:
    template <typename T>
    void Trim(Array<T>& list) const noexcept {
        if (list.Capacity() <= LeastItems || most_ >= list.Capacity() / 8) {
            return;
        }

        Array<T> smaller(list.GetAllocator());
        if (smaller.TryReserve(most_ * 2)) {
            list = Move(smaller);
        }
    }

    uint32 passes_ = 0;
    usize most_ = 0;
};

} // namespace rocks::net
