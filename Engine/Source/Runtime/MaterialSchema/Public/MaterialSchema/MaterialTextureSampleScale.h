#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialTextureSample.h>
#include <MaterialSchema/MaterialTextureSampleFactor.h>

// 머티리얼의 텍스처 표본 배율 계산과 검사다(Docs/Design/TextureStreaming 5.7.6절).
namespace rocks::material {

// 표본의 좌표가 메시 UV를 따라 가장 느리게 변하는 방향의 빠르기다. 좌표가 UV × 4면 4다. 메시의 UV
// 밀도를 이것으로 나누면 화면에 필요한 텍스처의 크기가 된다.
//
// 재지 않은 표본, 한 방향으로만 변하는 좌표, 계산이 유한하지 않거나 0으로 나누는 값, 범위를 벗어난
// 번호는 0이다. 0이면 모든 mip이 필요한 것으로 다룬다.
//
// factors는 MaterialArtifact::textureSampleFactors, artifactParameters는 MaterialArtifact::parameters,
// parameters는 그 번호가 가리키는 표(인스턴스 값을 적용한 Material::parameters)다. 손상된 artifact를
// 주어도 안전하다. 할당하지 않고 어느 스레드에서나 부를 수 있다.
//
// 사용 예:
//   const double scale = MaterialTextureSampleScale(sample, artifact.textureSampleFactors.View(),
//                                                   artifact.parameters.View(), parameters);
//   const double texels = scale > 0.0 ? uvDensity / scale : 0.0;
ROCKS_MATERIALSCHEMA_API double
MaterialTextureSampleScale(const MaterialTextureSample& sample,
                           Span<const MaterialTextureSampleFactor> factors,
                           Span<const uint32> artifactParameters,
                           Span<const MaterialParameterInfo> parameters) noexcept;

// 표본 목록이 온전한지 본다: 모든 slot(0부터 slotCount − 1)에 항목이 하나 이상 있고 slot 번호 순이다.
// NotSampled와 Unmeasured는 그 slot에 혼자다. 채널, 계수, 인수의 범위와 번호가 유효하다. 행 하나의
// 인수는 MaxMaterialTextureSampleFactors개까지다. sparse volume texture slot이 NotSampled인지는 부르는
// 쪽이 본다.
// 오류: 위반 CorruptData.
ROCKS_MATERIALSCHEMA_API Result<void>
ValidateMaterialTextureSamples(Span<const MaterialTextureSample> samples,
                               Span<const MaterialTextureSampleFactor> factors, usize slotCount,
                               usize parameterCount) noexcept;

} // namespace rocks::material
