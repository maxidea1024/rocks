#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>

// 다층 표면 화소 데이터를 GBuffer A–D로 푸는 pass다(Docs/Design/LayeredSurface 8.7절). 다층 저장
// Deferred view의 base pass 바로 뒤에 한 번 그린다. 그 뒤 pass(조명·화면
// AO·SSR·산란·물·decal·반투명 장면 텍스처)는 저장 방식을 몰라도 된다.
//
// 사용 예:
//   render::LayeredGBufferResolveShaders resolve;
//   render::OpenLayeredGBufferResolve(allocator, engineSet, clearCoatBottomNormal, irisNormal,
//                                     resolve);
//   render::LayeredGBufferResolveInputs inputs{surface, topLayer, a, b, c, d, origin, size};
//   render::AddLayeredGBufferResolvePass(graph, cache, engineSet, resolve, inputs);
namespace rocks::render {

// 쓰는 타깃으로 갈리는 셰이더 판의 수다: A–C, D까지, D·E 배열의 두 층까지.
inline constexpr uint32 LayeredGBufferResolveVariants = 3;

// 연 해독 셰이더다. 세 판은 읽는 자원이 같다.
struct LayeredGBufferResolveShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntries[LayeredGBufferResolveVariants] = {NoShaderSetEntry, NoShaderSetEntry,
                                                          NoShaderSetEntry};
    UniquePtr<ShaderResourceMap> resourceMaps[LayeredGBufferResolveVariants];

    bool IsOpen() const noexcept {
        for (const UniquePtr<ShaderResourceMap>& map : resourceMaps) {
            if (map == nullptr) {
                return false;
            }
        }

        return true;
    }
};

// view 하나의 입력과 타깃이다. gbufferD는 null일 수 있고, 그러면 GBuffer D 모델도
// 구운 조명도 없는 view다.
struct LayeredGBufferResolveInputs {
    GraphTexture surface;
    GraphTexture topLayer;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    GraphTexture gbufferD;
    // view 사각형(픽셀)이다. 밖은 0으로 지운다.
    IntVec2 viewRectMin;
    IntVec2 viewRectSize;
    // gbufferD 배열의 둘째 층(GBuffer E)에 정적 그림자 채널 넷을 쓴다. surface에 그 장이 있어야
    // 한다(LayeredSurfaceTargets::staticShadowSlice).
    bool staticShadow = false;
};

// 엔진 집합에서 해독 셰이더를 연다. 실패: 집합에 LayeredGBufferResolvePixel이
// 없으면(DeferredLayered를 쿠킹하지 않음) 로그 없이 NotFound, 퍼뮤테이션이나
// FullscreenTriangleVertex가 없거나 자원 지도를 만들 수 없으면 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenLayeredGBufferResolve(Allocator& allocator, ShaderSet& shaders, bool clearCoatBottomNormal,
                          bool irisNormal, LayeredGBufferResolveShaders& out) noexcept;

// 해독 pass를 넣는다. 타깃은 이 pass가 지우고 쓴다. 실패: 열지 않은 셰이더·빈 텍스처
// InvalidArgument, 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddLayeredGBufferResolvePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const LayeredGBufferResolveShaders& opened,
                             const LayeredGBufferResolveInputs& inputs) noexcept;

} // namespace rocks::render
