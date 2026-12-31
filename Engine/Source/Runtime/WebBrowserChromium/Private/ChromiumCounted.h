#pragma once

#include "ChromiumApi.h"

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>

namespace rocks::web {

// CEF가 참조를 세는 우리 객체의 공통 부분이다. 처음 참조 하나로 태어나고 마지막 참조가 풀리면
// 할당자에 돌아간다. CEF는 어느 스레드에서든 참조를 바꾼다.
class ChromiumCounted {
public:
    ChromiumCounted(const ChromiumCounted&) = delete;
    ChromiumCounted& operator=(const ChromiumCounted&) = delete;

    void AddReference() noexcept {
        (void)references_.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    }

    bool ReleaseReference() noexcept {
        if (references_.FetchSub<platform::MemoryOrder::AcquireRelease>(1) != 1) {
            return false;
        }

        Destroy();
        return true;
    }

    uint32 References() const noexcept {
        return references_.Load<platform::MemoryOrder::Acquire>();
    }

protected:
    ChromiumCounted() noexcept = default;
    virtual ~ChromiumCounted() noexcept = default;

    virtual void Destroy() noexcept = 0;

private:
    platform::Atomic<uint32> references_{1};
};

// 참조 하나를 가진 객체를 만든다. T::Destroy가 같은 할당자에 돌려준다.
template <class T, class... Args>
Result<T*> MakeCounted(Allocator& allocator, Args&&... args) noexcept {
    auto memory = allocator.Allocate(sizeof(T), alignof(T));
    if (!memory) {
        return Result<T*>::Failure(memory.Error());
    }

    return Result<T*>::Success(::new (memory.Value()) T(Forward<Args>(args)...));
}

// CEF에 넘기는 C 구조체 하나와 그 주인이다. 구조체가 첫 칸이라 CEF가 돌려주는 self가 곧 이
// 객체다(표준 배치). 여러 처리기가 주인 하나의 참조 수를 함께 쓴다.
//
// 사용 예:
//   ChromiumHandler<cef_load_handler_t> load_;            // 주인의 멤버
//   load_.Bind(*this);
//   load_.api.on_load_end = &OnLoadEnd;                   // OnLoadEnd에서
//   Owner<ChromiumClient>(self)
template <class Interface>
struct ChromiumHandler {
    Interface api{};
    ChromiumCounted* owner = nullptr;

    void Bind(ChromiumCounted& target) noexcept {
        owner = &target;
        api.base.size = sizeof(Interface);
        api.base.add_ref = [](cef_base_ref_counted_t* self) { From(self).AddReference(); };
        api.base.release = [](cef_base_ref_counted_t* self) -> int {
            return From(self).ReleaseReference() ? 1 : 0;
        };
        api.base.has_one_ref = [](cef_base_ref_counted_t* self) -> int {
            return From(self).References() == 1 ? 1 : 0;
        };
        api.base.has_at_least_one_ref = [](cef_base_ref_counted_t* self) -> int {
            return From(self).References() != 0 ? 1 : 0;
        };
    }

    // 참조 하나를 더해 CEF에 넘길 포인터다.
    Interface* Share() noexcept {
        owner->AddReference();
        return &api;
    }

private:
    static ChromiumCounted& From(cef_base_ref_counted_t* self) noexcept {
        return *reinterpret_cast<ChromiumHandler*>(self)->owner;
    }
};

// 콜백의 self에서 주인을 찾는다. Target은 그 처리기를 Bind한 형이다.
template <class Target, class Interface>
Target& Owner(Interface* self) noexcept {
    return *static_cast<Target*>(reinterpret_cast<ChromiumHandler<Interface>*>(self)->owner);
}

} // namespace rocks::web
