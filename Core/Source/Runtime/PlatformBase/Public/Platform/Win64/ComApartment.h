#pragma once

#include <Base/Compiler.h>

// Windows 전용이다. 다른 플랫폼에서 단독 include하면 아무 선언도 만들지 않는다(공개 헤더 단독
// 컴파일 검사가 모든 플랫폼에서 이 헤더를 컴파일한다).
#if ROCKS_PLATFORM_WINDOWS

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// 호출 하나 동안의 COM 초기화다(UE FCoInitializeScope 대응 — Docs/Design/ScriptRuntime/
// 36-EI6f4.ko.md 32.125절 d2-D4). 단일 스레드 apartment로 열고, 성공했으면 끝에 짝 맞춰
// CoUninitialize한다(S_FALSE — 이미 열린 STA — 도 짝이다). 파일 대화상자(DesktopDialogs)와 Visual
// Studio 부르기(SourceCodeAccess)가 함께 쓴다. 쓰는 모듈은 ole32를 링크한다.
//
// 사용 예:
//   const platform::windows::ComApartment apartment;
//   if (!apartment.CanCall()) { return Failure(...); }
//   ... CoCreateInstance·GetRunningObjectTable ...
namespace rocks::platform::windows {

class ComApartment {
public:
    ComApartment() noexcept
        : status_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {
    }

    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

    ~ComApartment() noexcept {
        if (SUCCEEDED(status_)) {
            CoUninitialize();
        }
    }

    // CoInitializeEx의 결과 그대로다. 이 스레드가 이미 다중 스레드 apartment면
    // RPC_E_CHANGED_MODE다(그때는 짝 맞출 것이 없다).
    HRESULT Status() const noexcept {
        return status_;
    }

    // 이 스레드에서 COM을 부를 수 있는가다(새로 열었거나 이미 열린 STA, 또는 이미 MTA). STA가
    // 꼭 필요한 호출(셸 대화상자)은 Status()로 RPC_E_CHANGED_MODE를 따로 거른다.
    bool CanCall() const noexcept {
        return SUCCEEDED(status_) || status_ == RPC_E_CHANGED_MODE;
    }

private:
    HRESULT status_;
};

} // namespace rocks::platform::windows

#endif
