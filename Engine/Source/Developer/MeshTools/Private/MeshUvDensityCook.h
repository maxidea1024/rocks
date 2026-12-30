#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/Common/MeshRenderSection.h>
#include <Mesh/Common/MeshRenderStream.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Object/StructRefArray.h>

// 머티리얼 슬롯의 UV 밀도를 쿠킹한 LOD에서 구한다(Docs/Design/TextureStreaming 5.7.1절, UE
// UStaticMesh::UpdateUVChannelData·USkinnedAsset::UpdateMaterialUVChannelData).
namespace rocks::mesh_cook {

// 쿠킹한 LOD 하나에서 읽을 것이다. 정적 메시와 스킨 메시의 LOD가 같은 이름의 칸을 갖는다. 형식과
// 범위는 패킹이나 너겟 검증을 거친 것이라 다시 보지 않는다.
struct UvDensityLod {
    template <class RenderLod>
    static UvDensityLod Of(const RenderLod& lod, Span<const uint8> bytes) noexcept {
        UvDensityLod out;
        out.positions = lod.positions;
        out.texCoords = lod.texCoords.View();
        out.indices = lod.indices;
        out.indexFormat = lod.indexFormat;
        out.sections = lod.sections.View();
        out.bytes = bytes;
        return out;
    }

    MeshRenderStream positions;
    Span<const MeshRenderStream> texCoords;
    MeshRenderStream indices;
    uint32 indexFormat = 0;
    Span<const MeshRenderSection> sections;
    Span<const uint8> bytes;
};

// lods 전체에서 슬롯마다의 밀도를 구해 out에 slots.Size()개를 둔다. 삼각형마다 √(넓이 ÷ UV 넓이)를
// 구해 섹션마다 양 끝 10%를 버리고 √넓이로 가중 평균한다. 섹션이 쓰지 않는 슬롯과 UV가 없는 채널은
// 0이다. 밀도를 덮어쓴 슬롯(overrideDensities)은 그 값을 그대로 옮긴다. 오류: 할당 실패
// (out은 빈다).
//
// 사용 예(쿠킹 — 쓰는 동안만 메시에 넣는다):
//   Array<MeshUvDensity> densities(allocator);
//   if (auto made = MeasureSlotUvDensities(lods, mesh.materialSlots, densities); !made) {...}
//   SwapSlotUvDensities(mesh.materialSlots, densities.View());
//   ...패키지를 쓴다...
//   SwapSlotUvDensities(mesh.materialSlots, densities.View());   // 되돌린다
ROCKS_MESHTOOLS_API Result<void>
MeasureSlotUvDensities(Span<const UvDensityLod> lods, const StructRefArray<MeshMaterialSlot>& slots,
                       Array<MeshUvDensity>& out) noexcept;

// 슬롯의 값과 densities의 값을 맞바꾼다. 두 번 부르면 처음 값이다. densities가 비었으면 무동작이고,
// 아니면 슬롯 수와 같아야 한다.
ROCKS_MESHTOOLS_API void SwapSlotUvDensities(StructRefArray<MeshMaterialSlot>& slots,
                                             Span<MeshUvDensity> densities) noexcept;

} // namespace rocks::mesh_cook
