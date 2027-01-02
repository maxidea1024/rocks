#pragma once

#include "TextureNodeCall.h"

#include <Core/Result.h>

// 노드 종류마다의 계산이다(Docs/Design/TextureGraph.ko.md 5장).
namespace rocks::texturegraph {

// call의 노드를 계산해 results에 쓴다. 좌표와 길이는 모두 그림 크기에 대한 비율이라 크기가 달라도
// 같은 모양이다. 오류: 할당 실패, ParallelFor의 오류, Output처럼 그림을 내지 않는 종류 Unsupported.
Result<void> RunTextureNode(const TextureNodeCall& call, TextureNodeResults results) noexcept;

// 종류 묶음의 계산이다. RunTextureNode가 부른다.
Result<void> RunTextureInputNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureNoiseNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureShapeNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureGradientNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureCheckerNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureBricksNode(const TextureNodeCall& call, TextureNodeResults results) noexcept;
Result<void> RunTextureTileSamplerNode(const TextureNodeCall& call,
                                       TextureNodeResults results) noexcept;
Result<void> RunTextureCellsNode(const TextureNodeCall& call, TextureNodeResults results) noexcept;
Result<void> RunTextureToneNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureNormalBlendNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureOcclusionNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureCurvatureNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureDistanceNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureDistortNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureColorNode(const TextureNodeCall& call, TextureNodeResults results) noexcept;
Result<void> RunTextureMathNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureBlendNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureBlurNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureWarpNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureNormalNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureEdgeNode(const TextureNodeCall& call, TextureImage& out) noexcept;
Result<void> RunTextureTransformNode(const TextureNodeCall& call, TextureImage& out) noexcept;

} // namespace rocks::texturegraph
