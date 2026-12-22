#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfField.h>
#include <RendererShaders/DepthOfFieldShaderTypes.h>

// 피사계 심도(DOF) pass의 그래프 쪽이다(Docs/Design/Renderer 51.5절 PP2 — UE DiaphragmDOF
// AddPasses). 켜는 조건과 크기는 Renderer/PostDepthOfField.h의 계획이 정하고, 여기서는 계획대로
// pass를 넣는다. 지금은 입력 준비까지다(51.5.5절 PP2a1): setup → 타일(flatten·dilate) → 이웃 비교용
// 축소 → gather 입력 밉.
//
// 사용 예(DOF를 그리는 view마다):
//   render::DepthOfFieldInputs inputs;  // 장면 색·깊이, 계획, 렌즈 모델
//   auto setup = render::AddDepthOfFieldSetupPass(graph, cache, set, opened, inputs);
//   auto tiles = render::AddDepthOfFieldTilePasses(graph, cache, set, opened, plan, setup.half);
//   auto mips = render::AddDepthOfFieldReducePasses(graph, device, cache, set, opened, plan, ...);
namespace rocks::render {

// 색·타일 텍스처와 따로 두는 CoC 텍스처(알파 view)의 형식이다. UE는 알파 view가 아니면
// R11G11B10F·R16F도 쓰지만 GLES 3.1에 그 쓰기 image 형식이 없어 하나로 둔다.
inline constexpr graphics::PixelFormat DepthOfFieldColorFormat = graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat DepthOfFieldCocFormat = graphics::PixelFormat::R32Float;

// 열린 DOF 셰이더다. 배열 번호는 퍼뮤테이션 번호다.
struct DepthOfFieldShaders {
    struct Pass {
        uint32 entry = NoShaderSetEntry;
        UniquePtr<ShaderResourceMap> map;
    };

    Pass setup[DepthOfFieldSetupOutputCount];
    Pass flatten;
    Pass dilate[DepthOfFieldDilateModeCount];
    // 알파 view가 아닌 판, 알파 view 판이다.
    Pass downsample[2];
    Pass reduce[4];

    bool IsOpen() const noexcept {
        return reduce[3].map != nullptr;
    }
};

// 흐림을 계산하는 색과 CoC다. 알파 view가 아니면 color의 알파가 CoC이고 coc는 null, 알파 view면
// color는 rgba이고 coc가 CoC다. 내용은 텍스처 원점부터다.
struct DepthOfFieldTexture {
    GraphTexture color;
    GraphTexture coc;
};

// setup pass가 넣는 것이다. 계획의 출력 조합에 없는 쪽은 null이다.
struct DepthOfFieldSetupTextures {
    DepthOfFieldTexture full;
    DepthOfFieldTexture half;
};

// CoC 타일 텍스처 둘이다(RGBA16Float, 계획의 TileCount 크기):
//   전경 (최소, 최대, 0, 0), 배경 (최대, 최소, 0보다 큰 최소, 가까운 물체까지의 보수 거리)
struct DepthOfFieldTiles {
    GraphTexture foreground;
    GraphTexture background;
};

struct DepthOfFieldTileSet {
    // 타일 안 픽셀만 본 값이다(시험·디버그가 읽는다).
    DepthOfFieldTiles flattened;
    // 이웃 타일까지 넓힌 값이다(gather가 읽는다).
    DepthOfFieldTiles dilated;
};

// setup pass의 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldInputs {
    // 1표본 장면 색(× preExposure)·깊이(device Z)와 그 안의 view 사각형 최솟점이다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    IntVec2 viewRectMin;
    // ComputeInvDeviceZToWorldZTransform(viewToClipNoJitter)다. 원근 투영만 받는다.
    Vec4 depthTransform;
    const DepthOfFieldPlan* plan = nullptr;
    const DepthOfFieldCocModel* model = nullptr;
};

// 셰이더 집합에서 DOF 타입을 연다. 하나라도 없으면 그 오류이고 out은 그대로다.
ROCKS_RENDERER_API Result<void> OpenDepthOfField(Allocator& allocator, ShaderSet& shaders,
                                                 DepthOfFieldShaders& out) noexcept;

// 장면 색과 깊이로 DOF 입력(전체·half)을 만든다. 오류: 열리지 않은 셰이더·null 입력·꺼진 계획·
// 직교 깊이 변환은 InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<DepthOfFieldSetupTextures>
AddDepthOfFieldSetupPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const DepthOfFieldShaders& opened,
                         const DepthOfFieldInputs& inputs) noexcept;

// preprocess(계획의 preprocessSize 크기)로 CoC 타일을 만들고 넓힌다.
ROCKS_RENDERER_API Result<DepthOfFieldTileSet>
AddDepthOfFieldTilePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                          const DepthOfFieldTexture& preprocess) noexcept;

// preprocess를 반(올림)으로 줄인다. CoC는 gather 기준이다. hybrid scatter의 이웃 비교가 읽는다.
ROCKS_RENDERER_API Result<DepthOfFieldTexture>
AddDepthOfFieldDownsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                              const DepthOfFieldTexture& preprocess) noexcept;

// gather가 읽는 밉 사슬(밉 0 크기 = 계획의 ReducedSize, 밉 수 = 계획의 mipCount)을 만든다. 알파
// view는 색 알파가 투과에서 불투명도로 바뀐다. device는 읽기 view의 기준 밉을 정한다.
ROCKS_RENDERER_API Result<DepthOfFieldTexture>
AddDepthOfFieldReducePasses(RenderGraph& graph, const graphics::Device& device,
                            PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                            const DepthOfFieldTexture& preprocess) noexcept;

} // namespace rocks::render
