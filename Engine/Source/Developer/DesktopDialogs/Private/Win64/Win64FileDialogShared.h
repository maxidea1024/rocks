#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <Platform/Win64/WideString.h>

#include "Win64ComApartment.h"
#include "Win64ComRef.h"
#include "Win64WideFileTypes.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ShObjIdl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 공용 파일 대화상자 도우미다(Docs/Design/RocksStrata 23장 STD55·27장 STD97 — 열기·저장·
// 폴더 대화상자가 같은 IFileDialog 준비·COM 짝·경로 변환을 쓴다. UE
// FDesktopPlatformWindows::FileDialogShared).
namespace rocks::desktop_dialogs {

// 사용자가 대화상자를 닫은 결과다.
inline constexpr HRESULT FileDialogCancelled = HRESULT_FROM_WIN32(ERROR_CANCELLED);

// UTF-8을 UTF-16으로 바꾼다(실패는 파일 오류 코드).
Result<void> ToWide(StringView text, platform::windows::WideString& out) noexcept;

// 경로의 / 를 \ 로 바꾸고 절대 경로로 만든다(GetFullPathNameW — 상대 경로는 현재 폴더 기준).
// 실패: 경로를 풀 수 없으면 InvalidArgument·IoError, 할당 실패는 OutOfMemory(path는 그대로).
Result<void> MakeAbsoluteWindowsPath(platform::windows::WideString& path) noexcept;

// 필터를 UTF-16 표로 만든다(FileDialogFilter 규칙 — 잘못되면 InvalidArgument).
Result<void> BuildWideFileTypes(Allocator& allocator, Span<const FileDialogFilter> filters,
                                WideFileTypes& out) noexcept;

// OS 호출 실패를 Warning으로 남기고 오류로 바꾼다(E_OUTOFMEMORY는 OutOfMemory, 그 밖은 IoError).
ErrorCode FileDialogFailure(StringView dialog, const char* call, HRESULT result) noexcept;

// 대화상자 공통 준비다: 지금 옵션에 extraOptions와 파일 시스템 항목만·작업 디렉터리를 바꾸지 않음을
// 더하고, 제목(비면 OS 기본)·형식 표(첫 형식을 고름)·시작 폴더(쓸 수 없으면 Warning 뒤 OS 기본)를
// 준다. 오류는 FileDialogFailure의 것이다.
Result<void> PrepareFileDialog(IFileDialog& dialog, FILEOPENDIALOGOPTIONS extraOptions,
                               StringView title, const WideFileTypes& types,
                               StringView initialDirectory, StringView dialogName) noexcept;

// 셸 항목의 파일 시스템 경로를 UTF-8로 out에 넣는다. 오류는 FileDialogFailure·할당 오류다.
Result<void> ReadShellItemPath(IShellItem& item, String& out, StringView dialog) noexcept;

} // namespace rocks::desktop_dialogs
