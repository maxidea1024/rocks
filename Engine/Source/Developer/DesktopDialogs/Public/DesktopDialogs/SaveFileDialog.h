#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <PlatformWindow/Window.h>

// OS 파일 저장 대화상자다(Docs/Design/RocksStrata/27-NotificationsDialogs.ko.md STD97 — UE
// IDesktopPlatform::SaveFileDialog). 에디터 도구 전용이다(게임에는 없다).
namespace rocks::desktop_dialogs {

// 대화상자 인자다. 문자열은 부르는 쪽이 Text를 푼 값이고 부르는 동안 살아 있어야 한다.
struct SaveFileDialogArgs {
    // 부모 창(PlatformWindow NativeHandle — 비면 부모 없음). 대화상자가 떠 있는 동안 부모는 입력을
    // 받지 않는다.
    platform::NativeWindowHandle parent{};
    // 제목(비면 OS 기본 "다른 이름으로 저장").
    StringView title;
    // 처음 보일 폴더(OS 경로 — 비거나 쓸 수 없으면 OS 기본 폴더, 쓸 수 없으면 Warning).
    StringView initialDirectory;
    // 처음 채울 파일 이름(폴더 없이 — `/`·`\`가 들면 InvalidArgument). 비면 빈 칸이다.
    StringView defaultFileName;
    // 형식 필터(보이는 순서 — 첫 필터가 처음 골라진다). 비면 모든 파일이다. 사용자가 확장자 없이
    // 이름을 쓰면 고른 필터의 첫 확장자를 붙인다(OS 기본 확장자).
    Span<const FileDialogFilter> filters;
};

// 파일 저장 대화상자를 띄우고 닫힐 때까지 기다린다(대화상자가 자기 메시지 루프를 돈다 — 그동안
// 부른 스레드의 프레임은 돌지 않는다). 있는 파일을 고르면 OS 대화상자가 덮어쓸지 묻는다. 참이면
// path에 고른 파일의 OS 경로(UTF-8)를 넣고, 거짓이면 취소다(path는 빔). path는 먼저 비운다.
// 오류: 잘못된 필터(FileDialogFilter 규칙)·폴더가 든 기본 파일 이름은 InvalidArgument(대화상자를
// 열지 않는다), 이 플랫폼에 대화상자가 없거나 부른 스레드가 이미 다중 스레드 COM이면
// Unsupported(Windows — Warning), 그 밖의 OS 실패는 Warning과 OutOfMemory·IoError다.
// 스레드: 창을 가진 UI 스레드에서 부른다(SystemModalService task 안 — 23장 STD59).
//
// 사용 예:
//   const StringView levels[] = {"rlevel"};
//   const FileDialogFilter filters[] = {{"Level", levels}};
//   SaveFileDialogArgs args;
//   args.parent = window.NativeHandle();
//   args.title = "Export Level";
//   args.defaultFileName = "Untitled.rlevel";
//   args.filters = filters;
//   String path(allocator);
//   auto chosen = ShowSaveFileDialog(allocator, args, path);
//   if (chosen && chosen.Value()) { /* path에 쓴다 */ }
ROCKS_DESKTOPDIALOGS_API Result<bool>
ShowSaveFileDialog(Allocator& allocator, const SaveFileDialogArgs& args, String& path) noexcept;

} // namespace rocks::desktop_dialogs
