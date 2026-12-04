#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Object/AssetId.h>
#include <Core/Containers/Span.h>
#include <World/LevelSaveChecks.h>

// 레벨 저장 검증 진단을 에셋 진단으로 옮긴다(Docs/Design/LevelPackage/06-World.ko.md 6.4절 —
// World는 AssetRuntime에 의존하지 않으므로 LevelAssets가 같은 이름 값으로 옮긴다). 편집기
// 저장·쿠킹·쿠킹 본문 로드가 쓴다.
//
// 사용 예(편집기 저장):
//   Array<LevelDiagnostic> found(allocator);
//   if (auto checked = ValidateLevelForSave(..., LevelCheckPoint::EditorSave, found); !checked) {
//       LogLevelDiagnostics(asset, LevelCheckPoint::EditorSave, found.View());
//       failure.code = LevelDiagnosticAssetCode(found[0].code);
//   }
namespace rocks {

// code와 같은 이름의 AssetDiagnosticCode다(모르는 값은 None).
ROCKS_LEVELASSETS_API AssetDiagnosticCode
LevelDiagnosticAssetCode(LevelDiagnosticCode code) noexcept;

// 위반마다 Error 로그 한 줄(레벨 id·지점·코드 이름·객체 slot·필드 경로)을 남긴다.
ROCKS_LEVELASSETS_API void LogLevelDiagnostics(AssetId level, LevelCheckPoint point,
                                               Span<const LevelDiagnostic> found) noexcept;

} // namespace rocks
