#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <PlatformWindow/Window.h>

// OS 폴더 고르기 대화상자다(Docs/Design/RocksStrata/27-NotificationsDialogs.ko.md STD97 — UE
// IDesktopPlatform::OpenDirectoryDialog). 에디터 도구 전용이다(게임에는 없다).
namespace rocks::desktop_dialogs {

// 대화상자 인자다. 문자열은 부르는 쪽이 Text를 푼 값이고 부르는 동안 살아 있어야 한다.
struct OpenDirectoryDialogArgs {
    // 부모 창(PlatformWindow NativeHandle — 비면 부모 없음).
    platform::NativeWindowHandle parent{};
    // 제목(비면 OS 기본 "폴더 선택").
    StringView title;
    // 처음 보일 폴더(OS 경로 — 비거나 쓸 수 없으면 OS 기본 폴더, 쓸 수 없으면 Warning).
    StringView initialDirectory;
};

// 폴더 고르기 대화상자를 띄우고 닫힐 때까지 기다린다(자기 메시지 루프). 참이면 directory에 고른
// 폴더의 OS 경로(UTF-8)를 넣고, 거짓이면 취소다(directory는 빔). directory는 먼저 비운다.
// 오류: 이 플랫폼에 대화상자가 없거나 부른 스레드가 이미 다중 스레드 COM이면 Unsupported(Windows —
// Warning), 그 밖의 OS 실패는 Warning과 OutOfMemory·IoError다.
// 스레드: 창을 가진 UI 스레드에서 부른다(SystemModalService task 안 — 23장 STD59).
//
// 사용 예:
//   OpenDirectoryDialogArgs args;
//   args.parent = window.NativeHandle();
//   args.title = "Choose Output Folder";
//   String directory(allocator);
//   auto chosen = ShowOpenDirectoryDialog(allocator, args, directory);
//   if (chosen && chosen.Value()) { /* directory를 쓴다 */ }
ROCKS_DESKTOPDIALOGS_API Result<bool> ShowOpenDirectoryDialog(Allocator& allocator,
                                                              const OpenDirectoryDialogArgs& args,
                                                              String& directory) noexcept;

} // namespace rocks::desktop_dialogs
