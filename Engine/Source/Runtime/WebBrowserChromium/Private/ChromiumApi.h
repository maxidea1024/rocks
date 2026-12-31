#pragma once

// CEF C API 헤더를 들이는 한 자리다. 플랫폼 폴더의 ChromiumPlatformApi.h가 OS 헤더를 감싸는 규칙에
// 맞춰 CEF 헤더를 들인다. C++ 래퍼(libcef_dll)는 예외·STL을 쓰므로 쓰지 않는다.
#include "ChromiumPlatformApi.h"

#include <Base/Types.h>
#include <Core/Move.h>

namespace rocks::web {

// libcef에서 찾은 함수다(ChromiumLibrary가 채운다). 이름은 CEF export 이름에서 cef_를 뗀 것이다.
struct ChromiumFunctions {
    decltype(&cef_api_hash) apiHash = nullptr;
    decltype(&cef_initialize) initialize = nullptr;
    decltype(&cef_shutdown) shutdown = nullptr;
    decltype(&cef_do_message_loop_work) doMessageLoopWork = nullptr;
    decltype(&cef_browser_host_create_browser_sync) createBrowserSync = nullptr;
    decltype(&cef_parse_url) parseUrl = nullptr;
    decltype(&cef_string_utf8_to_utf16) utf8ToUtf16 = nullptr;
    decltype(&cef_string_utf16_to_utf8) utf16ToUtf8 = nullptr;
    decltype(&cef_string_utf16_clear) utf16Clear = nullptr;
    decltype(&cef_string_utf8_clear) utf8Clear = nullptr;
    decltype(&cef_string_utf16_set) utf16Set = nullptr;
    decltype(&cef_string_userfree_utf16_free) userFree = nullptr;
};

// CEF 객체 하나의 참조다. CEF가 돌려주거나 콜백 인자로 준 포인터는 참조 하나를 우리에게 넘긴 것이라
// 그대로 받아 소멸 때 놓는다(CEF C API 소유 규칙).
//
// 사용 예:
//   const ChromiumRef<cef_frame_t> frame(browser->get_main_frame(browser));
//   if (frame) { frame->load_url(frame.Get(), &url); }
template <class T>
class ChromiumRef {
public:
    ChromiumRef() noexcept = default;

    explicit ChromiumRef(T* object) noexcept : object_(object) {
    }

    ~ChromiumRef() noexcept {
        Reset();
    }

    ChromiumRef(const ChromiumRef&) = delete;
    ChromiumRef& operator=(const ChromiumRef&) = delete;

    ChromiumRef(ChromiumRef&& other) noexcept : object_(other.object_) {
        other.object_ = nullptr;
    }

    ChromiumRef& operator=(ChromiumRef&& other) noexcept {
        if (this != &other) {
            Reset();
            object_ = other.object_;
            other.object_ = nullptr;
        }

        return *this;
    }

    void Reset() noexcept {
        if (object_ != nullptr) {
            (void)object_->base.release(&object_->base);
            object_ = nullptr;
        }
    }

    T* Get() const noexcept {
        return object_;
    }

    T* operator->() const noexcept {
        return object_;
    }

    explicit operator bool() const noexcept {
        return object_ != nullptr;
    }

private:
    T* object_ = nullptr;
};

} // namespace rocks::web
