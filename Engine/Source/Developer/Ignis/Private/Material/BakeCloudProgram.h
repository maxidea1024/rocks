#pragma once

#include "BakeCloudRoots.h"
#include "BakeSupplyView.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks::material {

class IrModule;

} // namespace rocks::material

namespace rocks::bake_texture {

struct BakeTexture;

} // namespace rocks::bake_texture

namespace rocks::render {

struct VolumetricCloudTraceInput;

} // namespace rocks::render

// 구름 머티리얼 하나를 평가하는 데 드는 읽기 전용 자료다(Docs/Design/Ignis 14.13.4절). 줄 작업들이
// 나눠 읽고, 작업마다 BakeCloudMedium을 하나씩 만든다.
namespace rocks::bake_material {

class BakeContextTable;
struct BakeMaterialValues;

struct BakeCloudProgram {
    const material::IrModule* module = nullptr;
    // Cloud 용도의 규칙이다.
    const BakeContextTable* table = nullptr;
    // 조합 값이다(상수 블록까지 평가한 것).
    const BakeMaterialValues* values = nullptr;
    // 번역 텍스처 slot 순의 자료다(표본하지 않는 slot은 null).
    Span<const bake_texture::BakeTexture* const> textures;
    BakeSupplyView view;
    // 관측 위치(world cm)다.
    Vec3d cameraCm;
    BakeCloudRoots roots;
    // 출력 6(보수 밀도)을 먼저 평가하는지다(MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY).
    bool hasConservativeDensity = false;
    // 고급 출력 0–5를 읽는지다(MATERIAL_VOLUMETRIC_ADVANCED).
    bool advanced = false;
};

// program의 뿌리와 고급 출력 여부를 module에서 채우고, 추적 입력의 고급 출력 칸(advanced,
// octaveCount, perSamplePhase, overridesAmbientOcclusion, clampsMultiScattering,
// hasConservativeDensity, groundContribution, lightTransmittance)을 번역이 낸 정의
// (IrModule::Defines — 추적 셰이더의 매크로)대로 채운다. 부르기 전에 program.module을 둔다.
// 오류(InvalidArgument): 뿌리의 형·번호가 틀림, 고급 출력을 켰는데 출력 0–6 가운데 없는 것이 있음.
Result<void> LinkBakeCloudProgram(BakeCloudProgram& program,
                                  render::VolumetricCloudTraceInput& input) noexcept;

} // namespace rocks::bake_material
