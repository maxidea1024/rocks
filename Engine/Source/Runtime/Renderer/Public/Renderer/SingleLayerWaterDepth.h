#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>

// 물 표면만 그리는 깊이 pass의 묶음이다(Docs/Design/VirtualShadows 8.5절). 물은 조명 뒤에 그리므로,
// 물이 읽을 그림자를 미리 요청하려면 그 깊이가 먼저 있어야 한다.
//
// 사용 예:
//   Array<InstanceBatch> engine(allocator);
//   Array<InstanceBatch> material(allocator);
//   auto made = AppendWaterDepthBatches(materials, view.waterBatches.View(), engine, material);
namespace rocks::render {

class RenderMaterialTable;

// 물 묶음을 custom depth 묶음으로 바꿔 두 목록의 끝에 더한다. custom depth의 셰이더가 물
// 머티리얼에도 있기 때문이다(Renderer 51.9.5절). 인스턴스 목록은 물 묶음의 것을 함께 쓴다.
//
// engineBatches는 위치만 읽는 엔진 셰이더로 그린다. materialBatches는 정점이나 마스크를 머티리얼이
// 정하는 묶음과, 정점을 셰이더가 만드는 입자와, 지형이다(지형은 material이 null이면 엔진 셰이더로
// 그린다). 표에 없는 머티리얼의 묶음은 물 pass도 그리지 않으므로 뺀다. 오류: OutOfMemory(목록에
// 일부만 더해져 있다).
ROCKS_RENDERER_API Result<void>
AppendWaterDepthBatches(const RenderMaterialTable& materials,
                        Span<const InstanceBatch> waterBatches, Array<InstanceBatch>& engineBatches,
                        Array<InstanceBatch>& materialBatches) noexcept;

} // namespace rocks::render
