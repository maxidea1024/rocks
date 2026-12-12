#pragma once

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ShObjIdl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 파일 대화상자의 COM 참조다(Docs/Design/RocksStrata 27장 STD97).
namespace rocks::desktop_dialogs {

// COM 인터페이스 하나를 쥐고 끝에 Release한다.
template <class T>
class ComRef {
public:
    ComRef() noexcept = default;
    ComRef(const ComRef&) = delete;
    ComRef& operator=(const ComRef&) = delete;

    ~ComRef() noexcept {
        if (pointer_ != nullptr) {
            pointer_->Release();
        }
    }

    T** Out() noexcept {
        return &pointer_;
    }

    T* Get() const noexcept {
        return pointer_;
    }

    T* operator->() const noexcept {
        return pointer_;
    }

private:
    T* pointer_ = nullptr;
};

} // namespace rocks::desktop_dialogs
