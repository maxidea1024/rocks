#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

// component 하나의 렌더 텍스처 영역 크기다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 1·2·8).
// S = subsectionSizeQuads + 1, N = numSubsections, T = N · S(영역 한 변 texel 수),
// M = log2(S) + 1(mip 수 — UE 병합 경로와 같다)이다. mip 사슬은 mip 0부터 M − 1까지 texel 4 byte
// (BGRA8)를 행 우선으로 이어 둔 byte 배열이다.
//
// 사용 예:
//   auto texels = TerrainComponentTexels::Create(63, 1);      // S 64, T 64, M 7
//   if (!texels) { return texels.Error(); }
//   Array<uint8> chain(allocator);
//   if (!chain.TryResize(texels.Value().MipChainByteSize())) { return ErrorCode::OutOfMemory; }
//   auto built = TerrainRenderData::BuildHeightmapMips(texels.Value(), heights, normalX,
//                                                      normalY, chain.View());
//
// 값 형식이다(소유 자원 없음). Create가 만든 값만 쓴다(기본값은 크기 0인 무효 값이다).
class ROCKS_TERRAINTOOLS_API TerrainComponentTexels {
public:
    // texel 하나의 byte 수(BGRA8)다.
    static constexpr usize BytesPerTexel = 4;

    // 실패: TerrainSizing이 허용하지 않는 subsectionSizeQuads({7, 15, …, 255} 밖)·numSubsections
    // (1·2 밖)는 InvalidArgument.
    static Result<TerrainComponentTexels> Create(int32 subsectionSizeQuads,
                                                 int32 numSubsections) noexcept;

    int32 SubsectionSizeQuads() const noexcept {
        return subsectionSizeQuads_;
    }

    int32 NumSubsections() const noexcept {
        return numSubsections_;
    }

    // S다.
    int32 SubsectionTexels() const noexcept {
        return subsectionSizeQuads_ + 1;
    }

    // T다.
    int32 ComponentTexels() const noexcept {
        return numSubsections_ * (subsectionSizeQuads_ + 1);
    }

    // M이다.
    int32 MipCount() const noexcept {
        return mipCount_;
    }

    // 정점 격자 한 변 정점 수(componentSizeQuads + 1)다.
    int32 VerticesPerSide() const noexcept {
        return numSubsections_ * subsectionSizeQuads_ + 1;
    }

    // 정점 수((componentSizeQuads + 1)²)다.
    usize VertexCount() const noexcept;

    // mip 0 texel 좌표 한 축(k · S + i, 0 ≤ i < S)이 가리키는 정점 좌표
    // k · subsectionSizeQuads + i다(규칙 1 — UE VertexXYToTexelXY의 역).
    // texel은 0 – T − 1이어야 한다(어기면 assert로 멈춘다).
    int32 TexelVertex(int32 texel) const noexcept;

    // 정점 좌표 한 축이 놓인 mip 0 texel이다(TexelVertex의 역 — subsection 경계 정점은 두 texel
    // 가운데 뒤 subsection의 것). vertex는 0 – componentSizeQuads여야 한다(어기면 assert로 멈춘다).
    int32 VertexTexel(int32 vertex) const noexcept;

    // 높이 묶음 수(RenderData/TerrainHeightBlocks.h 배치 — 무효 값이면 0)다.
    usize HeightBlockCount() const noexcept;

    // mip의 영역 한 변 texel 수(T >> mip)다. mip은 0 – M − 1이어야 한다(어기면 assert로 멈춘다).
    int32 MipTexels(int32 mip) const noexcept;

    // mip의 subsection 한 변 texel 수(S >> mip)다.
    int32 MipSubsectionTexels(int32 mip) const noexcept;

    // mip 하나의 byte 수와 사슬 안 시작 byte다.
    usize MipByteSize(int32 mip) const noexcept;
    usize MipByteOffset(int32 mip) const noexcept;

    // mip 0 – M − 1 사슬 전체 byte 수다.
    usize MipChainByteSize() const noexcept;

    // mipToMipMaxDeltas의 관련 mip 수 R = M − 1이다(UE GetNumRelevantMips).
    int32 RelevantMipCount() const noexcept {
        return mipCount_ - 1;
    }

    // mipToMipMaxDeltas 값 수 R(R − 1) / 2다.
    usize MipToMipMaxDeltaCount() const noexcept;

    // 소스 mip s·대상 번호 k(0 ≤ s < k < R)의 mipToMipMaxDeltas 자리다(UE
    // ComputeMipToMipMaxDeltasIndex). 범위 밖이면 assert로 멈춘다.
    usize MipToMipMaxDeltaIndex(int32 sourceMip, int32 targetMip) const noexcept;

private:
    int32 subsectionSizeQuads_ = 0;
    int32 numSubsections_ = 0;
    int32 mipCount_ = 0;
};

} // namespace rocks
