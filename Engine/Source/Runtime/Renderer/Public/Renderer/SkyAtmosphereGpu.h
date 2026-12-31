#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/AlphaHoldout.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VolumetricCloudShadow.h>

// sky atmosphere의 그래프 쪽이다(Docs/Design/Renderer 28.5절 RS5d2). 장면마다 transmittance·다중
// 산란·먼 하늘빛(28.8절 RS5g — 1×1, 안개 하늘 ambient) LUT를, view마다 sky view LUT·AP 볼륨을
// compute로 만들고(모두 RGBA16Float), 하늘 pass(엔진 셰이더
// FullscreenTriangleVertex·SkyAtmospherePixel)가 SceneColor에 dst = L + dst × T로 섞는다(UE 블렌드
// One·SrcAlpha, RGB만). RendererGpu가 장면에 대기가 있는 view마다 불투명 조명 뒤·안개 앞에 넣는다.
//
// 사용 예(엔진 집합을 열 때 한 번, 장면마다 LUT 셋, view마다 LUT 둘과 pass 하나):
//   render::SkyAtmosphereShaders shaders;
//   render::OpenSkyAtmosphere(allocator, engineSet, slots, shaders);
//   auto scene = render::AddSkyAtmosphereSceneLutPasses(graph, cache, engineSet, shaders,
//   bindings); auto view = render::AddSkyAtmosphereViewLutPasses(graph, cache, engineSet, shaders,
//                                                     scene.Value(), bindings);
//   render::AddSkyAtmospherePass(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// LUT CS 번호다(SkyAtmosphereShaders::lut* 배열 순).
enum class SkyAtmosphereLut : uint8 {
    Transmittance = 0,
    MultiScattering = 1,
    SkyView = 2,
    AerialPerspective = 3,
    DistantSkyLight = 4
};

inline constexpr uint32 SkyAtmosphereLutCount = 5;

// 열린 sky atmosphere 셰이더다.
struct SkyAtmosphereShaders {
    uint32 lutEntries[SkyAtmosphereLutCount] = {
        NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap lutSlotMaps[SkyAtmosphereLutCount];
    UniquePtr<ShaderResourceMap> lutResourceMaps[SkyAtmosphereLutCount];
    uint32 vertexEntry = NoShaderSetEntry;
    // 하늘 pass PS(1표본 SkyAtmospherePixel과 표본별 SkyAtmosphereMsaaPixel — 31.9절 RS8b1)다.
    SampledFullscreenPixelShaders pass;
};

// 장면 LUT 셋이다(대기가 있는 장면마다 프레임에 한 번). 먼 하늘빛 LUT는 1×1 RGBA16Float이고
// rgb가 높이 6 km의 균일 위상 하늘 휘도 평균(노출 전 — UE DistantSkyLightLutBuffer)이다. 안개
// (HeightFog.rsh)·투명 pass·sky light capture 안개가 같은 그래프의 이 텍스처를 읽으므로 그 pass들은
// 모두 LUT pass 뒤에 온다(UE는 장면이 가진 buffer라 앞 프레임 값을 읽을 수 있다 — 28.8절).
struct SkyAtmosphereSceneLuts {
    GraphTexture transmittance;
    GraphTexture multiScattering;
    GraphTexture distantSkyLight;
};

// Mie·Rayleigh 분리 AP 볼륨의 깊이(Mie slice 0–15, Rayleigh 16–31 — 44.5f절 VC6a2)와 분리하지 않을
// 때 자리 볼륨의 깊이(3D 텍스처라 2)다.
inline constexpr uint32 SkyAerialPerspectiveSeparatedLutDepth = 2 * SkyAerialPerspectiveLutDepth;
inline constexpr uint32 SkyAerialPerspectiveSeparatedUnusedDepth = 2;

// view LUT 둘이다(sky view 2D, AP 볼륨 3D)와 Mie·Rayleigh 분리 AP 볼륨(44.5f절 VC6a2 — 분리하지
// 않으면 1 × 1 × 2 자리)이다.
struct SkyAtmosphereViewLuts {
    GraphTexture skyView;
    GraphTexture aerialPerspective;
    GraphTexture aerialPerspectiveSeparated;
};

// view LUT 둘이 읽는 구름 그림자다(44.5d절 VC4b5 — 같은 그래프의 것): 대기 광원 0·1의 최종 맵(없는
// 광원은 1×1 검정 — 렌더러 sampledCloudShadowMaps), 그 view의 CloudShadowSamplingConstants·
// CloudSkyAoSamplingConstants를 PackCloudShadowSamplingBuffer로 올린 float4 buffer view, 구름 sky
// AO 맵(44.5e절 VC5b — 광원 0 다중 산란에 곱한다, 없으면 1×1 검정)이다.
struct SkyAtmosphereCloudShadow {
    GraphTexture maps[VolumetricCloudShadowMaxLights];
    GraphBufferView sampling;
    GraphTexture skyAo;
    // 대기 광원의 불투명 그림자(53.6절 — 표본 값 buffer의 skyOpaqueShadow0·1)가 읽는 그 view의
    // 광원 데이터 buffer와 그림자 atlas다. view LUT 둘은 반드시 준다. sky light capture(360 볼륨
    // 포함)는 불투명 그림자를 드리우지 않아 비워 둔다.
    GraphBufferView opaqueLightData;
    GraphTexture opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 표와 풀이다(Docs/Design/VirtualShadows 8.8절).
    VirtualShadowReads opaqueVirtualShadows;
};

// view 하나의 하늘 pass 입력이다(그래프 자원 — 같은 그래프의 것).
struct SkyAtmospherePassInputs {
    GraphTexture sceneColor;
    GraphTexture depth;
    // 장면 색·깊이의 표본 수(1·2·4)다. 2 이상이면 표본별 PS가 MSAA 깊이를 표본마다 읽는다.
    uint32 sampleCount = 1;
    SkyAtmosphereSceneLuts sceneLuts;
    SkyAtmosphereViewLuts viewLuts;
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b5 — 대기 밖 카메라의 직접 ray march, 없는 광원은
    // 1×1 검정)과 구름 sky AO 맵(44.5e절 VC5b — 없으면 1×1 검정)이다. 표본 값은 bindings의 공유
    // slot CloudShadowSampling·CloudSkyAoSampling이다.
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
    GraphTexture cloudSkyAoMap;
    // 대기 광원의 불투명 그림자(53.6절 — 같은 ray march)가 읽는 view 광원 데이터와 그림자 atlas다.
    GraphBufferView opaqueLightData;
    GraphTexture opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 표와 풀이다(Docs/Design/VirtualShadows 8.8절).
    VirtualShadowReads opaqueVirtualShadows;
    // view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View·SkyAtmosphere·CloudShadowSampling·CloudSkyAoSampling 상수가 묶인 공유 상수
    // 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 합성 blend다(46.6절 HO3 — view viewFlags로 SkyAtmosphereAlphaBlendFor가 고른다).
    EnvironmentAlphaBlend alphaBlend = EnvironmentAlphaBlend::Rgb;
};

// 엔진 집합에서 sky atmosphere 셰이더를 연다(파이프라인 binding 이름은 쓰기 대상 하나 — LUT CS는
// lutTarget 또는 volumeTarget, 하늘 pass 표본별 판은 장치에 표본 빈도 shading이 있을 때만 —
// FullscreenPixelShader.h). 실패: LUT CS 다섯·SkyAtmospherePixel·SkyAtmosphereMsaaPixel·
// FullscreenTriangleVertex가 없음(엔진 셰이더 쿠킹이 오래됨) NotFound, 공유 상수·자원 지도를 만들
// 수 없음 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSkyAtmosphere(Allocator& allocator, ShaderSet& shaders,
                                                  const SharedConstantSlotTable& slots,
                                                  SkyAtmosphereShaders& out) noexcept;

// 장면 LUT 셋(transmittance → 다중 산란 → 먼 하늘빛)을 compute pass로 넣는다. bindings는
// View·SkyAtmosphere가 묶인 묶음(장면 첫 view 것 — LUT는 대기 값만 읽는다)이다. 실패: 그래프
// arena·파이프라인 오류.
ROCKS_RENDERER_API Result<SkyAtmosphereSceneLuts>
AddSkyAtmosphereSceneLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                               const SkyAtmosphereShaders& opened,
                               const SharedConstantBindings& bindings) noexcept;

// view LUT 둘(sky view, AP 볼륨)을 compute pass로 넣는다. bindings는 그 view의 View·SkyAtmosphere
// 묶음이고 cloudShadow는 두 LUT가 행성 그림자 항에 곱하는 구름 그림자(44.5d절 VC4b5)와 광원 0 다중
// 산란에 곱하는 구름 sky AO(44.5e절 VC5b)·대기 광원의 불투명 그림자(53.6절)다. 실패: 맵(그림자
// atlas 포함) 하나라도 null이거나 buffer가 없음
// InvalidArgument(Log Error), 그래프 arena·파이프라인 오류.
// separateMieRayleigh면 AP CS가 Mie·Rayleigh 분리 볼륨도 쓴다(44.5f절 VC6a2 — bindings의
// SkyAtmosphere 상수 분리 표지 SkyAtmosphereFlagSeparatedAerialPerspective도 켜져야 한다).
ROCKS_RENDERER_API Result<SkyAtmosphereViewLuts> AddSkyAtmosphereViewLutPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SkyAtmosphereShaders& opened, const SkyAtmosphereSceneLuts& sceneLuts,
    const SharedConstantBindings& bindings, const SkyAtmosphereCloudShadow& cloudShadow,
    bool separateMieRayleigh = false) noexcept;

// 360 방식 AP 볼륨 하나를 compute pass로 넣는다(44.5f절 VC6d2 — 실시간 sky light capture 구름, UE
// RealTimeReflection360Mode): 카메라 AP 볼륨 CS가 위도·경도 셀 방향으로 쓴다. bindings는 capture
// 위치의 View·SkyAtmosphere 묶음이고 그 SkyAtmosphere 상수에
// SkyAtmosphereFlag360AerialPerspective가 켜져 있어야 한다(분리 표지는 꺼져 있어야 한다 — 분리 볼륨
// 없음). cloudShadow는 AddSkyAtmosphereViewLutPasses와 같되(capture 위치 표본 값) 불투명 그림자
// 자원은 비워 둔다. 반환은 볼륨(카메라 AP 볼륨과 같은 크기·형식)이다. 실패: 맵·buffer가 빔
// InvalidArgument(Log Error), 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddSkyAtmosphereAerialPerspective360Pass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SkyAtmosphereShaders& opened, const SkyAtmosphereSceneLuts& sceneLuts,
    const SharedConstantBindings& bindings, const SkyAtmosphereCloudShadow& cloudShadow) noexcept;

// 대기가 없는 view의 투명 pass가 묶는 빈 AP 볼륨을 만든다(28.5절 RS5d3 — 1×1×1 RGBA16Float, 빈
// compute pass가 쓰기 상태로 연다). 셰이더는 SkyAtmosphere 상수가 0이면 읽지 않는다(UE 검은 볼륨
// dummy 자리). 실패: 그래프 텍스처·arena 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddSkyAtmosphereEmptyVolume(RenderGraph& graph) noexcept;

// 대기가 없을 때 LUT 자리에 묶는 1×1 검은 2D 텍스처(RGBA16Float, 0 upload — Sampled)를 만든다
// (28.8절 RS5g — UE GBlackTexture·검은 DistantSkyLightLutBuffer 자리). 안개는 먼 하늘빛 LUT 값에
// 0 배율을 곱하므로 내용이 실제 0이어야 한다(정해지지 않은 값의 NaN이 0 × NaN으로 번지지 않게).
// name은 그래프 자원 이름(정적 문자열)이다. 실패: 그래프 텍스처·upload 오류.
ROCKS_RENDERER_API Result<GraphTexture> CreateSkyAtmosphereBlackLut(RenderGraph& graph,
                                                                    const char* name) noexcept;

// view 하나의 하늘 pass를 넣는다(SceneColor Load·섞기, view 사각형 viewport·scissor). 실패: 그
// 표본 수의 셰이더가 열리지 않음(표본 빈도 shading 없음·1·2·4 밖) Unsupported — Log Error, 구름
// 그림자 맵·불투명 그림자 자원 하나라도 null InvalidArgument — Log Error, 그래프 arena·파이프라인
// 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<void>
AddSkyAtmospherePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                     const SkyAtmosphereShaders& opened,
                     const SkyAtmospherePassInputs& inputs) noexcept;

} // namespace rocks::render
