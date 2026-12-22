#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DeferredLightingGpu.h>

// ambient cubemap 합성 pass의 그래프 쪽이다(Docs/Design/Renderer 52.9절 TLV4b — UE
// AddPostProcessingAmbientCubemap·FAmbientCubemapCompositePS). 엔진 셰이더
// FullscreenTriangleVertex· AmbientCubemapCompositePixel로 Deferred view의 장면 색에 항목마다 (확산
// + specular) × tint × AO를 가산한다(One·One — 산란 켬 view의 profile 픽셀 알파는 확산 휘도).
// RendererGpu가 반사 합성 pass 뒤에 넣는다. 반투명 조명 볼륨 주입은
// Renderer/TranslucencyLightingVolumeGpu.h다.
//
// 사용 예(엔진 집합을 열 때 한 번, 항목이 있는 Deferred view마다 pass 하나):
//   render::AmbientCubemapCompositeShaders composite;
//   render::OpenAmbientCubemapComposite(allocator, engineSet, slots, clearCoatBottomNormal,
//                                       irisNormal, composite);
//   const render::AmbientCubemapDraw draws[] = {{importedCube, {1.0f, 1.0f, 1.0f}}};
//   render::AddAmbientCubemapCompositePass(graph, cache, engineSet, composite, lighting, draws);
namespace rocks::render {

// 그릴 항목 하나다: 그래프에 묶은 cube(TextureCube, mip 사슬)와 색 배율(UE
// AmbientCubemapColor)이다.
struct AmbientCubemapDraw {
    GraphTexture cubemap;
    float tintMulScale[3] = {0.0f, 0.0f, 0.0f};
};

// 열린 합성 pass 셰이더다.
struct AmbientCubemapCompositeShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;

    bool IsOpen() const noexcept {
        return resourceMap != nullptr;
    }
};

// 엔진 집합에서 합성 pass 셰이더를 연다(퍼뮤테이션은 Deferred 조명과 같은 프로젝트 설정 —
// CLEAR_COAT_BOTTOM_NORMAL·IRIS_NORMAL). 실패: 집합에 AmbientCubemapCompositePixel이
// 없음(Deferred를 쿠킹하지 않음) NotFound — 로그 없음, 퍼뮤테이션·FullscreenTriangleVertex가 없거나
// 공유 상수·자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenAmbientCubemapComposite(Allocator& allocator, ShaderSet& shaders,
                            const SharedConstantSlotTable& slots, bool clearCoatBottomNormal,
                            bool irisNormal, AmbientCubemapCompositeShaders& out) noexcept;

// view 하나의 합성 pass(항목마다 draw 하나)를 넣는다. lighting은 조명 pass 입력과 같은 자원(장면
// 색·깊이·GBuffer A–D·화면 AO·PreintegratedGF·공유 상수·view 사각형)이다. 항목이 없으면 아무것도
// 넣지 않는다. 실패: 열지 않은 셰이더·공유 상수 없음·빈 cube InvalidArgument, 그래프
// arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddAmbientCubemapCompositePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                               const AmbientCubemapCompositeShaders& opened,
                               const DeferredLightingInputs& lighting,
                               Span<const AmbientCubemapDraw> draws) noexcept;

} // namespace rocks::render
