#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Result.h>

namespace rocks {

// 지형 하나의 크기 값이다(Docs/Design/Terrain 2.1절 4·2.2절 — UE ALandscapeProxy의
// SubsectionSizeQuads·NumSubsections·ComponentSizeQuads와 component 격자). UE와 같은 크기만 받는다:
// subsection 한 변 quad 수는 7·15·31·63·127·255(quad 수 + 1이 2의 거듭제곱), component당
// subsection은 1×1 또는 2×2, component 격자는 한 변 1–256개다. 데이터 교환·가져오기 크기·LOD 수가
// UE와 같아야 하기 때문이다(TND4).
//
// component는 정점 한 줄을 이웃과 겹쳐 가지므로 component 하나의 정점은 한 변
// componentSizeQuads + 1개이고, 지형 전체 정점은 한 변 component 수 × componentSizeQuads + 1개다.
//
// 사용 예:
//   TerrainSizing sizing;                       // 기본: 63 quad·subsection 1·8×8 component
//   if (auto valid = sizing.Validate(); !valid) {
//       return valid;                           // InvalidArgument
//   }
//   const int32 vertsX = sizing.VertexCountX(); // 8 × 63 + 1 = 505
struct TerrainSizing {
    // 새 지형 기본값이다(UE ULandscapeEditorObject 생성자 — 63 quad·subsection 1·8×8 component).
    static constexpr int32 DefaultSubsectionSizeQuads = 63;
    static constexpr int32 DefaultNumSubsections = 1;
    static constexpr int32 DefaultComponentSizeQuads =
        DefaultSubsectionSizeQuads * DefaultNumSubsections;
    static constexpr int32 DefaultComponentCount = 8;

    // 허용 범위다(UE LandscapeConfigHelper.cpp:24–25, LandscapeSettings.h:105 MaxComponents).
    static constexpr int32 MinSubsectionSizeQuads = 7;
    static constexpr int32 MaxSubsectionSizeQuads = 255;
    static constexpr int32 MaxNumSubsections = 2;
    static constexpr int32 MaxComponentsPerSide = 256;

    // 새 지형과 component 더하기가 허용하는 한 변 quad 수다(UE ClampLandscapeSize — 8192 정점
    // 아래의 온전한 component).
    static constexpr int32 MaxQuadsPerSide = 8191;

    int32 subsectionSizeQuads = DefaultSubsectionSizeQuads;
    int32 numSubsections = DefaultNumSubsections;
    int32 componentCountX = DefaultComponentCount;
    int32 componentCountY = DefaultComponentCount;

    // subsection 한 변 quad 수가 7·15·31·63·127·255 가운데 하나인지 본다.
    static constexpr bool IsValidSubsectionSizeQuads(int32 quads) noexcept {
        if (quads < MinSubsectionSizeQuads || quads > MaxSubsectionSizeQuads) {
            return false;
        }

        const int32 verts = quads + 1;
        return (verts & (verts - 1)) == 0;
    }

    // component당 한 변 subsection 수가 1 또는 2인지 본다.
    static constexpr bool IsValidNumSubsections(int32 count) noexcept {
        return count >= 1 && count <= MaxNumSubsections;
    }

    // component 한 변 quad 수가 (허용 subsection quad 수) × (1 또는 2)인지 본다. 홀수면 subsection
    // 1, 짝수면 subsection 2로만 나뉜다(허용 subsection quad 수가 모두 홀수라서).
    static constexpr bool IsValidComponentSizeQuads(int32 quads) noexcept {
        if (IsValidSubsectionSizeQuads(quads)) {
            return true;
        }

        return quads % MaxNumSubsections == 0 &&
               IsValidSubsectionSizeQuads(quads / MaxNumSubsections);
    }

    // component 한 변 quad 수가 componentSizeQuads(1 이상)인 지형의 한 변 component 수 상한이다(UE
    // ClampLandscapeSize — min(256, ⌊8191 / quad 수⌋)).
    //
    // 예: TerrainSizing::MaxComponentCount(63) == 130, MaxComponentCount(7) == 256.
    static constexpr int32 MaxComponentCount(int32 componentSizeQuads) noexcept {
        const int32 fit = MaxQuadsPerSide / componentSizeQuads;
        return fit < MaxComponentsPerSide ? fit : MaxComponentsPerSide;
    }

    // 네 값이 모두 허용 범위면 성공, 아니면 InvalidArgument다.
    Result<void> Validate() const noexcept {
        if (!IsValidSubsectionSizeQuads(subsectionSizeQuads) ||
            !IsValidNumSubsections(numSubsections) || componentCountX < 1 ||
            componentCountX > MaxComponentsPerSide || componentCountY < 1 ||
            componentCountY > MaxComponentsPerSide) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    // component 한 변 quad 수다(UE ComponentSizeQuads = NumSubsections × SubsectionSizeQuads).
    constexpr int32 ComponentSizeQuads() const noexcept {
        return numSubsections * subsectionSizeQuads;
    }

    // component 한 변 정점 수다(이웃과 겹치는 경계 줄 포함).
    constexpr int32 ComponentSizeVerts() const noexcept {
        return ComponentSizeQuads() + 1;
    }

    // subsection 한 변 정점 수다(heightmap 텍스처에서 subsection마다 이만큼 texel을 둔다).
    constexpr int32 SubsectionSizeVerts() const noexcept {
        return subsectionSizeQuads + 1;
    }

    // 지형 전체 한 변 quad 수다.
    constexpr int32 QuadCountX() const noexcept {
        return componentCountX * ComponentSizeQuads();
    }

    constexpr int32 QuadCountY() const noexcept {
        return componentCountY * ComponentSizeQuads();
    }

    // 지형 전체 한 변 정점 수다.
    constexpr int32 VertexCountX() const noexcept {
        return QuadCountX() + 1;
    }

    constexpr int32 VertexCountY() const noexcept {
        return QuadCountY() + 1;
    }

    // 가장 거친 LOD 번호다(UE CeilLogTwo(SubsectionSizeQuads + 1) − 1 — Landscape.cpp:819). LOD n은
    // heightmap mip n이고 subsection 한 변 정점 수가 (SubsectionSizeQuads + 1) >> n이다. 63
    // quad면 5.
    constexpr int32 MaxLod() const noexcept {
        int32 lod = 0;
        for (int32 verts = SubsectionSizeVerts(); verts > 2; verts >>= 1) {
            ++lod;
        }

        return lod;
    }
};

} // namespace rocks
