#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>

// 대화상자 인자 검사다(플랫폼마다 같은 계약 — 잘못된 인자는 대화상자를 열기 전에 InvalidArgument,
// Docs/Design/RocksStrata 23장 STD55·27장 STD97).
namespace rocks::desktop_dialogs {

// 필터마다 레이블을 만들어 본다(FileDialogFilter 규칙 — InvalidArgument·OutOfMemory).
Result<void> CheckFileDialogFilters(Allocator& allocator,
                                    Span<const FileDialogFilter> filters) noexcept;

// 저장 대화상자 기본 파일 이름이 폴더 없는 이름인지 본다(`/`·`\`가 들면 InvalidArgument — 빈
// 이름은 된다).
Result<void> CheckFileDialogFileName(StringView name) noexcept;

} // namespace rocks::desktop_dialogs
