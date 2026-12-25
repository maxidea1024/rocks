#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// 지형 component의 grass map을 그려 달라는 요청과 그 결과다(Docs/Design/Renderer 55.7절 TNR10 — UE
// FLandscapeGrassWeightExporter). 호스트가 프레임 packet(RendererFramePacket::terrainGrassMaps)에
// 요청을 싣고, 렌더러가 머티리얼의 GrassWeight 출력과 정점 높이를 그려 readback한다. 요청 하나에
// ReadbackReady 통지가 꼭 하나 오고, 통지의 value(tag)가 요청 번호와 오류를 담는다.
//
// 사용 예(게임 lane):
//   RenderTerrainGrassMapRequest wanted{++nextRequest, terrainId, 2};
//   packet.terrainGrassMaps = Span<const RenderTerrainGrassMapRequest>(&wanted, 1);
//   ...
//   TerrainGrassMapTag tag;
//   if (notice.kind == RenderNoticeKind::ReadbackReady &&
//       DecodeTerrainGrassMapTag(notice.value, tag)) {
//       auto blob = lane.TakeReadback(notice.frame);
//       if (tag.error == ErrorCode::None && notice.error == ErrorCode::None && blob) {
//           DecodeTerrainGrassMap(blob.Value().View(), 128, 2, heights, weights);
//       }
//   }
namespace rocks::render {

// 요청 하나가 읽는 weight 평면의 상한이다(TerrainGrassPass.rsf TerrainGrassMaxWeights와 같다).
inline constexpr uint32 TerrainGrassMapMaxWeights = 32;

struct RenderTerrainGrassMapRequest {
    // 부르는 쪽이 정하는 번호다(결과의 tag에 그대로 돌아온다). lane 하나에서 겹치지 않아야 한다.
    uint32 request = 0;
    // 같은 packet의 장면에 있는 지형 component다. LOD 0에 그리는 자기 머티리얼을 읽는다.
    RenderTerrainId terrain;
    // 읽을 weight 수다: 출력 GrassWeight0부터 1–TerrainGrassMapMaxWeights개다. 머티리얼에 없는
    // 출력은 0이다.
    uint32 weightCount = 0;
};

// 그림 한 장은 component 정점마다 RGBA8 texel 하나다. 장 0이 높이와 weight 둘, 뒤 장이 weight
// 넷씩 담는다. 그 장 수다.
constexpr uint32 TerrainGrassMapLayerCount(uint32 weightCount) noexcept {
    return weightCount <= 2 ? 1u : 1u + (weightCount + 1u) / 4u;
}

// 통지 tag의 내용이다.
struct TerrainGrassMapTag {
    uint32 request = 0;
    // None이면 blob이 그림이다. 아니면 그리지 못한 까닭이고 blob은 비어 있다. NotReady는 다시
    // 요청하면 될 수 있다(행, 텍스처, 셰이더가 아직 없다).
    ErrorCode error = ErrorCode::None;
};

ROCKS_RENDERDATA_API uint64 EncodeTerrainGrassMapTag(const TerrainGrassMapTag& tag) noexcept;

// grass map의 tag가 아니면 거짓이고 out은 그대로다.
ROCKS_RENDERDATA_API bool DecodeTerrainGrassMapTag(uint64 value, TerrainGrassMapTag& out) noexcept;

// 그림(RGBA8, 꽉 찬 행)을 정점 높이와 weight 평면으로 푼다. verts는 component 한 변의 정점 수다.
// heights는 verts²개(행 우선, heightmap과 같은 단위)이고, weights는 평면 weightCount개를 이어
// 붙인다(평면 i는 i × verts²부터). 두 배열은 비우고 다시 채운다.
//
// 오류: weight 수가 1–TerrainGrassMapMaxWeights 밖이면 InvalidArgument, byte 수가 맞지 않으면
// CorruptData, 할당 실패는 그 오류다. 실패하면 두 배열은 비어 있다.
ROCKS_RENDERDATA_API Result<void> DecodeTerrainGrassMap(Span<const uint8> pixels, uint32 verts,
                                                        uint32 weightCount, Array<uint16>& heights,
                                                        Array<uint8>& weights) noexcept;

} // namespace rocks::render
