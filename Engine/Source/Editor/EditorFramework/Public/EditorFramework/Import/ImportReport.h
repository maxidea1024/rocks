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

struct MissingImporter;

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

// 다시 가져올 임포터가 없는 까닭의 글이다(Docs/Design/BuildTargets 3.15절 BD69). 실패 목록과 에셋
// 창의 까닭 자리에 넣는 문장 조각이다. 전제: missing.isMissing.
//
// 사용 예:
//   if (report.missingImporter.isMissing) {
//       const Text reason = MissingImporterReasonText(report.missingImporter);
//   }
ROCKS_EDITORFRAMEWORK_API Text MissingImporterReasonText(const MissingImporter& missing) noexcept;

// asset(논리 경로)의 임포터가 없는 까닭을 Warning으로 남긴다. 전제: missing.isMissing.
ROCKS_EDITORFRAMEWORK_API void LogMissingImporter(StringView asset,
                                                  const MissingImporter& missing) noexcept;

// importer(기록된 임포터 이름)가 고른 파일 하나를 새 원본으로 받지 못하는 까닭의 글이다
// (EditorAssetSession::CanPickSource가 거짓).
ROCKS_EDITORFRAMEWORK_API Text ImportSourceNotPickableReasonText(StringView importer) noexcept;

// 끌기나 열린 편집 때문에 시작하지 못한 까닭의 글이다.
ROCKS_EDITORFRAMEWORK_API Text ImportEditOpenReasonText() noexcept;

// 성공 알림의 아랫글이다: "{수} warning(s). See the log."(warnings는 1 이상).
ROCKS_EDITORFRAMEWORK_API Text ImportWarningsText(usize warnings) noexcept;

// source를 임포트하며 나온 경고를 한 줄씩 로그로 남기고, 사용자에게 셀 만한 경고 수를 돌려준다.
// 원본 루트 밖 원본(AbsoluteSourcePath)은 흔한 경우라 Info로 남기고 세지 않는다.
ROCKS_EDITORFRAMEWORK_API usize LogImportWarnings(StringView source,
                                                  Span<const EditorWarning> warnings) noexcept;

} // namespace rocks::editor
