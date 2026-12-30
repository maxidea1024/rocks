#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/Win64/ComApartment.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ShObjIdl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 파일 대화상자의 COM 초기화다(Docs/Design/RocksStrata 27장 STD97).
namespace rocks::desktop_dialogs {

// 이 호출의 COM 초기화다(PlatformBase platform::windows::ComApartment를 감싸 대화상자 로그를
// 더한다 — 성공했으면 끝에 짝 맞춰 CoUninitialize, S_FALSE도 짝이다).
class ComApartment {
public:
    ComApartment() noexcept = default;
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

    // 대화상자를 열 수 있는지다. 이미 다중 스레드 COM이면 Warning과 Unsupported, 그 밖의 실패는
    // Warning과 IoError·OutOfMemory다. dialog는 로그에 쓸 대화상자 이름("open file" 등)이다.
    Result<void> Check(StringView dialog) const noexcept;

private:
    platform::windows::ComApartment apartment_;
};

} // namespace rocks::desktop_dialogs
