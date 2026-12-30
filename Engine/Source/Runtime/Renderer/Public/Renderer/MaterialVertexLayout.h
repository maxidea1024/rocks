#pragma once

#include <Base/Types.h>
#include <Graphics/DeviceTypes.h>

// 머티리얼 pass의 정점 배치다(Docs/Design/Renderer 21.5절 location 표, 23.5절 개정 33). 렌더러가
// 메시마다 VS가 읽는 location(바인딩 layout attributeMask)으로 장치 배치를 만든다: 메시 stream이
// 있으면 그것, 셰이더가 메시보다 많은 UV 쌍을 읽으면 마지막 UV stream을 되풀이, 색·UV가 없으면
// 공용 기본 stream(흰색 UByte4Unorm·0 Float4 — stride 0을 장치 배치 검사가 받지 않아 정점 수만큼의
// 버퍼다), 위치·tangent·법선이 없으면 그리지 않는다. skin 메시(38.5a절 RS12a)는 영향 8–11을 읽고
// 영향 4개 메시의 둘째 벌(10·11)은 공용 기본 stream의 0이다. 같은 버퍼·같은 stride의 메시 stream이
// 한 정점 안에 겹쳐 있으면(interleave — 쿠킹 영향 8개는 번호·가중치가 각각 한 버퍼에 두 벌) 장치
// stream 하나로 묶는다.
//
// 사용 예:
//   render::MaterialVertexLayout layout;
//   if (render::BuildMaterialVertexLayout(*mesh, layout_.attributeMask, layout) ==
//       render::MaterialLayoutResult::Ready) { /* layout.attributes·streams로 파이프라인 */ }
namespace rocks::render {

struct RenderMesh;

// StaticMesh 정점 location 표다(21.5절): 0 위치, 1 tangent, 2 법선, 3–6 UV 쌍, 7 색, skin 메시 8–11
// 영향(번호·가중치·둘째 벌 — 38.5a절 RS12a).
inline constexpr uint32 MaterialTangentLocation = 1;
inline constexpr uint32 MaterialNormalLocation = 2;
inline constexpr uint32 MaterialFirstTexCoordLocation = 3;
inline constexpr uint32 MaterialLastTexCoordLocation = 6;
inline constexpr uint32 MaterialColorLocation = 7;
inline constexpr uint32 MaterialBoneIndicesExtraLocation = 10;
inline constexpr uint32 MaterialBoneWeightsExtraLocation = 11;
// 라이트맵 UV가 든 UV 쌍이다(30.6.4절 RS7e1). 메시 stream의 location이 아니라 그 채널이 든 UV 쌍
// (3–6 가운데 하나)의 stream을 한 번 더 읽는다. 라이트맵으로 그리는 base pass VS만 읽는다.
inline constexpr uint32 MaterialLightmapTexCoordLocation = 12;
inline constexpr uint32 MaterialLocationCount = 13;
// UV stream 하나에 든 UV 채널 수다.
inline constexpr uint32 TexCoordsPerVertexStream = 2;

// 공용 기본 stream의 정점 배치다: 색 UByte4Unorm 흰색(offset 0), UV Float4 0(offset 4). 영향
// 둘째 벌의 번호 UByte4·가중치 UByte4Unorm은 UV의 0 byte(offset 4·8)를 읽는다.
inline constexpr uint32 DefaultStreamColorOffset = 0;
inline constexpr uint32 DefaultStreamTexCoordOffset = 4;
inline constexpr uint32 DefaultStreamBoneIndicesOffset = 4;
inline constexpr uint32 DefaultStreamBoneWeightsOffset = 8;
inline constexpr uint32 DefaultStreamStride = 20;
// 정점 배치의 공용 기본 stream 표지다(메시 stream 번호 대신).
inline constexpr uint32 DefaultStreamSource = 0xFFFF'FFFFu;

// 머티리얼 pass 정점 배치다(VS가 읽는 location만, location 오름차순). 메시 stream desc는 location
// 하나를 담으므로(RenderVertexStreamDesc — interleave 없음) 메시 출처 속성의 offset은 0이고 desc의
// 버퍼 offset은 묶을 때 준다.
struct MaterialVertexLayout {
    graphics::VertexAttribute attributes[MaterialLocationCount];
    graphics::VertexStream streams[graphics::MaxVertexStreams];
    // 장치 stream i의 원천(메시 stream 번호 — interleave로 묶으면 그 가운데 가장 앞 offset의 것,
    // 또는 DefaultStreamSource)이다. 묶을 때 이 stream의 desc offset을 준다.
    uint32 sources[graphics::MaxVertexStreams] = {};
    uint32 attributeCount = 0;
    uint32 streamCount = 0;
};

enum class MaterialLayoutResult : uint8 {
    Ready,
    // 위치·tangent·법선 stream이 없다(머티리얼 pass 필수 — 결정 RB8).
    MissingTangentBasis,
    // 색·UV가 없어 공용 기본 stream이 필요한데 메시 정점 수가 0이다.
    MissingVertexCount,
    // stream이 장치 상한을 넘거나 VS가 표 밖 location을 읽는다.
    Unsupported
};

// 결과의 영어 설명이다(로그).
ROCKS_RENDERER_API const char* MaterialLayoutResultName(MaterialLayoutResult result) noexcept;

// mesh와 VS attributeMask로 배치를 만든다. lightmapTexCoordPair는 라이트맵 UV 채널이 든 UV 쌍
// 번호(채널 ÷ 2)이고 VS가 MaterialLightmapTexCoordLocation을 읽을 때만 쓴다. Ready가 아니면 out은
// 쓰다 만 값이다.
ROCKS_RENDERER_API MaterialLayoutResult
BuildMaterialVertexLayout(const RenderMesh& mesh, uint32 attributeMask, MaterialVertexLayout& out,
                          uint32 lightmapTexCoordPair = 0) noexcept;

} // namespace rocks::render
