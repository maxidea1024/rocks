#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookTargets.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 하드 의존 예산이다(Docs/Design/SparksRelease.ko.md 4.2절). manifest(게시하려는 최종 항목 —
// AssetId 순)의 PrimaryAsset과, 처리기가 예산을 보는 항목(BudgetsHardDependencies — prefab)마다
// 자신과 Hard 의존 폐포의 packageBytes를 합한다(여러 번 닿는 에셋은 한 번, sidecar는 필요할 때
// 읽으므로 뺀다). budgetBytes를 넘으면 오류 HardDependencyBudgetExceeded를 diagnostics에 더하고
// (asset = 그 항목, related = 폐포에서 가장 큰 에셋) 합계·한도·가장 큰 에셋들을 로그로 남긴다.
// processors가 null이면 PrimaryAsset만 본다. 오류: 처리기 조회 오류, 할당 실패.
Result<void> CheckHardDependencyBudget(Allocator& allocator, const CookedManifest& manifest,
                                       uint64 budgetBytes, const CookProcessorTable* processors,
                                       Array<CookDiagnostic>& diagnostics) noexcept;

} // namespace rocks
