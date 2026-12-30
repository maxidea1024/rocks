#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// skinned 인스턴스 천 섹션의 레코드·천 변형 작업이다(Docs/Design/Renderer 38.5e절 RS12e).
// BuildSkinRecords 뒤에 부르면 skin 레코드 자료(SceneResources::skinData) 끝에 천 섹션(skinned 행 ×
// 메시 천 섹션)마다 레코드 묶음 ClothRecordElements개를 붙인다.
//
// 묶음: 헤더 복사본 float4(x·y·z는 행 skin 레코드 헤더와 같고 w는 천 헤더 원소 번호 또는
// ClothNoData)와 천 헤더 float4(정수값 float — 현재 천 결과 첫 quad, 이전 첫 quad, 섹션 첫 정점,
// 이전 stride quad 수)다. 그 섹션 dataIndex의 천 결과가 장면에 없으면 w = ClothNoData(skin만)이고
// 천 헤더는 0이다.
//
// 천 결과(SceneResources::clothVertices — R32Uint)는 섹션 정점마다 현재 ClothVertexCurrentQuads
// quad((P′.xyz, w_t), (X_c.xyz, 0), (Z_c.xyz, 0)), 움직였으면 그 뒤 이전 구간에 정점마다
// ClothVertexPreviousQuads quad((P′_prev.xyz, w_t_prev))다. 움직이지 않았으면 이전 첫 quad = 현재
// 첫 quad이고 이전 stride = ClothVertexCurrentQuads다. 렌더러가 ClothDeformJob마다 CS dispatch
// 하나로 쓴다.
//
// 시뮬레이션 자료(ClothSimData — RGBA32Float, CS만 읽음)는 작업마다 헤더 ClothSimHeaderElements
// 원소(clothToLocal 열 셋, (|worldScale|.xyz, blendWeight))와 시뮬레이션 정점마다
// ClothSimVertexElements 원소((위치, 0), (법선, 0))다.
//
// 사용 예(렌더러 장면 기록 — BuildSkinRecords 뒤):
//   ClothFrameData cloth(allocator);
//   if (BuildClothRecords(scene, meshes, frame, caps.limits.texelBufferElements, records, data,
//                         cloth)) {
//       const uint32 record = ClothSectionSkinRecord(cloth, records, row, section);
//   }
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

class RenderScene;
class RenderMeshTable;

// 천 섹션 레코드 묶음의 float4 수와 천 결과 없음 마커다.
inline constexpr uint32 ClothRecordElements = 2;
inline constexpr float ClothNoData = -1.0f;
// 천 결과 정점 하나의 quad(uint 4개) 수다(현재 위치·기저, 이전 위치).
inline constexpr uint32 ClothVertexCurrentQuads = 3;
inline constexpr uint32 ClothVertexPreviousQuads = 1;
inline constexpr uint32 ClothVertexQuadUints = 4;
// 시뮬레이션 자료의 작업 헤더·시뮬레이션 정점 하나의 float4 수다.
inline constexpr uint32 ClothSimHeaderElements = 4;
inline constexpr uint32 ClothSimVertexElements = 2;

// 천 변형 dispatch 하나다: 메시 mesh의 천 섹션 clothSection(RenderMesh::clothSections 번호) 정점
// vertexCount개마다 매핑 influenceCount개를 ClothSimData의 simFirst(작업 헤더 원소)부터 읽은
// 시뮬레이션 정점 simVertexCount개에 얹어 clothVertices의 outputFirst(uint 원소)부터 정점마다
// outputQuads quad를 쓴다(ClothVertexCurrentQuads면 현재 — 위치·기저, ClothVertexPreviousQuads면
// 이전 — 위치만).
struct ClothDeformJob {
    // 장면 행과 메시다(매핑 자료가 준비되지 않으면 렌더러가 그 섹션을 이번 프레임 그리지 않는다).
    uint32 row = 0;
    RenderMeshId mesh;
    uint32 clothSection = 0;
    uint32 vertexCount = 0;
    uint32 influenceCount = 0;
    uint32 simFirst = 0;
    uint32 simVertexCount = 0;
    uint32 outputFirst = 0;
    uint32 outputQuads = 0;
};

// 천 섹션 하나의 레코드 묶음이다(행·메시 section 번호 오름차순). record는 묶음 헤더 원소
// 번호다(렌더러가 작업을 쓰지 못하면 NoSkinRecord로 지운다 — 그 섹션은 그 프레임 그리지 않는다).
struct ClothSectionRecord {
    uint32 row = 0;
    uint32 section = 0;
    uint32 record = 0;
};

// 프레임의 천 자료다(시뮬레이션 자료 float, 작업 목록, 천 섹션 레코드, 천 결과 uint 원소 합).
struct ClothFrameData {
    explicit ClothFrameData(Allocator& allocator) noexcept
        : simData(allocator), jobs(allocator), records(allocator) {
    }

    Array<float> simData;
    Array<ClothDeformJob> jobs;
    Array<ClothSectionRecord> records;
    uint64 vertexElements = 0;
};

// scene의 살아 있는 skinned 행 가운데 skinRecords[행]이 NoSkinRecord가 아니고 메시에 천 섹션이 있는
// 행마다 천 섹션 묶음을 data(float — 원소마다 4개) 끝에 붙이고 cloth를 채운다. 천 결과가 있는
// 섹션은 현재 작업 하나와, 그 결과가 frame에 움직였으면(RenderScene::IsClothSlotMoving) 이전 작업
// 하나를 더 둔다(이전 시뮬레이션 값·이전 clothToLocal, 섞기 무게·world scale은 지금 값 — UE). data
// 원소 합, 시뮬레이션 자료 원소 합, 천 결과 uint 합이 maxElements(texelBufferElements)를 넘거나,
// float로 담는 번호(data 원소 합·천 결과 quad 수)가 2^24를 넘으면 Unsupported다(data는 부르기 전
// 크기로 되돌리고 cloth는 비운다 — 호출자가 알린다). 오류: 할당 실패, Unsupported.
ROCKS_RENDERER_API Result<void>
BuildClothRecords(const RenderScene& scene, const RenderMeshTable& meshes, uint64 frame,
                  uint64 maxElements, Span<const uint32> skinRecords, Array<float>& data,
                  ClothFrameData& cloth) noexcept;

// 그리기 하나(row의 메시 section)가 MeshDrawConstants::vertexInputRecord로 받을 레코드다: 천
// 섹션이면 그 묶음 헤더, 아니면 skinRecords[row]다. BuildClothRecords가 실패한
// 프레임(cloth.records가 빔)은 천 섹션도 skinRecords[row]를 돌려주고, 그 w는 천 헤더가 아니라 morph
// 머리다. 그래서 호출자는 그 프레임에 천 섹션 그리기를 건너뛰어야 한다(천 섹션인지는 메시
// clothSections로 안다).
ROCKS_RENDERER_API uint32 ClothSectionSkinRecord(const ClothFrameData& cloth,
                                                 Span<const uint32> skinRecords, uint32 row,
                                                 uint32 section) noexcept;

} // namespace rocks::render
