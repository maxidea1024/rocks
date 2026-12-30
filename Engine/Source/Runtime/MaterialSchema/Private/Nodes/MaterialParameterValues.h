#pragma once

#include <MaterialSchema/MaterialNodeDefinition.h>

// 파라미터 노드의 값 hook이다(Docs/Design/MaterialSystem 12.8절 MS3d1 — UE GetParameterValue).
// 모든 파라미터 노드는 parameterName·parameterId·group·sortPriority를 가지고, 기본값 필드만 모양이
// 다르다(노드 정의 파일이 이 hook을 ParameterValue로 단다).
namespace rocks::material::detail {

// Scalar(defaultValue float, custom primitive data).
Result<bool> ScalarParameterValue(nodegraph::NodePropertyReader& properties,
                                  MaterialParameterMetadata& out) noexcept;

// Vector(defaultValue LinearColor, custom primitive data).
Result<bool> VectorParameterValue(nodegraph::NodePropertyReader& properties,
                                  MaterialParameterMetadata& out) noexcept;

// ChannelMaskParameter(Vector, defaultValue LinearColor — 기록 없으면 (1,0,0,0), custom primitive
// data 번호는 UE처럼 VectorParameter와 같이 채운다).
Result<bool> ChannelMaskParameterValue(nodegraph::NodePropertyReader& properties,
                                       MaterialParameterMetadata& out) noexcept;

// DoubleVector(defaultValue Vec4d).
Result<bool> DoubleVectorParameterValue(nodegraph::NodePropertyReader& properties,
                                        MaterialParameterMetadata& out) noexcept;

// StaticBool·StaticSwitch(StaticSwitch, defaultValue bool → 0·1).
Result<bool> StaticSwitchParameterValue(nodegraph::NodePropertyReader& properties,
                                        MaterialParameterMetadata& out) noexcept;

// StaticComponentMask(defaultR·G·B·A → 0·1).
Result<bool> StaticComponentMaskParameterValue(nodegraph::NodePropertyReader& properties,
                                               MaterialParameterMetadata& out) noexcept;

// CurveAtlasRowParameter(Scalar, curve·atlas — 둘 다 있을 때만 UE bUsedAsAtlasPosition, custom
// primitive data 번호는 채우지 않는다).
Result<bool> CurveAtlasRowParameterValue(nodegraph::NodePropertyReader& properties,
                                         MaterialParameterMetadata& out) noexcept;

// 텍스처 파라미터(Texture, texture).
Result<bool> TextureParameterValue(nodegraph::NodePropertyReader& properties,
                                   MaterialParameterMetadata& out) noexcept;

// 텍스처 컬렉션 파라미터(TextureCollection, textureCollection).
Result<bool> TextureCollectionParameterValue(nodegraph::NodePropertyReader& properties,
                                             MaterialParameterMetadata& out) noexcept;

// sparse volume 텍스처 파라미터(SparseVolumeTexture, sparseVolumeTexture).
Result<bool> SparseVolumeTextureParameterValue(nodegraph::NodePropertyReader& properties,
                                               MaterialParameterMetadata& out) noexcept;

// runtime virtual 텍스처 파라미터(RuntimeVirtualTexture, virtualTexture).
Result<bool> RuntimeVirtualTextureParameterValue(nodegraph::NodePropertyReader& properties,
                                                 MaterialParameterMetadata& out) noexcept;

// font 파라미터(Font, font).
Result<bool> FontParameterValue(nodegraph::NodePropertyReader& properties,
                                MaterialParameterMetadata& out) noexcept;

} // namespace rocks::material::detail
