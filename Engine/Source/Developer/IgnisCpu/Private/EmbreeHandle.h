#pragma once

#include <embree4/rtcore.h>

namespace rocks::ignis {

// Embree 객체 하나의 소유권이다. 이동만 한다.
//
// 예:
//   EmbreeScene scene(rtcNewScene(device));
//   if (scene.Get() == nullptr) { return TakeEmbreeError(device); }
template <class Handle, void (*ReleaseHandle)(Handle)>
class EmbreeHandle {
public:
    EmbreeHandle() noexcept = default;

    explicit EmbreeHandle(Handle handle) noexcept : handle_(handle) {
    }

    ~EmbreeHandle() {
        Reset();
    }

    EmbreeHandle(const EmbreeHandle&) = delete;
    EmbreeHandle& operator=(const EmbreeHandle&) = delete;

    EmbreeHandle(EmbreeHandle&& other) noexcept : handle_(other.Detach()) {
    }

    EmbreeHandle& operator=(EmbreeHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.Detach();
        }

        return *this;
    }

    Handle Get() const noexcept {
        return handle_;
    }

    // 소유권을 부른 쪽에 넘긴다.
    Handle Detach() noexcept {
        const Handle handle = handle_;
        handle_ = nullptr;
        return handle;
    }

    void Reset() noexcept {
        if (handle_ != nullptr) {
            ReleaseHandle(handle_);
            handle_ = nullptr;
        }
    }

private:
    Handle handle_ = nullptr;
};

using EmbreeDevice = EmbreeHandle<RTCDevice, &rtcReleaseDevice>;
using EmbreeScene = EmbreeHandle<RTCScene, &rtcReleaseScene>;
using EmbreeGeometry = EmbreeHandle<RTCGeometry, &rtcReleaseGeometry>;

} // namespace rocks::ignis
