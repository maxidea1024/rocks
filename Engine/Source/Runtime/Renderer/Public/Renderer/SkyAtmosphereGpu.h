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
#include <Renderer/FullscreenPixelShader.h>

// sky atmosphere의 그래프 쪽이다(Docs/Design/Renderer 28.5절 RS5d2). 장면마다 transmittance·다중
// 산란 LUT를, view마다 sky view LUT·AP 볼륨을 compute로 만들고(모두 RGBA16Float), 하늘 pass(엔진
// 셰이더 FullscreenTriangleVertex·SkyAtmospherePixel)가 SceneColor에 dst = L + dst × T로 섞는다(UE
// 블렌드 One·SrcAlpha, RGB만). RendererGpu가 장면에 대기가 있는 view마다 불투명 조명 뒤·안개 앞에
// 넣는다.
//
// 사용 예(엔진 집합을 열 때 한 번, 장면마다 LUT 둘, view마다 LUT 둘과 pass 하나):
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
    AerialPerspective = 3
};

inline constexpr uint32 SkyAtmosphereLutCount = 4;

// 열린 sky atmosphere 셰이더다.
struct SkyAtmosphereShaders {
    uint32 lutEntries[SkyAtmosphereLutCount] = {NoShaderSetEntry, NoShaderSetEntry,
                                                NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap lutSlotMaps[SkyAtmosphereLutCount];
    UniquePtr<ShaderResourceMap> lutResourceMaps[SkyAtmosphereLutCount];
    uint32 vertexEntry = NoShaderSetEntry;
    // 하늘 pass PS(1표본 SkyAtmospherePixel과 표본별 SkyAtmosphereMsaaPixel — 31.9절 RS8b1)다.
    SampledFullscreenPixelShaders pass;
};

// 장면 LUT 둘이다(대기가 있는 장면마다 프레임에 한 번).
struct SkyAtmosphereSceneLuts {
    GraphTexture transmittance;
    GraphTexture multiScattering;
};

// view LUT 둘이다(sky view 2D, AP 볼륨 3D).
struct SkyAtmosphereViewLuts {
    GraphTexture skyView;
    GraphTexture aerialPerspective;
};

// view 하나의 하늘 pass 입력이다(그래프 자원 — 같은 그래프의 것).
struct SkyAtmospherePassInputs {
    GraphTexture sceneColor;
    GraphTexture depth;
    // 장면 색·깊이의 표본 수(1·2·4)다. 2 이상이면 표본별 PS가 MSAA 깊이를 표본마다 읽는다.
    uint32 sampleCount = 1;
    SkyAtmosphereSceneLuts sceneLuts;
    SkyAtmosphereViewLuts viewLuts;
    // view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View·SkyAtmosphere 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
};

// 엔진 집합에서 sky atmosphere 셰이더를 연다(파이프라인 binding 이름은 쓰기 대상 하나 — LUT CS는
// lutTarget 또는 volumeTarget, 하늘 pass 표본별 판은 장치에 표본 빈도 shading이 있을 때만 —
// FullscreenPixelShader.h). 실패: LUT CS 넷·SkyAtmospherePixel·SkyAtmosphereMsaaPixel·
// FullscreenTriangleVertex가 없음(엔진 셰이더 쿠킹이 오래됨) NotFound, 공유 상수·자원 지도를 만들
// 수 없음 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSkyAtmosphere(Allocator& allocator, ShaderSet& shaders,
                                                  const SharedConstantSlotTable& slots,
                                                  SkyAtmosphereShaders& out) noexcept;

// 장면 LUT 둘(transmittance → 다중 산란)을 compute pass로 넣는다. bindings는 View·SkyAtmosphere가
// 묶인 묶음(장면 첫 view 것 — LUT는 대기 값만 읽는다)이다. 실패: 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<SkyAtmosphereSceneLuts>
AddSkyAtmosphereSceneLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                               const SkyAtmosphereShaders& opened,
                               const SharedConstantBindings& bindings) noexcept;

// view LUT 둘(sky view, AP 볼륨)을 compute pass로 넣는다. bindings는 그 view의 View·SkyAtmosphere
// 묶음이다. 실패: 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<SkyAtmosphereViewLuts>
AddSkyAtmosphereViewLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const SkyAtmosphereShaders& opened,
                              const SkyAtmosphereSceneLuts& sceneLuts,
                              const SharedConstantBindings& bindings) noexcept;

// 대기가 없는 view의 투명 pass가 묶는 빈 AP 볼륨을 만든다(28.5절 RS5d3 — 1×1×1 RGBA16Float, 빈
// compute pass가 쓰기 상태로 연다). 셰이더는 SkyAtmosphere 상수가 0이면 읽지 않는다(UE 검은 볼륨
// dummy 자리). 실패: 그래프 텍스처·arena 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddSkyAtmosphereEmptyVolume(RenderGraph& graph) noexcept;

// view 하나의 하늘 pass를 넣는다(SceneColor Load·섞기, view 사각형 viewport·scissor). 실패: 그
// 표본 수의 셰이더가 열리지 않음(표본 빈도 shading 없음·1·2·4 밖) Unsupported — Log Error, 그래프
// arena·파이프라인 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<void>
AddSkyAtmospherePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                     const SkyAtmosphereShaders& opened,
                     const SkyAtmospherePassInputs& inputs) noexcept;

} // namespace rocks::render
