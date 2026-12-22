#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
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
// pass를 넣는다. 이 헤더는 입력 준비다(51.5.5·51.5.6절 PP2a): setup → (temporal AA view) 이전
// 프레임과 섞기 → 타일(flatten·dilate) → 이웃 비교용 축소 → gather 입력 밉. 그 결과로 흐린 층을
// 모으는 pass는 Renderer/PostDepthOfFieldGather.h, 밝은 점을 흩뿌리는 pass는
// Renderer/PostDepthOfFieldScatter.h, 장면 색에 얹는 pass는 Renderer/PostDepthOfFieldRecombine.h다.
// 모두 차례로 넣는 함수는 Renderer/PostDepthOfFieldChain.h다.
//
// 사용 예(DOF를 그리는 view마다):
//   render::DepthOfFieldInputs inputs;  // 장면 색·깊이, 계획, 렌즈 모델
//   auto setup = render::AddDepthOfFieldSetupPass(graph, cache, set, opened, inputs);
//   render::DepthOfFieldTexture preprocess = setup.half;
//   if (plan.temporal) {
//       render::DepthOfFieldTemporalInputs temporal;  // setup.half, 깊이·velocity, 이력
//       preprocess = render::AddDepthOfFieldTemporalPass(graph, cache, set, opened, temporal);
//       // 다음 프레임 이력으로 export한다.
//   }
//   auto tiles = render::AddDepthOfFieldTilePasses(graph, cache, set, opened, plan, preprocess);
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
    Pass temporal[DepthOfFieldTemporalPermutationCount];
    Pass flatten;
    Pass dilate[DepthOfFieldDilateModeCount];
    // 알파 view가 아닌 판, 알파 view 판이다.
    Pass downsample[2];
    Pass reduce[4];
    // 조리개 모양 LUT, 층 모으기(컴파일하지 않는 퍼뮤테이션 자리는 비어 있다), 잡음 지우기다.
    Pass bokehLut;
    Pass gather[DepthOfFieldGatherPermutationCount];
    Pass postfilter[DepthOfFieldPostfilterPermutationCount];
    // 밝은 점 고르기(알파 view가 아닌 판, 알파 view 판), 묶기, 흩뿌리기 PS(map은 VS와 PS의
    // 자원이다)와 그 VS다.
    Pass scatterSelect[2];
    Pass scatterPack;
    Pass scatter[DepthOfFieldScatterPermutationCount];
    uint32 scatterVertexEntries[DepthOfFieldScatterVertexPermutationCount] = {NoShaderSetEntry,
                                                                              NoShaderSetEntry};
    // 합치기다(컴파일하지 않는 퍼뮤테이션 자리는 비어 있다).
    Pass recombine[DepthOfFieldRecombinePermutationCount];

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

// 한 view의 이전 프레임 AddDepthOfFieldTemporalPass 결과다. color가 null이면 이력이 없다.
struct DepthOfFieldHistory {
    DepthOfFieldTexture texture;
    // 그 프레임 계획의 preprocessViewSize와 divisor, 색에 곱해져 있는 preExposure다.
    IntVec2 viewSize;
    int32 divisor = 0;
    float preExposure = 1.0f;
};

// setup TAA pass의 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldTemporalInputs {
    // setup pass의 gather 크기 결과다(divisor 1이면 전체 해상도 결과).
    DepthOfFieldTexture setup;
    // setup과 같은 장면의 깊이와 velocity(null이면 모두 카메라 이동만), 그 안의 view 사각형
    // 최솟점이다.
    GraphTexture sceneDepth;
    GraphTexture velocity;
    IntVec2 viewRectMin;
    // 1 × 1 노출 텍스처다(null이면 1 — 섞을 때 밝은 값을 누르는 기준).
    GraphTexture exposure;
    // 이번 프레임 jitter(render 픽셀)와 현재 → 이전 clip
    // 행렬(RenderViewResult::clipToPrevClip)이다.
    Vec2 jitter;
    Mat4d clipToPrevClip = Mat4d::Identity();
    float preExposure = 1.0f;
    uint32 frameIndex = 0;
    // 참이면 이력을 쓰지 않는다(카메라 cut). divisor나 알파 여부가 다른 이력도 쓰지 않는다. 크기만
    // 다른 이력은 이어 쓴다.
    bool reset = false;
    DepthOfFieldHistory history;
    // 품질(0·1)과 CoC가 다른 이력을 버리는 세기([0, 1])다 — ViewDepthOfFieldSettings.
    int32 quality = 1;
    float cocBilateralStrength = 0.0f;
    const DepthOfFieldPlan* plan = nullptr;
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

// setup 결과를 이력과 섞어 preprocess(계획의 preprocessSize 크기)를 만든다. 결과가 다음 프레임의
// 이력이다. 오류: 열리지 않은 셰이더, null 입력, temporal이 아닌 계획, 양수가 아닌 preExposure는
// InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<DepthOfFieldTexture>
AddDepthOfFieldTemporalPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened,
                            const DepthOfFieldTemporalInputs& inputs) noexcept;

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
