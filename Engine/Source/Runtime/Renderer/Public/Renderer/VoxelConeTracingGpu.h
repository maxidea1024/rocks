#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Core/Containers/Array.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TerrainVoxelDraw.h>
#include <Renderer/TerrainVoxelPatch.h>
#include <Renderer/TerrainVoxelTracker.h>
#include <Renderer/VisibleInstances.h>
#include <Renderer/VoxelClipmap.h>
#include <Renderer/VoxelClusters.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/VoxelGroupTracker.h>
#include <Renderer/VoxelRelightQueue.h>
#include <Renderer/VoxelRowMotion.h>
#include <Renderer/VoxelRowTracker.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::graphics {
class Device;
}

// VoxelConeTracing voxel화의 그래프 쪽이다(Docs/Design/Renderer 36.5절 VC2b). 엔진 셰이더
// VoxelClearBrickCompute(brick 16³을 0으로)와 VoxelizeOpacityCompute(삼각형마다 brick voxel
// 상자와의 분리축 판정 — 겹치면 opacity 1)를 brick atlas(RGBA8 3D storage)에 넣는다. RendererGpu가
// VoxelConeTracing을 요청한 view의 clipmap 갱신 페이지마다 부른다.
//
// 사용 예(엔진 집합을 열 때 한 번, 프레임마다 clear pass 하나와 voxel화 pass 하나):
//   render::VoxelizeShaders shaders;
//   (void)render::OpenVoxelize(allocator, engineSet, shaders);
//   render::AddVoxelClearBricksPass(graph, cache, engineSet, shaders, atlas, origins, &failures);
//   render::AddVoxelizeOpacityPass(graph, cache, engineSet, shaders, atlas, sections, instances,
//                                  &failures);
namespace rocks::render {

// brick atlas(r = opacity — 36.2절)와 페이지 표(brick 번호 또는 VoxelNoBrick)의 형식이다.
inline constexpr graphics::PixelFormat VoxelBrickAtlasFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat VoxelPageTableFormat = graphics::PixelFormat::R32Uint;
// 재질 atlas 셋(36.4b절 VC4a — 같은 pool 배치·brick 번호): albedo(rgb, a = opacity)·법선(xyz × 0.5
// + 0.5, a = 방향 있음)·emissive와 slice 대상(가산 합) 형식이다.
inline constexpr uint32 VoxelMaterialAtlasCount = 3;
inline constexpr uint32 VoxelAlbedoAtlas = 0;
inline constexpr uint32 VoxelNormalAtlas = 1;
inline constexpr uint32 VoxelEmissiveAtlas = 2;
inline constexpr graphics::PixelFormat VoxelMaterialAtlasFormats[VoxelMaterialAtlasCount] = {
    graphics::PixelFormat::RGBA8Unorm, graphics::PixelFormat::RGBA8Unorm,
    graphics::PixelFormat::RGBA16Float};
inline constexpr graphics::PixelFormat VoxelSliceFormat = graphics::PixelFormat::RGBA16Float;
// radiance atlas(36.4b절 VC4b — rgb radiance, a = opacity)다.
inline constexpr graphics::PixelFormat VoxelRadianceFormat = graphics::PixelFormat::RGBA16Float;
// slice 대상 한 변의 타일 수(slice 16개 — 열)와 갱신 하나의 타일 행 수(축 셋)다.
inline constexpr uint32 VoxelSliceRowsPerUpdate = 3;
// 재질 slice에서 voxel 하나가 갖는 한 변의 픽셀 수다(셰이더 VoxelGatherSampleSide — 36.10절). 한
// 점만 보면 voxel보다 가는 발광 띠가 표본 자리에 따라 통째로 사라진다.
inline constexpr uint32 VoxelSliceSampleSide = 4;
// slice 타일 하나의 한 변(픽셀)이다.
inline constexpr uint32 VoxelSliceTileSize = VoxelBrickSize * VoxelSliceSampleSide;

// 열린 voxel화 CS 둘(clear·opacity)이다.
struct VoxelizeShaders {
    static constexpr uint32 Count = 2;
    uint32 entries[Count] = {NoShaderSetEntry, NoShaderSetEntry};
    UniquePtr<ShaderResourceMap> resources[Count];
};

// 인스턴스 하나의 local → brick voxel 행렬 세 행이다(셰이더가 읽는 배치 —
// ComputeVoxelLocalToVoxel을 float로 바꾼 값).
struct VoxelizeInstance {
    shader::ShaderFloat4 rows[3];
};

// voxel화할 메시 section 하나 × 페이지 하나다(그래프 버퍼는 같은 그래프의 import 메시 버퍼 —
// MeshBufferReadUsage). 그 페이지의 같은 장면 행 인스턴스를 모두 담는다.
struct VoxelizeSection {
    GraphBuffer vertices;
    GraphBuffer indices;
    // 위치 stream(float3)의 byte offset·stride와 index 버퍼 byte offset·index 크기(2·4)다.
    uint64 positionOffset = 0;
    uint32 positionStride = 0;
    uint64 indexOffset = 0;
    uint32 indexBytes = 2;
    // section의 첫 index와 삼각형 수다.
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;
    // AddVoxelizeOpacityPass에 준 인스턴스 목록에서 이 section이 그리는 구간이다.
    uint32 firstInstance = 0;
    uint32 instanceCount = 0;
    // atlas 안 brick 원점이다.
    IntVec3 brickOrigin;
};

// VoxelConeTracing을 요청한 view 하나의 렌더러 상태다(36.5절 VC2b — RendererGpu가 장면마다 둔다).
// atlas·페이지 표는 export handle이다(다음 프레임에 import해 이어 쓴다).
struct VoxelConeTracingViewState {
    explicit VoxelConeTracingViewState(Allocator& allocator) noexcept
        : clipmap(allocator), rows(allocator), motion(allocator), groups(allocator),
          waitingRows(allocator), updates(allocator), occupants(allocator),
          excludedGroups(allocator), pageRows(allocator), pageInstances(allocator),
          clusterHits(allocator), sections(allocator), instances(allocator), origins(allocator),
          injectedLights(allocator), injectedLightRows(allocator), relight(allocator),
          terrain(allocator), terrainReady(allocator), terrainPatches(allocator),
          terrainDraws(allocator) {
    }

    ViewId view;
    VoxelConeTracingSettings settings;
    // 정적·동적 두 층의 페이지 상태와 갱신 순서(36.7.3절 VC8c)다.
    VoxelClipmap clipmap;
    RenderHandle atlas;
    RenderHandle pageTable;
    // 재질 atlas 셋(36.4b절 VC4a — 머티리얼 집합과 모으기 셰이더가 있을 때만, 아니면 null)이다.
    RenderHandle materialAtlases[VoxelMaterialAtlasCount];
    // radiance atlas다. [0]은 직접광 주입 R₀, [k]는 전파 k번 뒤의 Rₖ다(36.4c절 VC5). 모두 바뀐
    // brick만 다시 써서 이어 쓴다(36.7.7절). 추적은 마지막 것(radianceStages − 1)을 읽는다.
    RenderHandle radianceAtlases[VoxelMaxBounces];
    uint32 radianceStages = 0;
    // 이번 프레임 clipmap 갱신에 쓴 카메라 위치(translated world 원점 — 주입·추적이 같이 쓴다)다.
    Vec3d camera;
    // 시간 필터 history(36.4e절 VC7b — 직전 프레임 irradiance(rgb, a = V)·반사·device Z export
    // handle, 없으면 null)와 그 extent·view 사각형·모드, history를 이어 쓴 프레임 수(회전 kernel
    // n)다.
    RenderHandle historyLighting;
    RenderHandle historySpecular;
    RenderHandle historyDepth;
    IntVec2 historyExtent;
    IntVec2 historyRectMin;
    IntVec2 historyRectSize;
    uint32 historyMode = 0;
    // history가 반 해상도 추적 결과인가다(36.7.6절 VC8d).
    bool historyHalf = false;
    uint32 temporalFrame = 0;
    // history를 쓴 장면 적용 프레임(seenSceneFrame — 바로 다음 프레임만 이어 쓴다, 그 사이 voxel
    // AO를 건너뛴 프레임이 있으면 끊는다)이다.
    uint64 historyFrame = 0;
    // 행의 지난 자세다(움직임 문턱 — 36.7.3절 VC8c).
    VoxelRowTracker rows;
    // 너무 빨라 voxel로 만들지 않는 행을 가른다(36.8절).
    VoxelRowMotion motion;
    // 인스턴스 묶음의 점유·바뀜이다(55.5절 RSI3a).
    VoxelGroupTracker groups;
    // 마지막으로 본 장면 적용 프레임(RenderScene::LastFrame)이다.
    uint64 seenSceneFrame = 0;
    // 마지막으로 본 머티리얼 표 revision(RenderMaterialTable::Revision)이다.
    uint64 seenMaterialRevision = 0;
    uint64 seenCollectionRevision = 0;
    // GPU 행이 없어 재질 voxel에서 빠진 행이다. 행을 받으면 그 행이 닿는 페이지를 한 번 다시
    // 만든다.
    struct WaitingRow {
        uint32 row = 0;
        uint32 generation = 0;
    };

    Array<WaitingRow> waitingRows;
    // 지난 프레임의 작업을 다 넣지 못했는가다(할당이나 그래프 실패). 고른 페이지를 만들지 못했을 수
    // 있어 처음부터 다시 만든다.
    bool incomplete = false;
    // 이번 프레임에 voxel화한 페이지와 opacity voxel화 구간 수(페이지마다 겹친 삼각형 묶음 구간 ×
    // 인스턴스 — 36.7.2절 VC8b)다.
    Array<VoxelPageUpdate> updates;
    uint64 sectionCount = 0;
    // 이번 그래프의 atlas·페이지 표다(voxel AO가 읽는다 — atlas는 점유가 없으면 null, 다른 그래프의
    // 값은 프레임 시작에 지운다).
    GraphTexture frameAtlas;
    GraphTexture framePageTable;
    GraphTexture frameMaterial[VoxelMaterialAtlasCount];
    GraphTexture frameRadiance;
    // 프레임마다 다시 쓰는 작업 목록이다.
    Array<VoxelOccupant> occupants;
    // 너무 빨라 이번에 넣지 않는 인스턴스 묶음의 행이다(36.8절).
    Array<uint32> excludedGroups;
    Array<uint32> pageRows;
    VisibleInstances pageInstances;
    Array<VoxelClusterHit> clusterHits;
    Array<VoxelizeSection> sections;
    Array<VoxelizeInstance> instances;
    Array<IntVec3> origins;
    // 직접 주입을 이어 쓰는 상태다(43.5a절 BW1): 마지막 주입의 광원 목록, radiance
    // atlas가 맞는 단계 비트, 마지막 프레임에 다시 주입한 단계 비트(시험·진단)다.
    Array<VoxelInjectLight> injectedLights;
    // injectedLights의 광원 표 행 번호다(바뀐 광원만 다시 주입하려고 짝짓는다 — 36.7.7절).
    Array<uint32> injectedLightRows;
    uint32 validRadianceLevels = 0;
    uint32 injectedLevels = 0;
    // 시간 분할 재조명(36.6b절 BW5b): 대기 표, 대기 표에 아직 넣지 않은 바뀐 단계 비트, 마지막
    // 프레임에 주입한 brick 수(진단)다.
    VoxelRelightQueue relight;
    uint32 relightLevels = 0;
    // 전파가 있을 때 대기 표가 빈 뒤 모든 brick을 다시 주입할 횟수다(이웃의 앞 단계 값이 늦게 바뀐
    // 몫을 따라잡는다 — 36.7.7절).
    uint32 relightRounds = 0;
    uint32 injectedBricks = 0;
    // 6방향 radiance·opacity(36.6d절 BW5d — 단계 홀짝 텍스처 export handle, 이번 그래프 값, 마지막
    // 축소의 창 원점)다.
    RenderHandle directionalOdd;
    RenderHandle directionalEven;
    GraphTexture frameDirectionalOdd;
    GraphTexture frameDirectionalEven;
    IntVec3 directionalWindows[VoxelMaxLevels];
    // voxel 전용 태양 그림자(36.6e절 BW5e): 마지막 주입의 켬 여부, 장면 무효화 값, 단계별 world
    // 자료(바뀐 단계를 고른다 — 행렬·해상도)다.
    bool sunActive = false;
    uint64 sunInvalidation = 0;
    VoxelSunLevel sunWorld[VoxelMaxLevels];
    // 지형의 점유·바뀜(45.2.12절 TNR1d3b)과 행마다 그릴 자료가 준비됐는가(레코드가 있고 heightmap이
    // Ready)다.
    TerrainVoxelTracker terrain;
    Array<uint8> terrainReady;
    // 태양 그림자 맵을 다시 읽어야 할 만큼 지형이 바뀌었는가다(준비된 행이 달라짐·표면이나 머티리얼
    // 구조가 바뀜 — 45.2.12절 TNR1d3c). 주입이 읽고 지운다.
    bool terrainShadowChanged = false;
    // 프레임마다 다시 쓰는 작업 목록이다(TNR1d3c — 갱신 페이지와 겹친 지형 조각).
    Array<TerrainVoxelPatch> terrainPatches;
    Array<TerrainVoxelDraw> terrainDraws;
};

// 열린 재질 모으기 CS다(36.4b절 VC4a).
struct VoxelGatherShaders {
    uint32 entry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> resources;
};

// 재질 atlas 하나의 텍스처 기술이다(3D pool³, Storage).
ROCKS_RENDERER_API graphics::TextureDesc
VoxelMaterialAtlasDesc(const VoxelConeTracingSettings& settings, uint32 index) noexcept;

// 엔진 집합에서 재질 모으기 CS를 연다. 실패: 셰이더가 없음(옛 쿠킹) NotFound — 로그 없음, 자원
// 지도를 만들 수 없음 — Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenVoxelGather(Allocator& allocator, ShaderSet& shaders,
                                                VoxelGatherShaders& out) noexcept;

// 재질 모으기 pass 하나를 넣는다(갱신 u마다 dispatch — brick 원점 brickOrigins[u], slice 대상 행
// 3u·3u + 1·3u + 2). slices는 VoxelizeMaterial MRT 셋, opacity는 brick atlas, materials는 재질
// atlas 셋이다. 실패: 열리지 않음·빈 목록 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddVoxelGatherMaterialPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const VoxelGatherShaders& opened, const GraphTexture (&slices)[3],
                           GraphTexture opacity,
                           const GraphTexture (&materials)[VoxelMaterialAtlasCount],
                           Span<const IntVec3> brickOrigins, uint32* bindFailures) noexcept;

// 열린 직접광 주입 CS다(36.4b절 VC4b).
struct VoxelInjectShaders {
    uint32 entry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> resources;
    // bounce 전파 CS(36.4c절 VC5 — 같은 원문, 없으면 NoShaderSetEntry)다.
    uint32 bounceEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> bounceResources;
};

// 주입할 brick 하나다(단계·world 페이지·atlas brick 번호).
struct VoxelInjectBrick {
    uint32 level = 0;
    IntVec3 page;
    uint32 brick = 0;
};

// 주입 pass 입력이다(그래프 자원 — 같은 그래프의 것).
struct VoxelInjectInputs {
    // 부분 갱신 대상이다. null이면 새 atlas를 만든다.
    GraphTexture destination;
    GraphTexture opacity;
    GraphTexture materials[VoxelMaterialAtlasCount];
    GraphTexture pageTable;
    const VoxelClipmap* clipmap = nullptr;
    VoxelConeTracingSettings settings;
    // translated world 원점(world)이다.
    Vec3d camera;
    Span<const VoxelInjectLight> lights;
    Span<const VoxelInjectBrick> bricks;
    uint32* bindFailures = nullptr;
    // bounce 전파(36.4c절 VC5)면 직접 주입 radiance R₀와 직전 radiance를 준다(주입이면 null).
    GraphTexture directRadiance;
    GraphTexture previousRadiance;
    // voxel 전용 태양 그림자(36.6e절 BW5e): 장면 그림자 atlas(없어도 1×1 대체 — 늘 묶는다),
    // 단계마다 자료(camera 기준 translated — 비었거나 resolution 0이면 그 단계 맵 없음), 광원
    // 목록의 태양 번호다.
    GraphTexture sunDepth;
    Span<const VoxelSunLevel> sunLevels;
    uint32 sunLightIndex = 0;
};

// 엔진 집합에서 직접광 주입 CS를 연다. 실패: 셰이더가 없음 NotFound — 로그 없음, 자원 지도 실패 —
// Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenVoxelInject(Allocator& allocator, ShaderSet& shaders,
                                                VoxelInjectShaders& out) noexcept;

// 직접광 주입 pass를 넣고 radiance atlas(RGBA16Float 3D pool³ — 넘긴 brick만 쓴다)를 돌려준다.
// 실패: 열리지 않음·빈 brick 목록 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddVoxelInjectLightPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const VoxelInjectShaders& opened, const VoxelInjectInputs& inputs) noexcept;

// 열린 voxel AO CS다(36.4a절 VC3b).
struct VoxelAmbientOcclusionShaders {
    uint32 entry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resources;
    // 반 해상도 결과를 키우는 CS(36.7.6절 VC8d)다. 없으면(옛 쿠킹) 화면 해상도로 추적한다.
    uint32 upsampleEntry = NoShaderSetEntry;
    SharedConstantSlotMap upsampleSlotMap;
    UniquePtr<ShaderResourceMap> upsampleResources;
};

// voxel AO pass 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct VoxelAmbientOcclusionInputs {
    // 장면 깊이(reversed-Z), GBuffer A(null이면 깊이 재구성 법선 — Forward+), 흰 1×1(쓰지 않는
    // 자리), 입력 화면 AO(SSAO·GTAO 결과 또는 흰 1×1)다.
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture white;
    GraphTexture inputOcclusion;
    // brick atlas(null이면 점유 없음 — 1×1×1 빈 자리를 묶는다)와 페이지 표다.
    GraphTexture atlas;
    GraphTexture pageTable;
    // radiance atlas(36.4b절 VC4c — null이거나 traceRadiance가 거짓이면 irradiance는 0)다.
    GraphTexture radiance;
    bool traceRadiance = false;
    // 반사 cone(36.4d절 VC6 — Deferred 모드 2: GBuffer B roughness)이다.
    GraphTexture gbufferB;
    bool traceSpecular = false;
    // 반투명 GI 볼륨(36.4e절 VC7a — radiance를 추적할 때만, 같은 CS의 볼륨 모드 dispatch)이다.
    bool translucencyVolume = false;
    // 시간 필터(36.4e절 VC7b): 고리 방위 회전각(rad — 끄면 0), history와 섞는가, 현재 jitter 없는
    // clip → 직전 clip, 직전 irradiance(rgb, a = V)·반사·device Z와 그 view 사각형이다. temporal이
    // 거짓이면 history는 읽지 않는다(null 허용).
    double rotation = 0.0;
    bool temporal = false;
    Mat4d clipToPrevClip;
    GraphTexture historyLighting;
    GraphTexture historySpecular;
    GraphTexture historyDepth;
    IntVec2 historyRectMin;
    IntVec2 historyRectSize;
    // 장면 velocity다(36.8절). null이면 카메라 이동만으로 history 자리를 찾는다.
    GraphTexture velocity;
    // 반 해상도 추적(36.7.6절 VC8d)과 texel이 대표로 추적하는 픽셀의 2×2 안 자리다. 켜면 history도
    // 반 크기다(historyRect*는 화면 크기 그대로 넘긴다).
    bool halfResolution = false;
    IntVec2 traceJitter;
    // 6방향 표본(36.6d절 BW5d — 켬이면 홀짝 방향 텍스처를 읽는다)이다.
    bool directional = false;
    GraphTexture directionalOdd;
    GraphTexture directionalEven;
    // clipmap(창 원점)과 설정, view 카메라 위치(translated world 원점)다.
    const VoxelClipmap* clipmap = nullptr;
    VoxelConeTracingSettings settings;
    Vec3d cameraLocation;
    // 장면 extent와 view 사각형이다.
    IntVec2 extent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View 상수가 묶인 공유 상수 묶음과 묶기 실패 수(그래프 실행 동안 살아 있어야 한다)다.
    const SharedConstantBindings* bindings = nullptr;
    uint32* bindFailures = nullptr;
};

// 열린 6방향 축소 CS다(36.6d절 BW5d).
struct VoxelReduceShaders {
    uint32 entry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> resources;
};

// 6방향 축소 pass 입력이다(그래프 자원 — 같은 그래프의 것): opacity atlas·페이지 표·radiance atlas,
// clipmap·설정·카메라(translated world 원점), 쓸 홀짝 방향 텍스처(VoxelDirectionalDesc)다.
struct VoxelReduceInputs {
    GraphTexture opacity;
    GraphTexture pageTable;
    GraphTexture radiance;
    const VoxelClipmap* clipmap = nullptr;
    VoxelConeTracingSettings settings;
    Vec3d camera;
    GraphTexture odd;
    GraphTexture even;
    uint32* bindFailures = nullptr;
};

// 방향 텍스처 기술이다(RGBA16Float 3D S × S × (S × 6 × slab 수 — 홀수 단계 단계 수 ÷ 2, 짝수 단계
// (단계 수 − 1) ÷ 2, 최소 1), Storage).
ROCKS_RENDERER_API graphics::TextureDesc
VoxelDirectionalDesc(const VoxelConeTracingSettings& settings, bool odd) noexcept;

// 엔진 집합에서 축소 CS를 연다. 실패: 셰이더가 없음(옛 쿠킹) NotFound — 로그 없음, 자원 지도 실패 —
// Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenVoxelReduce(Allocator& allocator, ShaderSet& shaders,
                                                VoxelReduceShaders& out) noexcept;

// 단계 1부터 단계마다 축소 dispatch를 넣는다. 실패: 열리지 않음·입력 없음·단계 1개
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddVoxelReduceDirectionalPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                const VoxelReduceShaders& opened,
                                const VoxelReduceInputs& inputs) noexcept;

// voxel AO의 단계 표 값이다(단계마다 float4 둘 — (창 최소 translated world, voxel 크기), (창 원점
// mod P, 페이지 크기)). 창 위치는 double로 카메라 기준을 만든 뒤 float로 반올림한다. out 크기는
// 단계 × 2 × 4다. 오류: 크기가 다르면 false.
ROCKS_RENDERER_API bool FillVoxelLevelTable(const VoxelClipmap& clipmap,
                                            const Vec3d& cameraLocation, Span<float> out) noexcept;

// 엔진 집합에서 voxel AO CS를 연다. 실패: 셰이더가 없음(옛 쿠킹) NotFound — 로그 없음, 공유 상수·
// 자원 지도를 만들 수 없음 — Log Error와 그 오류.
ROCKS_RENDERER_API Result<void>
OpenVoxelAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                          const SharedConstantSlotTable& slots,
                          VoxelAmbientOcclusionShaders& out) noexcept;

// voxel AO pass 출력이다: 화면 AO(RGBA8 R, 장면 extent — Storage·RenderTarget)와 화면 확산
// irradiance(RGBA16Float, 장면 extent — 36.4b절 VC4c, radiance를 추적하지 않으면 0)다. view
// 사각형만 쓴다.
struct VoxelAmbientOcclusionOutputs {
    GraphTexture occlusion;
    GraphTexture irradiance;
    // 화면 반사(RGBA16Float premultiplied — 36.4d절 VC6, 추적하지 않으면 0)다.
    GraphTexture specular;
    // 반투명 GI 볼륨(RGBA16Float 2D — 폭 격자 X × 26, 높이 격자 Y, 36.4e절 VC7a)이다. 만들지 않으면
    // null이다.
    GraphTexture translucencyVolume;
    // 다음 프레임 history(36.4e절 VC7b)다: 추적한 irradiance(rgb, a = V)·반사·device Z(R32Float).
    // 화면 해상도로 추적하면 앞의 둘은 irradiance·specular와 같은 텍스처이고, 반 해상도면 반
    // 크기다.
    GraphTexture historyLighting;
    GraphTexture historySpecular;
    GraphTexture depth;
};

// 화면 irradiance 자리의 1×1 검은 텍스처(RGBA16Float — VoxelConeTracing 모드 ≥ 1이 아닌 view, 투명·
// 물)를 만든다.
ROCKS_RENDERER_API Result<GraphTexture> CreateVoxelIrradianceBlack(RenderGraph& graph) noexcept;

// voxel AO pass를 넣는다. 실패: 열리지 않음·입력 없음 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<VoxelAmbientOcclusionOutputs>
AddVoxelAmbientOcclusionPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const VoxelAmbientOcclusionShaders& opened,
                             const VoxelAmbientOcclusionInputs& inputs) noexcept;

// 장치가 voxel화 자원을 갖췄는가다(compute, RGBA8 storage 쓰기·표본, R32Uint 표본 — 36.2절 요구
// 능력).
ROCKS_RENDERER_API bool VoxelConeTracingDeviceSupported(const graphics::Device& device) noexcept;

// brick atlas(3D pool³, Storage — 읽기 포함)와 페이지 표(3D P × P × (P × 단계), Sampled — 업로드)의
// 텍스처 기술이다.
ROCKS_RENDERER_API graphics::TextureDesc
VoxelBrickAtlasDesc(const VoxelConeTracingSettings& settings) noexcept;
ROCKS_RENDERER_API graphics::TextureDesc
VoxelPageTableDesc(const VoxelConeTracingSettings& settings) noexcept;

// 엔진 집합에서 voxel화 CS 둘을 연다. 실패: 셰이더가 없음(옛 쿠킹) NotFound — 로그 없음(쓰는
// 자리가 Error 한 번), 자원 지도를 만들 수 없음 — Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenVoxelize(Allocator& allocator, ShaderSet& shaders,
                                             VoxelizeShaders& out) noexcept;

// brick들(atlas 원점 texel)을 0으로 지우는 compute pass 하나를 넣는다(brick마다 dispatch 하나 —
// 서로 겹치지 않는다). bindFailures는 묶기 실패 수(그래프 수명 — 첫 실패만 Error)다. 실패: 열리지
// 않음·빈 목록 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddVoxelClearBricksPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const VoxelizeShaders& opened, GraphTexture atlas,
                        Span<const IntVec3> brickOrigins, uint32* bindFailures) noexcept;

// section들을 voxel화하는 compute pass 하나를 넣는다. section마다 dispatch 하나가 그 인스턴스를
// 모두 그린다(인스턴스 × 삼각형 64개씩 한 그룹, 그룹 수가 축 한도를 넘으면 나눈다). 모두 같은
// 값(opacity 1)만 쓰므로 dispatch 순서와 겹침은 결과를 바꾸지 않는다. 실패: 열리지 않음·빈
// 목록·index 크기 2·4 밖·위치 stride 12 미만·instances 밖을 가리키는 section InvalidArgument,
// 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddVoxelizeOpacityPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const VoxelizeShaders& opened, GraphTexture atlas,
                       Span<const VoxelizeSection> sections, Span<const VoxelizeInstance> instances,
                       uint32* bindFailures) noexcept;

} // namespace rocks::render
