#pragma once

#include "BakeHlodRoots.h"
#include "BakeMaterialEvaluatorOptions.h"

#include <Core/Result.h>

namespace rocks::material {

class IrModule;
struct MaterialTraitsDesc;

} // namespace rocks::material

// 머티리얼 하나를 HLOD 용도로 평가하는 데 드는 읽기 전용 자료다(Docs/Design/Ignis 14.9.12절).
// 평가 작업들이 하나를 나눠 쓴다.
namespace rocks::bake_material {

class BakeContextTable;
struct BakeMaterialScan;
struct BakeSupplyInstance;

// 사용 예:
//   BakeHlodProgram program;
//   program.module = &translation.module;
//   program.table = &table;                       // BuildHlod로 채운 규칙
//   program.scan = &translation.scan;
//   if (auto linked = LinkBakeHlodProgram(program, traits); !linked) { ... }
//   if (program.CanShare(first, second)) { /* atlas 자리 하나를 나눠 쓴다 */ }
struct BakeHlodProgram {
    const material::IrModule* module = nullptr;
    const BakeContextTable* table = nullptr;
    const BakeMaterialScan* scan = nullptr;

    // LinkBakeHlodProgram이 채운다.
    BakeHlodRoots roots;
    BakeMaterialEvaluatorOptions options;
    // opacity mask가 이 값보다 작으면 뚫린 점이다.
    float opacityClip = 0.0f;
    bool isTwoSided = false;
    // shading model 결과가 없을 때 쓴다: 모든 점이 Unlit인가다.
    bool isUnlit = false;

    // 같은 메시, 정점 색, 머티리얼을 쓰는 두 인스턴스의 평가 결과가 같은지다. 그 셋이 같은지는
    // 부르는 쪽이 본다.
    ROCKS_IGNIS_API bool CanShare(const BakeSupplyInstance& a,
                                  const BakeSupplyInstance& b) const noexcept;
};

// program.module에서 뿌리를 찾고 traits(그 번역의 유효 traits)의 값을 옮긴다. 오류:
// FindBakeHlodRoots와 같다.
ROCKS_IGNIS_API Result<void>
LinkBakeHlodProgram(BakeHlodProgram& program, const material::MaterialTraitsDesc& traits) noexcept;

} // namespace rocks::bake_material
