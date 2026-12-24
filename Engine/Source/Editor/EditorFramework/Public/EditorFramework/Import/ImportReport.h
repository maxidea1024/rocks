#pragma once

#include <Core/Result.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

enum class AssetDiagnosticCode : uint16;
struct EditorWarning;

} // namespace rocks

namespace rocks::editor {

// 임포트·재임포트 결과를 사용자에게 알리는 글과 로그다(Docs/Design/RocksStrata 23장 STD56,
// Docs/Design/MeshEditor 10.13절 5·6). Asset Browser와 에셋 창이 함께 쓴다.

// 다른 프로세스(쿠킹·명령 도구)가 프로젝트를 잠가 쓰지 못한 까닭의 글이다.
ROCKS_EDITORFRAMEWORK_API Text ImportLockedReasonText() noexcept;

// 그 밖의 실패 까닭의 글이다: "{오류}" 또는 "{오류}: {진단}"(진단이 None이면 오류만).
//
// 사용 예:
//   const Text reason = ImportFailureReasonText(done.Error(), report.diagnostic.code);
ROCKS_EDITORFRAMEWORK_API Text ImportFailureReasonText(ErrorCode error,
                                                       AssetDiagnosticCode diagnostic) noexcept;

// 끌기나 열린 편집 때문에 시작하지 못한 까닭의 글이다.
ROCKS_EDITORFRAMEWORK_API Text ImportEditOpenReasonText() noexcept;

// 성공 알림의 아랫글이다: "{수} warning(s). See the log."(warnings는 1 이상).
ROCKS_EDITORFRAMEWORK_API Text ImportWarningsText(usize warnings) noexcept;

// source를 임포트하며 나온 경고를 한 줄씩 로그로 남기고, 사용자에게 셀 만한 경고 수를 돌려준다.
// 원본 루트 밖 원본(AbsoluteSourcePath)은 흔한 경우라 Info로 남기고 세지 않는다.
ROCKS_EDITORFRAMEWORK_API usize LogImportWarnings(StringView source,
                                                  Span<const EditorWarning> warnings) noexcept;

} // namespace rocks::editor
