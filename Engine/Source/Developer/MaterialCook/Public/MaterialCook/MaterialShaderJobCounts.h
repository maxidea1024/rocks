#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

// 머티리얼 하나의 셰이더 job 수다(Docs/Design/MaterialSystem 12.8절 MS3e, 8.2절 축). 묶음 원천
// Collect가 (형식, 셰이더 집합)마다 EnumerateMaterialShaderCombinations로 센 조합을 모은다 — 셰이더
// 라이브러리 단계와 같은 열거라 job 수가 같다.
//
// 사용 예(MaterialShaderBundles::Bind의 jobs 배열을 읽는다):
//   for (const MaterialShaderJobCounts& counts : jobs) { total += counts.jobs; }
namespace rocks {

struct MaterialShaderJobCounts {
    AssetId asset{};
    // 묶음을 넘긴 프로필 형식 수다.
    uint32 formats = 0;
    // 넘긴 항목의 서로 다른 품질 수다(품질을 읽지 않은 번역은 None 하나).
    uint32 qualities = 0;
    // 서로 다른 셰이더 집합 수다(형식·품질이 집합을 공유하면 하나).
    uint32 shaderSets = 0;
    // 조합의 서로 다른 pass 셰이더 타입 수다.
    uint32 shaderTypes = 0;
    // 조합의 서로 다른 (셰이더 타입, 퍼뮤테이션 ID) 수다.
    uint32 permutations = 0;
    // 조합의 서로 다른 정점 입력 타입 수다(정점 입력 없음은 세지 않는다).
    uint32 vertexInputs = 0;
    // job 수(조합 수 합 — 조합 하나가 셰이더 타입 하나 = 단계 하나)다.
    uint64 jobs = 0;
};

} // namespace rocks
