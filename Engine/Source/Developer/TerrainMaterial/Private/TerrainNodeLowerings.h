#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialLoweringContext.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 지형 머티리얼 노드의 함수들이다(Docs/Design/Terrain 14.6.3절). TerrainMaterialNodes.cpp의 정의가
// 가리킨다.
namespace rocks::terrain_material {

// 속성 집합과 숫자를 섞었을 때의 오류다(UE와 같은 글이다).
inline constexpr StringView MixedInputsMessage =
    "Cannot mix MaterialAttributes and non MaterialAttributes nodes";
inline constexpr StringView UnreadablePropertiesMessage = "Terrain node properties cannot be read";

// PhysicalMaterialOutput의 핀 키 접두다.
inline constexpr StringView TerrainPhysicalMaterialPinPrefix = "M_";

// 동적 핀이다(nodegraph::DynamicPinsFn).
Result<void> LayerBlendPins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept;
Result<void> GrassOutputPins(const nodegraph::DynamicPinsInput& input,
                             nodegraph::PinList& out) noexcept;
Result<void> PhysicalMaterialOutputPins(const nodegraph::DynamicPinsInput& input,
                                        nodegraph::PinList& out) noexcept;

// 새 GrassOutput의 속성이다(material::MaterialNewPropertiesFn).
Result<void> NewGrassOutputProperties(nodegraph::NodePropertyWriter& writer,
                                      nodegraph::GraphIdSource& ids, Allocator& allocator) noexcept;

// lowering이다(material::MaterialLoweringFn).
Result<void> LowerLayerBlend(material::MaterialLoweringContext& context) noexcept;
Result<void> LowerLayerWeight(material::MaterialLoweringContext& context) noexcept;
Result<void> LowerLayerSample(material::MaterialLoweringContext& context) noexcept;
Result<void> LowerLayerSwitch(material::MaterialLoweringContext& context) noexcept;
Result<void> LowerVisibilityMask(material::MaterialLoweringContext& context) noexcept;
Result<void> LowerLayerCoords(material::MaterialLoweringContext& context) noexcept;

// 출력 노드의 속성 검사다(material::MaterialOutputCheck).
Result<void> CheckGrassOutput(material::MaterialLoweringContext& context) noexcept;
Result<void> CheckPhysicalMaterialOutput(material::MaterialLoweringContext& context) noexcept;

// 속성을 읽다 난 오류를 노드 진단으로 바꾼다. 할당 실패만 그대로 돌려준다.
Result<void> ReportPropertyError(material::MaterialLoweringContext& context,
                                 ErrorCode error) noexcept;

} // namespace rocks::terrain_material
