#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// skinned 인스턴스의 skin 레코드다(Docs/Design/Renderer 38.5a절 RS12a, RenderBase 결정 R18).
// 렌더러가 프레임마다 장면의 skinned 행마다 레코드 하나를 RGBA32Float typed
// buffer(SceneResources::skinData)에 쓴다. 버퍼의 앞은 헤더 float4만 모은 것이고 헤더 번호는
// RenderScene::SkinSlot이다. 행의 번호가 프레임마다 같으므로 GPU Scene 항목이 그 번호를
// 담고(Polyte가 읽는다 — Docs/Design/Polyte 8.5절), 보통 그리기는 같은 번호를
// MeshDrawConstants::vertexInputRecord로 받는다. 헤더: 정수값 float 넷 — 현재 본 첫 원소, 이전 본
// 첫 원소, 본 수, morph 헤더 원소 또는 SkinNoMorph(비트 패턴은 typed fetch가 denormal로 지울 수
// 있어 쓰지 않는다 — 21.7절). 쓰지 않는 자리의 헤더는 0이다. 헤더들 뒤에 행마다 morph가 있으면
// morph 헤더 float4 하나(정수값 — 현재 변화량 첫 uint 원소, 이전 변화량 첫 uint 원소, 정점 수, 0
// — 38.5c절 RS12c), 현재 본 × 3, 이전 본 × 3 float4(행 벡터 4×3 affine의 열 셋)가 온다. pose가 한
// 번도 오지 않은 행은 단위 행렬(bind pose)이다.
//
// morph 변화량(MorphDeltas — R32Uint, 정점마다 uint 8 = 위치 xyz·0·법선 xyz·0의 float 비트)은
// 렌더러가 gather CS(MorphGatherJob마다 dispatch 하나)로 쓴다. 가중치는 MorphWeights(R32Float)다.
//
// 사용 예(렌더러 장면 기록):
//   Array<float> data(allocator);
//   Array<uint32> records(allocator);
//   MorphFrameData morph(allocator);
//   if (BuildSkinRecords(scene, meshes, scene.LastFrame(), caps.limits.texelBufferElements,
//                        caps.limits.texelBufferElements, data, records, morph)) { ... }
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

class RenderScene;
class RenderMeshTable;

// 레코드 헤더·morph 헤더·본 하나의 float4 수, float4의 float 수, morph 없음 마커다.
inline constexpr uint32 SkinRecordHeaderElements = 1;
inline constexpr uint32 SkinRecordMorphElements = 1;
inline constexpr uint32 SkinRecordBoneElements = 3;
inline constexpr uint32 SkinRecordElementFloats = 4;
inline constexpr float SkinNoMorph = -1.0f;
// skinned가 아닌 행(또는 레코드를 쓰지 못한 행)의 records 값이다.
inline constexpr uint32 NoSkinRecord = 0xFFFF'FFFFu;
// 정점 하나의 morph 변화량 uint 수(위치 xyz·0, 법선 xyz·0)다.
inline constexpr uint32 MorphDeltaUintsPerVertex = 8;

// morph gather dispatch 하나다(38.5c절 RS12c): 메시 mesh의 정점 vertexCount개마다 그 정점의 morph
// 항목을 weights[weightFirst + morph] 가중치로 더해 MorphDeltas의 deltaFirst(uint 원소)부터 쓴다.
struct MorphGatherJob {
    // 장면 행이다(morph 자료가 준비되지 않으면 렌더러가 그 행을 이번 프레임 그리지 않는다).
    uint32 row = 0;
    RenderMeshId mesh;
    uint32 vertexCount = 0;
    uint32 morphCount = 0;
    uint32 weightFirst = 0;
    uint32 deltaFirst = 0;
};

// 프레임의 morph 자료다(가중치 float, dispatch 목록, 변화량 uint 원소 합).
struct MorphFrameData {
    explicit MorphFrameData(Allocator& allocator) noexcept : weights(allocator), jobs(allocator) {
    }

    Array<float> weights;
    Array<MorphGatherJob> jobs;
    uint64 deltaElements = 0;
};

// scene의 살아 있는 skinned 행마다 레코드를 data(float — 원소마다 4개)에 새로 쓰고 records[행]에
// 헤더 원소 번호를 둔다(records는 장면 행 수로 다시 채운다 — 다른 행은 NoSkinRecord). 이전
// pose·가중치는 frame에 pose 갱신이 있었던 행만 따로다(RenderScene::PreviousSkinBones). morph
// 메시의 행은 현재·이전 가중치 중 0이 아닌 값이 있으면 morph 헤더를 두고 morph에 gather 작업(현재
// — 가중치가 바뀌었으면 이전도)을 넣는다. 레코드 원소 합이 maxElements, 변화량 uint 합·가중치 수가
// maxMorphElements(texelBufferElements)를 넘으면 Unsupported(모두 비운다 — 호출자가 알린다).
// 오류: 할당 실패, Unsupported.
ROCKS_RENDERER_API Result<void> BuildSkinRecords(const RenderScene& scene,
                                                 const RenderMeshTable& meshes, uint64 frame,
                                                 uint64 maxElements, uint64 maxMorphElements,
                                                 Array<float>& data, Array<uint32>& records,
                                                 MorphFrameData& morph) noexcept;

// 헤더 slotCount개를 모두 0으로 쓴다(본이 없다는 뜻이다). BuildSkinRecords가 Unsupported인 프레임에
// GPU Scene 항목이 가리키는 헤더가 남의 자료가 되지 않게 한다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> BuildEmptySkinRecords(uint32 slotCount,
                                                      Array<float>& data) noexcept;

} // namespace rocks::render
