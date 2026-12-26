#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>

namespace rocks {

// 같은 proxy의 component들이 weightmap 텍스처를 나누는 방법이다(Docs/Design/Terrain 14.7.2절). 배치
// 필드(TerrainWeightmapAllocation)는 component 자기 텍스처 번호만 알려 준다. 채널이 겹치지 않는
// 텍스처끼리 한 장에 모으면 병합이 정한 배치(TerrainWeightmapLayout)와 같은 장수가 된다.
//
// 채널 집합은 bit c가 channel c인 값이다.
//
// 사용 예:
//   Array<uint8> own(allocator);        // component 하나의 텍스처마다의 채널 집합
//   if (auto read = TerrainWeightmapSharing::ReadChannels(allocations, own); !read) { ... }
//   ... channels에 모든 component의 own을 행 우선으로 잇는다 ...
//   Array<int32> shared(allocator);
//   auto count = TerrainWeightmapSharing::Assign(channels.View(), shared);
//   // channels[i]는 공유 텍스처 shared[i]에 들어간다. 텍스처는 count.Value()장이다.
struct ROCKS_TERRAINTOOLS_API TerrainWeightmapSharing {
    // component 하나의 배치에서 자기 텍스처마다 쓰는 채널 집합을 out에 채운다(먼저 비운다). 배치가
    // 비면 out도 빈다. 오류(out은 빈다): 텍스처 번호가 음수이거나 channel이 0–3 밖, 같은 자리를 두
    // layer가 씀, 어느 layer도 쓰지 않는 텍스처 번호가 사이에 있음 InvalidArgument, 할당 실패.
    static Result<void> ReadChannels(Span<const TerrainWeightmapAllocation> allocations,
                                     Array<uint8>& out) noexcept;

    // channels의 텍스처마다 들어갈 공유 텍스처의 번호를 out에 채우고(먼저 비운다) 그 장수를
    // 돌려준다. 앞에서부터 채널이 겹치지 않는 공유 텍스처 가운데 가장 많이 찬 것에 넣고, 없으면 새
    // 텍스처다. 같은 입력은 늘 같은 결과다. 오류(out은 빈다): 채널 집합이 1–15 밖 InvalidArgument,
    // 할당 실패.
    static Result<int32> Assign(Span<const uint8> channels, Array<int32>& out) noexcept;
};

} // namespace rocks
