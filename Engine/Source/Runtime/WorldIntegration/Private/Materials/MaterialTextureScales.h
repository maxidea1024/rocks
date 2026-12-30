// 머티리얼 렌더 캐시 둘(에셋·런타임)이 같이 쓰는 텍스처 배율 계산이다(WorldIntegration 내부).
#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialTextureScale.h>

namespace rocks {

// desc의 모든 artifact가 텍스처를 읽는 배율을 out에 쓴다. 파라미터는 desc.parameters의 값이고,
// 텍스처 번호가 desc.referencedTextureCount 밖이면 뺀다. (텍스처, UV 채널)마다 하나이고 배율이 가장
// 작은 것이다(필요한 크기가 가장 크다). 읽지 않는 텍스처는 없다. 렌더러의 검증보다 먼저 부르므로
// 손상된 artifact를 주어도 안전하다. 오류: 할당 실패(out은 비어 있다).
ROCKS_WORLDINTEGRATION_API Result<void>
BuildMaterialTextureScales(const render::RenderMaterialDesc& desc,
                           Array<MaterialTextureScale>& out) noexcept;

} // namespace rocks
