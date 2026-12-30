#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <PlatformWindow/Window.h>

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// macOS 파일 대화상자 셋이 함께 쓰는 부분이다(Docs/Design/RocksStrata 23장 STD55·27장 STD97 — UE
// FDesktopPlatformMac의 NSOpenPanel·NSSavePanel).
namespace rocks::desktop_dialogs {

// 메인 스레드에서 function을 돌리고 끝날 때까지 기다린다. Cocoa run loop가 돌지 않으면(창 호스트
// 없는 콘솔 도구·시험 실행기) 부르지 않고 Unsupported와 Warning이다.
//
// platform::RunOnMainThread를 쓰지 않는다: 그것은 GCD 메인 큐의 블록이라, 그 안에서 모달을 돌면
// 대화상자가 닫힐 때까지 메인 큐의 다른 일(대화상자 자신의 것 포함)이 막힌다. 여기서는 run loop
// 블록으로 돌려 메인 큐가 계속 돈다.
Result<void> RunModalOnMainThread(StringView dialog, void (*function)(void*) noexcept,
                                  void* context) noexcept;

// UTF-8을 autorelease NSString으로 바꾼다. 잘못된 UTF-8은 nil이다.
NSString* MakeString(StringView text) noexcept;

// 제목과 처음 폴더를 정한다(메인 스레드). 쓸 수 없는 폴더는 Warning을 남기고 OS 기본을 쓴다.
void PreparePanel(NSSavePanel* panel, StringView title, StringView initialDirectory) noexcept;

// 형식 필터를 붙인다(메인 스레드). 필터가 여럿이면 고르는 목록을 대화상자 아래에 둔다. 돌려준
// 객체는 목록의 처리기이고 대화상자가 닫힐 때까지 살아 있어야 한다(autorelease).
id AttachFilters(NSSavePanel* panel, Span<const FileDialogFilter> filters) noexcept;

// 대화상자를 띄우고 고르면 참이다(메인 스레드). 닫힌 뒤 부모 창이 다시 키 창이 된다.
bool RunPanel(NSSavePanel* panel, const platform::NativeWindowHandle& parent) noexcept;

// 고른 URL의 파일 경로(UTF-8)를 path에 넣는다. 경로가 없는 URL은 IoError다.
Result<void> ReadUrlPath(NSURL* url, String& path) noexcept;

} // namespace rocks::desktop_dialogs
