#pragma once

#include "SkyCloudMaterial.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Renderer/VolumetricCloudShadow.h>

namespace rocks::bake_extract {

// 구름의 광학 깊이를 한 방향에서 담은 맵 하나다(Docs/Design/Ignis 14.13.6절): 대기 광원의 그림자
// 맵이거나 하늘 AO 맵이다. 공간·크기·필터는 런타임의 capture view와 같다.
//
// 스레드: Build 뒤에는 바뀌지 않아 여러 스레드가 함께 읽는다.
class SkyCloudMap {
public:
    explicit SkyCloudMap(Allocator& allocator) noexcept : texels_(allocator) {
    }

    // 추적하고 거르는 동안 드는 byte다.
    static uint64 WorkingBytes(uint32 resolution) noexcept;

    // 광원의 그림자 맵이다. 머티리얼 평가 실패는 진단이고 성공을 돌려준다. 오류: 할당 실패, 취소.
    Result<void> BuildShadow(ExtractState& state, SkyCloudMaterial& material,
                             const render::VolumetricCloudLayer& layer,
                             const render::VolumetricCloudSettings& settings,
                             const render::VolumetricCloudShadowMap& space) noexcept;

    // 하늘 AO 맵이다. 나머지는 위와 같다.
    Result<void> BuildSkyAo(ExtractState& state, SkyCloudMaterial& material,
                            const render::VolumetricCloudLayer& layer,
                            const render::RenderSkyLightDesc& sky,
                            const render::VolumetricCloudSettings& settings,
                            const render::VolumetricCloudShadowMap& space) noexcept;

    bool IsBuilt() const noexcept {
        return !texels_.IsEmpty();
    }

    // world 위치(cm)의 투과율이다. opticalDepth가 있으면 광학 깊이도 쓴다. IsBuilt일 때만 부른다.
    double Sample(const Vec3d& worldCm, double* opticalDepth = nullptr) const noexcept;

private:
    using Texel = render::VolumetricCloudShadowTexel;

    // 추적한 texel이다(행 우선 size_²).
    Result<void> Trace(SkyCloudMaterial& material, const render::VolumetricCloudLayer& layer,
                       const render::VolumetricCloudShadowMap& space) noexcept;

    // texels_를 size 크기의 맵으로 바꾼다. texelOf는 (x, y)의 값을 돌려준다.
    template <typename TexelOf>
    Result<void> Replace(ExtractState& state, const IntVec2& size, TexelOf&& texelOf) noexcept;

    render::VolumetricCloudShadowMap space_;
    Array<Texel> texels_;
    IntVec2 size_;
};

} // namespace rocks::bake_extract
