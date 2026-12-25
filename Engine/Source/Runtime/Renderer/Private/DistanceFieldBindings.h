#pragma once

#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>

#include "PostPassHelpers.h"

// 거리장을 읽는 pass들이 같은 이름의 파라미터를 채우는 함수들이다(Renderer 내부). Parameters는
// DistanceField/DistanceFieldSceneCommon.rsh나 GlobalDistanceFieldCommon.rsh가 읽는 이름을 가진
// 셰이더 파라미터 구조체다.
namespace rocks::render {

template <typename Parameters>
void FillDistanceFieldBinding(const DistanceFieldBinding& binding,
                              Parameters& parameters) noexcept {
    parameters.distanceFieldObjects.view = binding.objects;
    parameters.distanceFieldAssets.view = binding.assets;
    parameters.distanceFieldIndirection.view = binding.indirection;
    parameters.distanceFieldAtlas.texture = binding.atlas;
    parameters.distanceFieldAtlas.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
}

template <typename Parameters>
void FillGlobalDistanceFieldBinding(const GlobalDistanceFieldBinding& binding,
                                    Parameters& parameters) noexcept {
    const auto sampler = post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    parameters.globalDistanceFieldClipmaps.view = binding.clipmaps;
    parameters.globalDistanceFieldPageTable.view = binding.pageTable;
    parameters.globalDistanceFieldPageAtlas.texture = binding.pageAtlas;
    parameters.globalDistanceFieldPageAtlas.sampler = sampler;
    parameters.globalDistanceFieldCoverageAtlas.texture = binding.coverageAtlas;
    parameters.globalDistanceFieldCoverageAtlas.sampler = sampler;
    parameters.globalDistanceFieldMip.texture = binding.mip;
    parameters.globalDistanceFieldMip.sampler = sampler;
}

} // namespace rocks::render
