#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <MaterialSchema/MaterialSurfaceLayout.h>
#include <RenderGraph/RenderGraph.h>

// 다층 표면(UE Substrate Adaptive GBuffer) 화소 데이터 텍스처다(Docs/Design/LayeredSurface 8.6절).
namespace rocks::render {

// Deferred view의 표면 저장 방식이다. GBuffer는 A–D 네 장, LayeredSurface는 화소마다 길이가 다른
// 단어 배열이다.
enum class DeferredStorage : uint8 {
    None,
    GBuffer,
    LayeredSurface
};

// 쿠킹된 렌더 경로(ShaderRenderPath* 비트)와 장치로 Deferred view의 저장 방식을 고른다. 다층
// 저장은 경로 DeferredLayered와 PS 저장 이미지 쓰기(DeviceFeatures::pixelStores)가 있어야 하고, 둘
// 다 쿠킹했으면 preferLayered가 정한다. 하나만 쿠킹했으면 그것을 쓴다. 쓸 수 있는 것이 없으면
// None이다. 예: 경로 Deferred | DeferredLayered, pixelStores 참, preferLayered 참이면
// LayeredSurface다.
ROCKS_RENDERER_API DeferredStorage SelectDeferredStorage(uint32 renderPaths, bool pixelStores,
                                                         bool preferLayered) noexcept;

// 화소 데이터 단어와 최상층 데이터의 형식이다.
inline constexpr graphics::PixelFormat LayeredSurfaceFormat = graphics::PixelFormat::R32Uint;

// base pass 색 타깃 수다: 장면 색, 단어 0–2, 최상층 데이터.
inline constexpr uint32 LayeredBasePassTargets = 5;

// 정적 그림자 채널 넷(배열의 마지막 장)을 쓰는 색 타깃과, 그것까지 붙인 view의 색 타깃 수다.
// GBuffer 저장의 E와 같은 번호다(Docs/Design/Renderer 30.7.6절).
inline constexpr uint32 LayeredStaticShadowTarget = 5;
inline constexpr uint32 LayeredBasePassTargetsWithStaticShadow = 6;

// shading model 비트 집합의 머티리얼이 쓰는 화소당 최대 단어 수다(전용 배치 — Cloth 4, 그 밖 3).
ROCKS_RENDERER_API uint32 LayeredSurfaceWords(uint32 shadingModels) noexcept;

// shading model 비트 집합의 머티리얼이 PS 저장 이미지에 쓰는가다(넷째 단어 또는 산란 데이터).
ROCKS_RENDERER_API bool WritesLayeredStorage(uint32 shadingModels) noexcept;

// 머티리얼 하나가 다층 저장 base pass에서 쓰는 저장이다. closure를 낸 머티리얼
// (surface.layeredShadingModels가 0이 아님 — LayeredSurface 8.9절)은 번역기가 센 값이고, 그 밖은
// shading model로 정한다.
struct LayeredMaterialUse {
    // 해독 pass가 낼 수 있는 shading model 비트 집합이다.
    uint32 shadingModels = 0;
    uint32 words = 0;
    // PS 저장 이미지에 쓴다.
    bool writesStorage = false;
    // 여러 겹 화소를 낼 수 있다.
    bool closures = false;
    // 화소 하나가 가질 수 있는 closure 수다.
    uint32 closureCount = 1;
};

ROCKS_RENDERER_API LayeredMaterialUse GetLayeredMaterialUse(
    uint32 shadingModels, const material::MaterialSurfaceLayout& surface) noexcept;

// 화소당 단어 수에 맞는 배열 텍스처의 장 수다: 단어 0–2, 산란 데이터 두 장, 넷째 단어부터 한
// 장씩이고, staticShadow면 정적 그림자 채널의 장이 끝에 하나 더 있다.
ROCKS_RENDERER_API uint32 LayeredSurfaceSlices(uint32 words, bool staticShadow) noexcept;

// 다층 저장 base pass 파이프라인의 색 타깃(수·형식·쓰기 mask)을 채운다. 다른 칸은 바꾸지 않는다.
// staticShadowAttached는 이 view에 정적 그림자 장이 있는가, staticShadowWritten은 이 파이프라인의
// PS가 그 장을 쓰는가다(쓰지 않으면 쓰기 mask를 끈다).
ROCKS_RENDERER_API void SetLayeredBasePassColorTargets(graphics::PipelineDesc& state,
                                                       bool staticShadowAttached,
                                                       bool staticShadowWritten) noexcept;

// view 하나의 화소 데이터 텍스처다. surface는 R32Uint 배열(장 배치는
// Shared/LayeredSurfaceLayout.h), topLayer는 R32Uint 한 장, storage는 장 3부터 마지막
// 단어까지의 쓰기 view다. staticShadowSlice는 정적 그림자 채널의 장이고, 없으면 0이다.
struct LayeredSurfaceTargets {
    GraphTexture surface;
    GraphTexture topLayer;
    GraphTextureView storage;
    uint32 sliceCount = 0;
    uint32 staticShadowSlice = 0;
};

// 화소 데이터 텍스처를 만든다. extent는 장면 텍스처 크기, words는 그 view 머티리얼의 화소당 최대
// 단어 수(LayeredSurfaceWords), staticShadow는 정적 그림자 채널의 장을 둘지다. 실패: 빈 크기
// InvalidArgument, 그래프 자원 오류.
ROCKS_RENDERER_API Result<LayeredSurfaceTargets>
CreateLayeredSurfaceTargets(RenderGraph& graph, IntVec2 extent, uint32 words,
                            bool staticShadow) noexcept;

} // namespace rocks::render
