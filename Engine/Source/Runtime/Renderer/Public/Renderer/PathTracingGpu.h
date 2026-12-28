#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/PathTracing.h>
#include <Renderer/PathTracingDenoiser.h>
#include <Renderer/PathTracingVolumes.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RaySceneGpu.h>
#include <RendererShaders/PathTracingShaderParameters.h>

// 경로 추적의 pass들이다(Docs/Design/RayScene 10장). 표본 하나를 구해 이력에 섞고, 쌓은 그림을 장면
// 색과 깊이에 합친다. 하드웨어 광선 추적이 필요하다.
//
// 사용 예(RendererGpu::AddPathTracing):
//   const uint32 sample = render::AdvancePathTracingAccumulation(accumulation, state);
//   if (sample < state.settings.samplesPerPixel) {
//       auto traced = render::AddPathTracingPasses(frame, shaders, inputs);  // export해 이력에
//       담는다
//   }
//   render::AddPathTracingCompositePass(frame, shaders, composite);
namespace rocks::render {

struct RadiaHitLighting;
struct SceneGpuFrame;

// 광선의 길이(cm)다. 멀리 있는 것도 자르지 않는다.
inline constexpr float PathTracingRayLength = 1.0e9f;
// 하늘의 테이블이 갖는 가장 많은 단계다(한 변 1024칸 — 11.1.1절).
inline constexpr uint32 PathTracingMaxSkyLevels = 10;
// 적응 표본의 통계가 갖는 가장 많은 mip이다(11.4절).
inline constexpr uint32 PathTracingMaxStatsMips = 5;

// 열린 셰이더들이다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct PathTracingShaders {
    RadiaProbeShaderPass cameraRays;
    RadiaProbeShaderPass trace;
    // 볼륨을 지나는 광선 위에서 local 광원을 고른다(13.10절).
    RadiaProbeShaderPass segmentLights;
    RadiaProbeShaderPass shade;
    // 표면 아래를 걷는다(12.5절).
    RadiaProbeShaderPass subsurface;
    RadiaProbeShaderPass accumulate;
    // 카메라의 매질을 구한다(10.14.4절).
    RadiaProbeShaderPass startMediumTrace;
    RadiaProbeShaderPass startMediumGather;
    RadiaProbeShaderPass skyTable;
    RadiaProbeShaderPass statsReduce;
    FullscreenPixelShader composite;
    uint32 vertexEntry = NoShaderSetEntry;

    bool IsOpen() const noexcept {
        return cameraRays.shader.map != nullptr && trace.shader.map != nullptr &&
               segmentLights.shader.map != nullptr && shade.shader.map != nullptr &&
               subsurface.shader.map != nullptr && accumulate.shader.map != nullptr &&
               startMediumTrace.shader.map != nullptr && startMediumGather.shader.map != nullptr &&
               skyTable.shader.map != nullptr && statsReduce.shader.map != nullptr &&
               composite.IsOpen();
    }
};

// 이질 볼륨을 담은 격자의 버퍼다(R32Uint, 13.8절 — 만드는 쪽은 Renderer 47.5f절).
struct PathTracingVoxelGrid {
    GraphBufferView top;
    GraphBufferView indirection;
    GraphBufferView densest;
    GraphBufferView extinction;
    GraphBufferView scattering;
    GraphBufferView emission;
};

// 구름 머티리얼의 CS다(13.9절). 차례로 구름 맵 재기, 히트까지 볼륨 걷기, 빛에 구름의 그림자
// 곱하기.
enum class PathTracingCloudPass : uint8 {
    Map,
    Walk,
    Shadow
};
inline constexpr uint32 PathTracingCloudPassCount = 3;

struct PathTracingCloudRequest {
    PathTracingCloudPass pass = PathTracingCloudPass::Map;
    PathTracingCloudConstants constants{};
    // 볼륨의 자료와 격자, 통계, 광선의 쓰는 버퍼다. 그래프를 실행할 때까지 살아 있다.
    const PathTracingParameters* parameters = nullptr;
    // Map은 쓰는 view, 나머지는 읽는 view다(raw).
    GraphBufferView cloudMap;
    ComputeGroupCount groups;
};

// 구름 머티리얼의 CS를 부르는 것이다. 표본 하나의 pass를 넣는 동안만 부른다.
class PathTracingCloudSource {
public:
    // 오류: 할당·파이프라인·그래프 실패.
    virtual Result<void> AddPass(const SceneGpuFrame& frame,
                                 const PathTracingCloudRequest& request) noexcept = 0;

protected:
    ~PathTracingCloudSource() = default;
};

// view 하나의 표본 하나다(그래프 자원 — 같은 그래프의 것).
struct PathTracingInputs {
    // View, SkyLight, CloudShadowSampling을 묶은 것이다.
    const SharedConstantBindings* bindings = nullptr;
    RaySceneBinding scene;
    // 광원의 자료(RadiaLightUse::PathTracing)와 표면을 구하는 것이다. 간접광의 칸은 읽지 않는다.
    const RadiaHitLighting* lighting = nullptr;
    GraphTexture skyCube;
    // 하늘 cube의 면의 크기(텍셀)다. 하늘빛이 없으면 0이다.
    uint32 skyCubeSize = 0;
    IntVec2 renderSize;
    PathTracingSettings settings;
    // BuildPathGlassEnergy가 채운 테이블이다. PathTracingNeedsGlassEnergy가 참일 때만 읽는다. 이
    // 호출 동안만 살아 있으면 된다.
    Span<const uint32> glassEnergy;
    // 경로가 지나는 안개와 대기, 이질 볼륨이다(13장). grid는 volumes.heterogeneous가 참일 때만
    // 읽는다.
    PathTracingVolumes volumes;
    PathTracingVoxelGrid grid;
    // volumes.clouds가 참이면 있어야 한다.
    PathTracingCloudSource* clouds = nullptr;
    // 매질에서 산란한 빛에 곱하는 하늘빛의 배율이다(RenderSkyLightDesc의 같은 이름).
    float skyVolumetricScattering = 1.0f;
    // 이번에 구하는 표본의 번호다. 0이 아니면 이력이 있어야 한다.
    uint32 sample = 0;
    GraphTexture historyColor;
    GraphTexture historyBackground;
    // settings.adaptiveErrorThreshold가 0보다 클 때만 있다.
    GraphTexture historyStats;
    // 잡음 제거의 안내 그림도 쌓는다(11.5절). 그때만 뒤의 두 이력이 있다.
    bool guides = false;
    GraphTexture historyAlbedo;
    GraphTexture historyNormal;
    // 첫 표본이 구한 카메라의 매질이다. 그때 null이었으면 null이다.
    GraphBuffer historyMedium;
    // 첫 표본이 만든 하늘의 테이블과 그 단계 수다. 그때 없었으면 null이고 0이다.
    GraphBuffer historySkyTable;
    uint32 historySkyLevels = 0;
    // 첫 표본이 만든 구름 맵이다. 구름을 걷는 view의 이어지는 표본이면 있어야 한다.
    GraphBuffer historyCloudMap;
};

// 이번 표본까지의 그림이다. 배치는 PathTracingHistory와 같다.
struct PathTracingTargets {
    GraphTexture color;
    GraphTexture background;
    // 적응 표본의 통계다. 적응 표본이 아니면 null이다.
    GraphTexture stats;
    // 잡음 제거의 안내 그림 둘(색, world 법선)이다. PathTracingInputs::guides가 거짓이면 null이다.
    GraphTexture albedo;
    GraphTexture normal;
    // 카메라의 매질이다. 유리도 물도 없는 장면이면 null이다.
    GraphBuffer medium;
    // 하늘의 테이블과 그 단계 수다. 하늘을 광원처럼 고르지 않으면 null이고 0이다.
    GraphBuffer skyTable;
    uint32 skyLevels = 0;
    // 구름 맵이다. 구름을 걷지 않으면 null이다.
    GraphBuffer cloudMap;
};

struct PathTracingCompositeInputs {
    // View, SkyAtmosphere를 묶은 것이다.
    const SharedConstantBindings* bindings = nullptr;
    PathTracingTargets traced;
    // 잡음을 없앤 그림이다. null이면 쌓은 그림을 그대로 보인다.
    GraphTexture denoised;
    // 카메라의 공중 원근 볼륨이다. 대기가 없으면 빈 볼륨이다.
    GraphTexture aerialPerspective;
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// 셰이더를 연다. 집합에 없거나 장치가 받지 않으면 out을 닫힌 채 두고 성공이다. 오류: 자원 map 오류.
ROCKS_RENDERER_API Result<void> OpenPathTracing(Allocator& allocator, ShaderSet& shaders,
                                                const SharedConstantSlotTable& slots,
                                                PathTracingShaders& out) noexcept;

// 표면 아래로 들어간 빛을 걷게 하는가다. subsurfaces는 장면에 그런 구획이 있는가다(12.5절). 한 번도
// 튕기지 않는 경로는 나온 빛을 비추지 못하므로 걷지 않는다.
ROCKS_RENDERER_API bool PathTracingWalksBelowSurfaces(const PathTracingSettings& settings,
                                                      bool subsurfaces) noexcept;

// 거친 유리의 테이블(PathTracingInputs::glassEnergy)이 있어야 하는가다. 유리나 물의 구획이 있고
// 에너지 보존을 켰을 때다(12.6절).
ROCKS_RENDERER_API bool PathTracingNeedsGlassEnergy(const PathTracingSettings& settings,
                                                    const RaySceneBinding& scene) noexcept;

// 볼륨을 지나는 광선마다 그 위의 local 광원을 고르는 pass를 넣는가다(13.10절). 볼륨과 local 광원이
// 있고 설정을 켰을 때다.
ROCKS_RENDERER_API bool PathTracingSamplesSegmentLights(const PathTracingSettings& settings,
                                                        const PathTracingVolumes& volumes,
                                                        uint32 localLights) noexcept;

// 표본 하나에서 광선을 쏘고 비추기를 되풀이하는 수다. translucents와 subsurfaces는 장면에 반투명한
// 구획과 표면 아래로 빛이 드나드는 구획이 있는가다. 반투명하면 지나갈 여유를(10.13.2절), 걷는
// 장면이면 나온 자리를 비출 한 번을 더한다.
ROCKS_RENDERER_API uint32 PathTracingTraceCount(const PathTracingSettings& settings,
                                                bool translucents, bool subsurfaces) noexcept;

// 면의 크기가 cubeSize인 하늘의 테이블의 단계 수다(11.1.1절): 한 변이 면의 두 배가 되게 하고
// PathTracingMaxSkyLevels에서 멈춘다. 0이면 0이다.
ROCKS_RENDERER_API uint32 PathTracingSkyLevels(uint32 cubeSize) noexcept;
// 그 테이블의 마디 수다(뿌리부터 잎까지).
ROCKS_RENDERER_API uint32 PathTracingSkyNodes(uint32 levels) noexcept;

// 크기가 renderSize인 view의 통계가 갖는 mip 수다. 짧은 변이 1이 되거나 PathTracingMaxStatsMips에
// 이르면 멈춘다.
ROCKS_RENDERER_API uint32 PathTracingStatsMips(IntVec2 renderSize) noexcept;

// 한 번에 추적하는 줄의 수다. 광선마다의 기록이 bufferBytes를 넘지 않는 가장 큰 띠이고, 한 줄도
// 담지 못하면 0이다.
ROCKS_RENDERER_API uint32 PathTracingBandRows(IntVec2 renderSize, uint64 bufferBytes) noexcept;

// 여러 겹 표면의 closure를 고르는 난수의 씨다(12.4절). 표본, 추적, 띠의 첫 줄마다 다르고 0이
// 아니다.
ROCKS_RENDERER_API uint32 PathTracingClosureSeed(uint32 sample, uint32 trace,
                                                 uint32 firstRow) noexcept;

// 구름 맵의 크기(byte)다(13.9절).
ROCKS_RENDERER_API uint64 PathTracingCloudMapBytes(uint32 cells) noexcept;

// 표본 하나를 구해 이력에 섞는 pass들을 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더, 한 줄도
// 담지 못하는 크기면 InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<PathTracingTargets>
AddPathTracingPasses(const SceneGpuFrame& frame, const PathTracingShaders& shaders,
                     const PathTracingInputs& inputs) noexcept;

// 다 쌓은 그림의 잡음을 없애는 pass를 넣고 그 결과를 돌려준다(11.5절). 오류: 안내 그림이 없으면
// InvalidArgument, 할당 오류, denoiser가 돌려준 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddPathTracingDenoise(const SceneGpuFrame& frame,
                                                              PathTracingDenoiser& denoiser,
                                                              const PathTracingTargets& traced,
                                                              IntVec2 renderSize) noexcept;

// 쌓은 그림을 장면 색과 깊이에 합치는 pass를 넣는다. 아무것도 맞지 않은 픽셀은 그대로 둔다. 오류는
// 위와 같다.
ROCKS_RENDERER_API Result<void>
AddPathTracingCompositePass(const SceneGpuFrame& frame, const PathTracingShaders& shaders,
                            const PathTracingCompositeInputs& inputs) noexcept;

} // namespace rocks::render
