#pragma once

#include <MaterialSchema/MaterialNodeDefinition.h>

// 노드 제목 hook이다(Docs/Design/MaterialEditor 13.6절 MED76 — UE UMaterialExpression의 GetCaption
// 재정의). 노드 정의 파일이 Title로 단다. 표에 없는 노드는 메뉴 이름 그대로다.
namespace rocks::material::detail {

// 작은따옴표로 싼 파라미터 이름과 메뉴 이름이다(자기 hook이 없는 파라미터 노드).
Result<void> ParameterTitle(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept;

// 상수다: 값이 이름이다.
Result<void> ConstantTitle(const MaterialNodeTitleQuery& query,
                           nodegraph::GraphNodeTitle& out) noexcept;
Result<void> Constant2Title(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept;
Result<void> Constant3Title(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept;
Result<void> Constant4Title(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept;
Result<void> ConstantDoubleTitle(const MaterialNodeTitleQuery& query,
                                 nodegraph::GraphNodeTitle& out) noexcept;
Result<void> StaticBoolTitle(const MaterialNodeTitleQuery& query,
                             nodegraph::GraphNodeTitle& out) noexcept;
Result<void> TimeTitle(const MaterialNodeTitleQuery& query,
                       nodegraph::GraphNodeTitle& out) noexcept;
Result<void> ViewPropertyTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept;

// 파라미터다: 이름과 기본값이다.
Result<void> ScalarParameterTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept;
Result<void> VectorParameterTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept;
Result<void> DoubleVectorParameterTitle(const MaterialNodeTitleQuery& query,
                                        nodegraph::GraphNodeTitle& out) noexcept;
Result<void> ChannelMaskParameterTitle(const MaterialNodeTitleQuery& query,
                                       nodegraph::GraphNodeTitle& out) noexcept;
Result<void> StaticBoolParameterTitle(const MaterialNodeTitleQuery& query,
                                      nodegraph::GraphNodeTitle& out) noexcept;
Result<void> StaticSwitchParameterTitle(const MaterialNodeTitleQuery& query,
                                        nodegraph::GraphNodeTitle& out) noexcept;
Result<void> StaticComponentMaskParameterTitle(const MaterialNodeTitleQuery& query,
                                               nodegraph::GraphNodeTitle& out) noexcept;
// 컬렉션이 있으면 파라미터 이름과 메뉴 이름이다. 컬렉션의 이름은 편집기가 더한다.
Result<void> ParameterCollectionTitle(const MaterialNodeTitleQuery& query,
                                      nodegraph::GraphNodeTitle& out) noexcept;

// 좌표와 위치다.
Result<void> TextureCoordinateTitle(const MaterialNodeTitleQuery& query,
                                    nodegraph::GraphNodeTitle& out) noexcept;
Result<void> WorldPositionTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept;
Result<void> LocalPositionTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept;
// Object·Actor·Particle Position이다(originType).
Result<void> OriginPositionTitle(const MaterialNodeTitleQuery& query,
                                 nodegraph::GraphNodeTitle& out) noexcept;
Result<void> BoundsTitle(const MaterialNodeTitleQuery& query,
                         nodegraph::GraphNodeTitle& out) noexcept;
Result<void> TransformVectorTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept;
Result<void> TransformPositionTitle(const MaterialNodeTitleQuery& query,
                                    nodegraph::GraphNodeTitle& out) noexcept;

// 고른 것이 뜻인 노드다.
Result<void> ComponentMaskTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept;
Result<void> OperatorTitle(const MaterialNodeTitleQuery& query,
                           nodegraph::GraphNodeTitle& out) noexcept;
Result<void> NoiseTitle(const MaterialNodeTitleQuery& query,
                        nodegraph::GraphNodeTitle& out) noexcept;
Result<void> VectorNoiseTitle(const MaterialNodeTitleQuery& query,
                              nodegraph::GraphNodeTitle& out) noexcept;
Result<void> ShadingModelTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept;
Result<void> SceneTextureTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept;
Result<void> UserSceneTextureTitle(const MaterialNodeTitleQuery& query,
                                   nodegraph::GraphNodeTitle& out) noexcept;
Result<void> TexturePropertyTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept;
Result<void> DecalBufferTextureTitle(const MaterialNodeTitleQuery& query,
                                     nodegraph::GraphNodeTitle& out) noexcept;
Result<void> PathTracingBufferTextureTitle(const MaterialNodeTitleQuery& query,
                                           nodegraph::GraphNodeTitle& out) noexcept;
Result<void> NeuralNetworkInputTitle(const MaterialNodeTitleQuery& query,
                                     nodegraph::GraphNodeTitle& out) noexcept;
Result<void> NeuralNetworkOutputTitle(const MaterialNodeTitleQuery& query,
                                      nodegraph::GraphNodeTitle& out) noexcept;
// 파라미터 섞기를 켠 표면 연산이다.
Result<void> SurfaceBlendTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept;
Result<void> SurfaceVolumetricFogCloudTitle(const MaterialNodeTitleQuery& query,
                                            nodegraph::GraphNodeTitle& out) noexcept;

// 번호가 이름에 붙는 노드다.
Result<void> PerInstanceCustomDataTitle(const MaterialNodeTitleQuery& query,
                                        nodegraph::GraphNodeTitle& out) noexcept;
Result<void> PerInstanceCustomData3Title(const MaterialNodeTitleQuery& query,
                                         nodegraph::GraphNodeTitle& out) noexcept;
// Sky Atmosphere의 빛 번호 노드다(메뉴 이름 뒤에 번호).
Result<void> SkyAtmosphereLightTitle(const MaterialNodeTitleQuery& query,
                                     nodegraph::GraphNodeTitle& out) noexcept;

// 사용자가 적은 이름이다.
// Custom·Switch의 description이다.
Result<void> DescriptionTitle(const MaterialNodeTitleQuery& query,
                              nodegraph::GraphNodeTitle& out) noexcept;
Result<void> ConvertTitle(const MaterialNodeTitleQuery& query,
                          nodegraph::GraphNodeTitle& out) noexcept;
Result<void> FunctionInputTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept;
// Function Output·Layer Output이다.
Result<void> FunctionOutputTitle(const MaterialNodeTitleQuery& query,
                                 nodegraph::GraphNodeTitle& out) noexcept;
// 함수가 없음을 알린다. 함수의 이름은 편집기가 넣는다.
Result<void> FunctionCallTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept;
Result<void> NamedRerouteDeclarationTitle(const MaterialNodeTitleQuery& query,
                                          nodegraph::GraphNodeTitle& out) noexcept;
Result<void> NamedRerouteUsageTitle(const MaterialNodeTitleQuery& query,
                                    nodegraph::GraphNodeTitle& out) noexcept;

} // namespace rocks::material::detail
