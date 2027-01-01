#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>

namespace rocks::net {

// 가리키는 것까지 const를 전하는 포인터다(Docs/Design/GameNetworking 7.35절). UniquePtr와 보통의
// 포인터는 const인 곳에서도 고칠 수 있는 것을 준다. 함께 도는 작업이 const로 받은 것을 통해 모두가
// 쓰는 것을 고치면 컴파일되지 않게 하려고 쓴다.
//
//   NetDeepConst<NetRpcOutbox> rpcs_;                                // 소유한다
//   NetDeepConst<NetStatBlock, NetStatBlock*> stats_;                // 빌린다
//   void Send() noexcept { rpcs_->Drop(...); }                       // 된다
//   void Write() const noexcept { rpcs_->Drop(...); }                // 컴파일되지 않는다
template <typename T, typename Holder = UniquePtr<T>>
class NetDeepConst {
public:
    NetDeepConst() noexcept = default;

    NetDeepConst(Holder holder) noexcept : holder_(Move(holder)) {
    }

    T* Get() noexcept {
        return Address(holder_);
    }

    const T* Get() const noexcept {
        return Address(holder_);
    }

    T& operator*() noexcept {
        return *holder_;
    }

    const T& operator*() const noexcept {
        return *holder_;
    }

    T* operator->() noexcept {
        return &*holder_;
    }

    const T* operator->() const noexcept {
        return &*holder_;
    }

    explicit operator bool() const noexcept {
        return Address(holder_) != nullptr;
    }

private:
    static T* Address(T* pointer) noexcept {
        return pointer;
    }

    static T* Address(const UniquePtr<T>& owned) noexcept {
        return owned.Get();
    }

    Holder holder_{};
};

} // namespace rocks::net
