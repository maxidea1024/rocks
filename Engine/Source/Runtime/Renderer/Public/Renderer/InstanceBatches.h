#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderTerrainVirtualTexture.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/TerrainBatchSource.h>
#include <Renderer/TerrainDrawItem.h>
#include <Renderer/TranslucentCullInputs.h>
#include <Renderer/VisibleInstances.h>

// InstanceIndices 묶음이다(Docs/Design/Renderer 22.7절, 23.4절 개정 32). view·pass마다 가시 행의 그
// pass 그리기 항목을 키(메시, 컬 방향, 머티리얼, section)로 묶고 묶음마다 GPU 행 번호
// 목록(R32Uint)을 이어 붙인다. 묶음 순서는 (메시 index·generation, 컬 방향, 머티리얼
// index·generation, section), 묶음 안 순서는 장면 행 순이다. GPU 행이 없는(대기 중) 행은 그리지
// 않는다. 인스턴스 묶음 행(55.5절)은 보이는 chunk의 자리마다 GPU 행을 넣고, 음수 scale 자리는 컬
// 방향을 뒤집은 묶음으로 나눈다. 카메라가 LOD를 고른 묶음 행은 LOD마다 그 LOD의 항목으로 나눈다
// (55.6절). 목록 합계가 상한을 넘으면 넘는 부분을 자르고 그리지 못한 인스턴스
// 수를 돌려준다(렌더러가 Log Error).
//
// 사용 예(view마다, pass마다):
//   const render::DrawRows rows(visibleRows.View(), &visibleInstances);
//   auto undrawn = render::AppendInstanceBatches(scene, gpuScene, rows, MeshPass::PositionDepth,
//                                                limit, scratch, indices, batches);
namespace rocks::render {

class GpuScene;
class ParticleDrawTable;
class RenderScene;

// 렌더러는 view마다 depth·머티리얼 depth·base·velocity 묶음을 차례로 이어 붙이고 그림자 묶음은 모든
// view 뒤에 붙인다 — view의 항목 범위는 연속이다(GPU 간추리기의 계약, RendererGpu가 검사한다).
// InstanceIndices와 나란한 후보 목록 항목(27.4절)이다: 하위 비트는 그 view의 후보 번호(행 목록 순,
// 묶음 행은 그리는 인스턴스마다 하나 — CandidatesOfRow. occlusion 마커 번호), 상위 비트는 간추리기
// 묶음(depth prepass·머티리얼 depth는 P1·P2, velocity·base·반투명은 F) 소속이다. 소속 비트가 없는
// 항목(그림자 묶음)은 간추리지 않는다.
inline constexpr uint32 InstanceCandidateIndexBits = 28;
inline constexpr uint32 InstanceCandidateIndexMask = (1u << InstanceCandidateIndexBits) - 1u;
inline constexpr uint32 InstanceCandidateDepthGroup = 1u << InstanceCandidateIndexBits;
inline constexpr uint32 InstanceCandidateFinalGroup = 1u << (InstanceCandidateIndexBits + 1);
// 표지를 읽지 않고 뽑는 항목이다(27.10절). 소속 비트와 함께 쓴다.
inline constexpr uint32 InstanceCandidateAlwaysSelected = 1u << (InstanceCandidateIndexBits + 2);
// 소속 비트가 없는 묶음(간추리지 않는다 — 그림자·Wireframe·custom depth)이다.
inline constexpr uint32 InstanceCandidateUnculledGroup = 0;

// 묶음 하나다(메시 section 하나를 그린다 — instanceListOffset = offset).
// skinned가 아닌 묶음의 skinRow 값이다(38.5a절 RS12a).
inline constexpr uint32 NoSkinRow = 0xFFFF'FFFFu;
// 목록에 항목이 없는 입자 묶음의 listEntry 값이다.
inline constexpr uint32 NoBatchListEntry = 0xFFFF'FFFFu;
// 입자가 아닌 묶음의 particleDraw 값이다(53.13절 FU13).
inline constexpr uint32 NoParticleDraw = 0xFFFF'FFFFu;
// 입자 묶음의 section 값이다(입자는 섹션이 없다 — 집기도 섹션 없음을 쓴다, 49.10절).
inline constexpr uint32 NoBatchSection = 0xFFFF'FFFFu;

struct InstanceBatch {
    MeshPass pass = MeshPass::PositionDepth;
    RenderMeshId mesh;
    graphics::CullMode cull = graphics::CullMode::Back;
    // 머티리얼 pass(MaterialDepth·BasePass)의 section 머티리얼이다(위치 전용 pass는 null).
    RenderMaterialId material;
    uint32 section = 0;
    // indices 안 시작과 인스턴스 수다.
    uint32 offset = 0;
    uint32 count = 0;
    // base pass 묶음의 인스턴스가 decal을 받는가다(RenderInstanceNoDecals가 아님 — 묶음 키에
    // 들어가 수신이 다른 인스턴스는 나뉜다, 30.5절 RS7d0). 다른 pass는 늘 참이다.
    bool receivesDecals = true;
    // base pass 묶음의 인스턴스가 contact shadow를 드리우는가다(34.2절 RS10e1 —
    // RenderInstanceCastShadow ∧ RenderInstanceNoContactShadow 아님, 묶음 키에 들어간다). 다른
    // pass는 늘 거짓이다.
    bool castContactShadow = false;
    // base pass·물·반투명 묶음의 인스턴스가 holdout인가다(46.5절 HO2·46.8절 HO5·46.7절 HO4 —
    // RenderInstanceAlphaHoldout, base pass·물은 묶음 키에 들어가고 반투명은 인스턴스마다
    // 묶음이다). 다른 pass는 늘 거짓이다.
    bool alphaHoldout = false;
    // base pass 묶음의 인스턴스가 자기 전용 물체별 그림자를 받는가다(53.3절 —
    // RenderInstanceCastShadow ∧ RenderInstanceSelfShadowOnly, 묶음 키에 들어간다). 다른 pass는
    // 늘 거짓이다.
    bool selfShadowOnly = false;
    // skinned 인스턴스의 장면 행이다(38.5a절 RS12a — skinned는 인스턴스마다 묶음 하나, 정적은
    // NoSkinRow). 렌더러가 그 행의 skin 레코드를 그리기 상수로 묶는다.
    uint32 skinRow = NoSkinRow;
    // 스플라인 메시의 묶음이다(56.6절 — 묶음 키에 들어간다). SplineMesh 정점 입력으로 그린다.
    bool splineMesh = false;
    // 지형 묶음의 지형 테이블 행이다(45.2.12절 TNR1d2 — 지형이 아니면 NoTerrainRow). 있으면
    // mesh·section·skinRow·alphaHoldout·receivesDecals·castContactShadow는 읽지 않는다(지형 값은
    // TerrainRenderDesc다). 그리는 LOD와 LOD 블록 번호가 함께 있다. offset은 목록 자리(값은 GPU
    // Scene 행)이고 Volume 묶음만 읽는다 — 지형 셰이더는 instance 목록 대신 LOD 블록을 읽는다.
    uint32 terrainRow = NoTerrainRow;
    uint32 terrainLod = 0;
    uint32 terrainLodBlock = 0;
    // 삼각형 모서리만 그리는 지형 편집 덧그리기다(TerrainDrawItem::wireframe).
    bool terrainWireframe = false;
    // 가상 텍스처의 페이지에 그리는 지형의 높이를 정하는 곳이다(Docs/Design/VirtualTexture 6.4절).
    // 그 pass는 terrainLodBlock 대신 이 값과 terrainLod를 읽는다.
    RenderTerrainVirtualTextureHeight terrainHeight = RenderTerrainVirtualTextureHeight::Mesh;
    // 입자 그리기 번호(ParticleDrawTable — 53.13절 FU13)다. 있으면 메시가 null이고, count는 입자
    // 수, offset은 particleData 안 색인 목록의 첫 dword(없으면 ParticleIdentityIndices)다.
    uint32 particleDraw = NoParticleDraw;
    // 입자 묶음이 InstanceIndices에 둔 항목의 자리다(27.10절). 항목 하나가 입자 전부를 대신해 판정
    // 결과를 읽는다. 직접 그리는 pass의 입자는 항목이 없다. 입자가 아니면 읽지 않는다(항목이
    // offset부터 count개다).
    uint32 listEntry = NoBatchListEntry;
    // 투명·굴절·물 묶음의 카메라 → world bounds 중심(cm)이다. DOF view가 초점 뒤로 먼 AfterDOF
    // 반투명을 고를 때 읽는다(51.5.9절 PP2d). 다른 pass는 0이다.
    Vec3d cameraToBounds{};
    // custom depth 묶음의 스텐실 값과 쓰기 방식(51.9.5절 PP6b — 묶음 키에 들어간다)이다. 다른
    // pass는 기본값이다.
    uint8 customStencilValue = 0;
    RenderStencilMask customStencilMask = RenderStencilMask::Default;
    // base pass 묶음의 라이트맵 atlas와 UV 쌍 번호(30.6.3절 RS7e1 — 묶음 키에 들어간다)다. 다른
    // pass와 라이트맵이 없는 묶음은 null·0이다.
    RenderLightmapAtlasId lightmapAtlas = {};
    uint32 lightmapTexCoordPair = 0;
    // 편집 hit proxy 묶음의 LOD 번호 + 1이다(49.10절 — 묶음 키에 들어간다). 카메라가 LOD를 고르지
    // 않은 행과 다른 pass는 0이다.
    uint32 hitProxyLod = 0;
};

// 화면에서 너무 작은 인스턴스를 묶음에서 빼는 한도다(51.6.7절 PP3c — velocity pass, UE
// PrimitiveHasVelocityForView). world bounds 구의 화면 반경²(ComputeBoundsScreenRadiusSquared)이
// minScreenRadiusSquared보다 작은 행을 넣지 않는다.
struct InstanceScreenSizeLimit {
    Vec3d viewOrigin{};
    Mat4d viewToClip = Mat4d::Identity();
    float minScreenRadiusSquared = 0.0f;
};

// rows(오름차순 장면 행과 묶음의 그릴 부분)를 pass의 그리기 항목 키로 묶어 indices·batches 끝에
// 붙인다. maxIndices는 indices 전체 상한(texelBufferElements)이다. 성공 값은 상한 때문에 그리지
// 못한 인스턴스 수다(넘는 묶음은 들어가는 데까지 자른다). scratch는 정렬용 임시 목록을 할당한다.
// movingOnly면 HasInstanceVelocity인 행만 넣는다(velocity pass — 22.9절). 묶음에서 움직인 것이 일부
// 자리뿐이면 그 자리만이다. candidates가 있으면 indices에 붙인 항목마다 (후보 번호 |
// candidateGroup)을 나란히 붙인다(27.4절 — 둘의 길이가 같게 유지된다). sizeLimit이 있으면 화면에서
// 그보다 작은 행을 뺀다. hiddenFlags의 RenderInstanceFlag 하나라도 켠 행은 넣지 않는다(주 pass
// 묶음이 RenderInstanceNoMainPass를 준다 — Renderer 53.2절). particles가 있으면 Particles 행의
// 항목도 그 표의 색인으로 묶음을 만든다(그 표의 BeginView 뒤 — 없으면 입자 행은 빠진다).
// skippedSectionStates의 RenderSectionStateFlag 하나라도 켠 섹션의 항목은 넣지 않는다(선택 외곽선
// 묶음이 RenderSectionNotOutlined를 준다 — 49.10절). indirectMeshes면 DrawItems 대신
// RenderScene::IndirectDrawItems를 묶는다(카드 캡처와 voxel화 — 53.14.7절, pass는 BasePass이고
// skippedSectionStates는 0, rows.lods는 null이어야 한다). 오류: 할당 실패.
ROCKS_RENDERER_API Result<uint32>
AppendInstanceBatches(const RenderScene& scene, const GpuScene& gpuScene, const DrawRows& rows,
                      MeshPass pass, usize maxIndices, Allocator& scratch, Array<uint32>& indices,
                      Array<InstanceBatch>& batches, bool movingOnly = false,
                      Array<uint32>* candidates = nullptr, uint32 candidateGroup = 0,
                      const InstanceScreenSizeLimit* sizeLimit = nullptr, uint32 hiddenFlags = 0,
                      ParticleDrawTable* particles = nullptr, uint32 skippedSectionStates = 0,
                      bool indirectMeshes = false) noexcept;

// 투명 묶음을 붙인다(28.3절 RS5b): rows의 pass(Translucent·Distortion — 28.4절) 항목마다 묶음
// 하나(인스턴스 1 — 인스턴스 묶음 행은 자리 순서로 모두, 음수 scale 자리가 있으면 그 묶음이 뒤에
// 하나 더)를 정렬해 indices·batches 끝에 붙인다. 지형 항목(terrain — 같은 pass만)을 한
// 목록에 섞는다(45.2.12절 TNR1d2). 순서는 정렬 우선순위(TranslucencySortPriority) 오름차순 →
// 카메라(world cm)에서 world bounds 중심까지의 거리 + 거리 덧셈 값(지형은 0) 내림차순(UE
// SortByDistance) → 메시 먼저 → 행·section·항목 오름차순이다. candidates가 있으면 최종 묶음(F)
// 소속의 후보를 나란히 붙인다. cull이 없거나 판정할 수 없는 항목은 늘 뽑는다(27.10절). 입자는
// cull이 있을 때만 항목을 둔다. 성공 값은 상한(maxIndices) 때문에 그리지 못한 인스턴스 수다.
// hiddenFlags는 AppendInstanceBatches와 같고 particles도 같다. castersOnly면 그림자를 드리우는 입자
// 묶음과 메시 섹션만 붙인다(물체별 반투명 그림자). 오류: 할당 실패.
ROCKS_RENDERER_API Result<uint32> AppendTranslucentBatches(
    const RenderScene& scene, const GpuScene& gpuScene, const DrawRows& rows, MeshPass pass,
    const Vec3d& cameraLocation, usize maxIndices, Allocator& scratch, Array<uint32>& indices,
    Array<InstanceBatch>& batches, Array<uint32>* candidates = nullptr, uint32 hiddenFlags = 0,
    ParticleDrawTable* particles = nullptr, bool castersOnly = false,
    const TerrainBatchSource& terrain = {}, const TranslucentCullInputs& cull = {}) noexcept;

// velocity를 그릴 만큼 움직였는가다(현재·이전 local→world 행렬 성분 차의 최댓값 > 1e-4 — UE
// VelocityRendering.cpp:899–915, Renderer 22.9절). 이번 프레임에 pose가 바뀐 skinned 행도
// 움직인다(RenderScene::IsSkinMoving — 38.5b절 RS12b). Particles 행은 늘 움직인다(입자마다 속도가
// 있다 — UE bAlwaysHasVelocity, 53.13절). 인스턴스 묶음은 자리 하나라도 움직였으면 참이다.
ROCKS_RENDERER_API bool IsInstanceMoving(const RenderScene& scene, uint32 row) noexcept;

// velocity를 쓰는 행인가다(53.5절 — UE PrimitiveHasVelocityForFrame): 움직였거나, 켜진 WPO가 있고
// 그 인스턴스가 WPO velocity를 끄지 않았다. WPO는 물체가 서 있어도 정점을 움직일 수 있다.
// movingOnly 묶음이 이 행만 넣는다.
ROCKS_RENDERER_API bool HasInstanceVelocity(const RenderScene& scene, uint32 row) noexcept;

// velocity를 쓰는 행 가운데 모든 인스턴스가 쓰는가다. 거짓이면 묶음의 움직인 자리만 쓴다
// (RenderInstanceGroup::MovingMask).
ROCKS_RENDERER_API bool EveryInstanceHasVelocity(const RenderScene& scene, uint32 row) noexcept;

// IsInstanceMoving의 허용 오차다.
inline constexpr double VelocityMoveTolerance = 1e-4;

// 장면 행의 LOD 하나의 그림자 그리기다. row, upright, mirrored, lod는 부르는 쪽이 준다: 그 LOD로
// 그리는 인스턴스 가운데 행의 컬 방향 그대로 그릴 수와 뒤집어 그릴 수(RowInstances), LOD의
// 순번(RenderScene::LodDrawItems)이다. 나머지는 lists의 범위다.
struct ShadowRowDraws {
    uint32 row = 0;
    uint32 upright = 0;
    uint32 mirrored = 0;
    uint32 lod = 0;
    ElementRange uprightDraws;
    ElementRange mirroredDraws;
};

// rows((장면 행, LOD)가 서로 다르다)의 그림자 그리기를 AppendInstanceBatches와 같은 키로 묶는다.
// 인스턴스 목록은 만들지 않는다: 인스턴스마다 어느 그리기에 드는지만 행의 목록으로 답하고, 자리는
// GPU가 정한다(Docs/Design/VirtualShadows 5.5절). draws의 offset과 count는 0이다. ShadowDepth
// 그리기가 ShadowMaterial보다 앞이다. 입자 행은 빈 목록이다. draws와 lists는 비우고 채운다.
//
// 사용 예:
//   ShadowRowDraws row{sceneRow, uprightCount, mirroredCount, lodOrder};
//   (void)BuildShadowRowDraws(scene, Span<ShadowRowDraws>(&row, 1), scratch, draws, lists);
//   // 뒤집히지 않은 인스턴스는 lists[row.uprightDraws.first ...]의 그리기에 모두 든다.
//
// 오류: 할당 실패(결과를 쓰지 않는다).
ROCKS_RENDERER_API Result<void> BuildShadowRowDraws(const RenderScene& scene,
                                                    Span<ShadowRowDraws> rows, Allocator& scratch,
                                                    Array<InstanceBatch>& draws,
                                                    Array<uint32>& lists) noexcept;

// 입자 물체(Particles 행) 하나의 그림자 그리기를 draws 끝에, 그 번호를 lists 끝에 붙이고 lists의
// 범위를 돌려준다. BuildShadowRowDraws가 빈 목록으로 둔 행에 쓴다. 앞에
// particles.BeginView(그림자를 보는 화면)를 부른다. 그리기의 count는 그릴 입자(ribbon은 구간의
// 나눔) 수이고 offset은 색인 목록의 시작이다. 그릴 입자가 없으면 빠진다. 오류: 할당 실패.
//
// 사용 예:
//   particles.BeginView(ShadowParticleSortView(view));
//   auto range = AppendParticleShadowDraws(scene, particles, row, draws, lists);
ROCKS_RENDERER_API Result<ElementRange>
AppendParticleShadowDraws(const RenderScene& scene, ParticleDrawTable& particles, uint32 row,
                          Array<InstanceBatch>& draws, Array<uint32>& lists) noexcept;

} // namespace rocks::render
