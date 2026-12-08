#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <PlatformWindow/Window.h>

// OS 파일 열기 대화상자다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 — UE
// IDesktopPlatform::OpenFileDialog). 에디터 도구 전용이다(게임에는 없다).
namespace rocks::desktop_dialogs {

// 대화상자 인자다. 문자열은 부르는 쪽이 Text를 푼 값이고 부르는 동안 살아 있어야 한다.
struct OpenFileDialogArgs {
    // 부모 창(PlatformWindow NativeHandle — 비면 부모 없음). 대화상자가 떠 있는 동안 부모는 입력을
    // 받지 않는다.
    platform::NativeWindowHandle parent{};
    // 제목(비면 OS 기본 "열기").
    StringView title;
    // 처음 보일 폴더(OS 경로 — 비거나 쓸 수 없으면 OS 기본 폴더, 쓸 수 없으면 Warning).
    StringView initialDirectory;
    // 형식 필터(보이는 순서 — 첫 필터가 처음 골라진다). 비면 모든 파일이다.
    Span<const FileDialogFilter> filters;
    // 여러 파일 고르기다.
    bool multiple = false;
};

// 파일 열기 대화상자를 띄우고 닫힐 때까지 기다린다(대화상자가 자기 메시지 루프를 돈다 — 그동안
// 부른 스레드의 프레임은 돌지 않는다). 참이면 paths에 고른 파일의 OS 경로(UTF-8, OS가 준 형태)를
// 넣고, 거짓이면 취소다(paths는 빔). paths는 먼저 비운다.
// 오류: 잘못된 필터(FileDialogFilter 규칙)는 InvalidArgument(대화상자를 열지 않는다), 이
// 플랫폼에 대화상자가 없거나 부른 스레드가 이미 다중 스레드 COM이면 Unsupported(Windows — Warning),
// 그 밖의 OS 실패는 Warning과 OutOfMemory·IoError다.
// 스레드: 창을 가진 UI 스레드에서 부른다(Windows는 부르는 동안 단일 스레드 COM을 짝 맞춰 연다).
//
// 사용 예:
//   const StringView textures[] = {"png", "tga"};
//   const FileDialogFilter filters[] = {{"Texture", textures}};
//   OpenFileDialogArgs args;
//   args.parent = window.NativeHandle();
//   args.title = "Import";
//   args.filters = filters;
//   args.multiple = true;
//   Array<String> files(allocator);
//   auto chosen = ShowOpenFileDialog(allocator, args, files);
//   if (chosen && chosen.Value()) { /* files를 임포트한다 */ }
ROCKS_DESKTOPDIALOGS_API Result<bool> ShowOpenFileDialog(Allocator& allocator,
                                                         const OpenFileDialogArgs& args,
                                                         Array<String>& paths) noexcept;

} // namespace rocks::desktop_dialogs
