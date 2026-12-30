#pragma once

#include "ChromiumApi.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Input/InputTypes.h>

// 플랫폼마다 다른 부분이다. Private/Win64와 Private/Mac이 구현한다.
namespace rocks::web {

// 실행 파일 폴더 아래 CEF 파일을 두는 폴더 이름이다(ThirdParty Cef의 redist 배치와 같다).
inline constexpr StringView ChromiumDirectoryName = "Cef";

// ChromiumDirectoryName 폴더 기준 경로다(구분자는 OS 표기).
struct ChromiumLayout {
    // libcef 공유 라이브러리다.
    StringView library;
    // 페이지·GPU 프로세스로 띄우는 도우미 실행 파일이다.
    StringView helper;
    // macOS 프레임워크 폴더다. 다른 플랫폼은 비어 있다.
    StringView framework;
    // *.pak·icudtl.dat가 있는 폴더다. 비어 있으면 ChromiumDirectoryName 폴더다.
    StringView resources;
    // 언어 pak 폴더다. 비어 있으면 CEF 기본 자리다.
    StringView locales;
};

const ChromiumLayout& PlatformChromiumLayout() noexcept;

// cef_initialize에 넘길 프로세스 인자다. 호스트의 명령줄은 Chromium에 넘기지 않는다.
cef_main_args_t PlatformMainArgs() noexcept;

// cef_initialize 전에 한 번 부른다(CEF 스레드). macOS는 NSApplication이 CEF가 묻는 규약에 답하게
// 한다.
void PlatformPrepareProcess() noexcept;

// cef_initialize 전에 브라우저 프로세스 명령줄에 더할 스위치다.
Span<const StringView> PlatformSwitches() noexcept;

// CEF를 부르는 스레드에서 function(context)을 돌리고 끝날 때까지 기다린다. Windows는 부른 스레드
// 그대로다. macOS의 CEF는 메인 스레드에서만 돌므로, 게임 스레드에서 부르면 메인 스레드로 넘긴다.
void RunOnChromiumThread(void (*function)(void* context) noexcept, void* context) noexcept;

// 키의 OS 키 코드다(cef_key_event_t.native_key_code). 모르면 0이다.
int32 PlatformNativeKeyCode(input::Key key, int32 windowsKeyCode) noexcept;

// 키 누름·뗌 이벤트에 넣을 글자다. 0이면 넣지 않는다. macOS의 CEF는 이 값으로 NSEvent를 만들므로,
// 비면 Backspace와 화살표 같은 키를 페이지가 알아보지 못한다. 글자 입력은 이것과 따로 보낸다.
char16_t PlatformKeyCharacter(input::Key key, int32 windowsKeyCode, bool shift) noexcept;

// 잘라내기·붙이기 같은 편집 단축키를 페이지가 스스로 처리하지 않아 우리가 명령으로 불러야 하는
// 플랫폼인가다(macOS — 보통은 앱 메뉴가 부른다).
bool PlatformNeedsEditCommands() noexcept;

// CEF 스레드에서 도는 일을 람다로 쓰게 하는 편의 함수다.
template <class Work>
void OnChromiumThread(Work&& work) noexcept {
    RunOnChromiumThread([](void* context) noexcept { (*static_cast<Work*>(context))(); }, &work);
}

} // namespace rocks::web
