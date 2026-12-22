#pragma once

#include <Core/Containers/Array.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/BakeExtractStatus.h>
#include <Ignis/BakeSurfaceStats.h>
#include <Ignis/BakeTargetLevel.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks {

// 굽기 장면 추출 결과다(Docs/Design/Ignis 14.8.4절). 배열은 모듈 기본 allocator를 쓴다.
// - scene: 굽기 입력이다(정렬·번호 규칙은 14.8.3절 — WriteBakeScene이 그대로 받는다).
// - diagnostics: (code, objectKey, detail) 순이다(object가 없는 진단이 앞).
// - instanceLevels·lightLevels·volumeLevels: scene의 인스턴스·광원·볼륨(중요도 다음 밀도)과 같은
//   순서·같은 길이의 대상 Level이다. BakeScene에는 넣지 않는다(worker가 쓰지 않는다).
// - surfaceStats: 머티리얼 표면을 몇 개 평가하고 몇 개를 캐시에서 읽었는지다.
//
// 예:
//   BakeExtractResult result;
//   if (auto extracted = ExtractBakeScene(world, options, result); !extracted) { ... }
//   if (result.status == BakeExtractStatus::Ok) { (void)WriteBakeScene(result.scene, bytes); }
struct ROCKS_IGNIS_API BakeExtractResult {
    BakeExtractResult() noexcept;
    BakeExtractResult(BakeExtractResult&&) noexcept = default;
    BakeExtractResult& operator=(BakeExtractResult&&) noexcept = default;

    BakeExtractStatus status = BakeExtractStatus::Ok;
    BakeScene scene;
    Array<BakeDiagnostic> diagnostics;
    Array<BakeTargetLevel> instanceLevels;
    Array<BakeTargetLevel> lightLevels;
    Array<BakeTargetLevel> volumeLevels;
    BakeSurfaceStats surfaceStats;
};

} // namespace rocks
