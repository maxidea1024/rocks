#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/UpscalerComputePass.h>

// 외부 temporal 업스케일러가 같이 쓰는 입력 준비 pass다(Docs/Design/Renderer 50.7절 UP3d 구현
// 메모). FSR·DLSS는 모든 픽셀의 motion과 반투명 bias mask를 받는다. Rocks velocity는 움직인 물체만
// 쓰므로 motion 준비가 쓰지 않은 픽셀을 깊이·clipToPrevClip으로 다시
// 만들고(FsrPrepareMotionCompute), reactive 생성이 반투명 앞·뒤 장면 색 차로 mask를
// 만든다(FsrGenerateReactiveCompute — FFX 자동 reactive). CS는 엔진 셰이더 집합의 것이다.
//
// 사용 예(어댑터 AddPasses 안):
//   UpscalerInputPasses::MotionInputs motion;
//   motion.depth = inputs.depth;
//   motion.velocity = inputs.motion;            // null이면 모두 카메라 재투영
//   motion.rectMin = inputs.colorRectMin;
//   motion.renderSize = inputs.renderSize;
//   motion.textureSize = inputs.renderSize;
//   motion.clipToPrevClip = inputs.clipToPrevClip;
//   auto prepared = inputPasses_.AddMotion(graph, cache, *inputs.engineShaders, motion);
//
// 수명: 연 CS 지도는 집합(포인터·epoch)이 바뀌면 다시 연다. 렌더러 스레드 하나에서 쓰고
// ReleaseAll에서 Reset한다.
namespace rocks::render {

class ROCKS_RENDERER_API UpscalerInputPasses final {
public:
    // motion 준비 입력이다.
    struct MotionInputs {
        // 장면 깊이(장면 extent)다.
        GraphTexture depth{};
        // 장면 velocity(장면 extent)다. null이면 velocity 없는 view(모두 카메라 재투영)다.
        GraphTexture velocity{};
        // 장면 텍스처 안 view 사각형 원점과 render 크기다.
        IntVec2 rectMin;
        IntVec2 renderSize;
        // 만들 motion 텍스처 크기다(renderSize 이상 — FSR은 context 최대 render 크기).
        IntVec2 textureSize;
        Mat4d clipToPrevClip = Mat4d::Identity();
    };

    // reactive(반투명 bias) mask 입력이다.
    struct ReactiveInputs {
        // 반투명 앞 장면 색과 이번 장면 색이다(둘 다 장면 extent).
        GraphTexture preTranslucencyColor{};
        GraphTexture color{};
        IntVec2 rectMin;
        IntVec2 renderSize;
        // 장면 텍스처 크기다(mask 크기 — 쓰기는 rectMin을 더한 자리).
        IntVec2 extent;
        // 반투명이 바꾼 화소에 쓰는 값(0–1)이다. 기본은 FSR이 쓰는 값이다. mask의 뜻은
        // 업스케일러마다 다르다.
        float reactiveValue = 0.9f;
    };

    // allocator는 자원 지도가 쓴다(이 객체보다 오래 산다).
    explicit UpscalerInputPasses(Allocator& allocator) noexcept;

    UpscalerInputPasses(const UpscalerInputPasses&) = delete;
    UpscalerInputPasses& operator=(const UpscalerInputPasses&) = delete;

    // motion 준비 pass를 넣고 RG16Float motion 텍스처(textureSize, 값은 원점부터 render 크기 —
    // (이전 − 현재) viewport UV)를 돌려준다. 실패: depth null·크기 0·renderSize가 textureSize보다
    // 큼 InvalidArgument, 집합에 CS 없음(쿠킹 누락)·지도·파이프라인·그래프 실패는 그 오류다(모두
    // Log Error).
    Result<GraphTexture> AddMotion(RenderGraph& graph, PipelineCache& cache, ShaderSet& set,
                                   const MotionInputs& inputs) noexcept;

    // reactive 생성 pass를 넣고 R8Unorm mask(extent 크기, view 사각형만 쓴다 — 밖은 정의되지
    // 않음)를 돌려준다. 값은 FFX 예제 기본(배율 1, 문턱 0.2, binary 0.9, tonemap·문턱·성분
    // max)이다. 실패: 색 null·크기 0·view 사각형이 extent 밖 InvalidArgument, 그 밖은 AddMotion과
    // 같다.
    Result<GraphTexture> AddReactiveMask(RenderGraph& graph, PipelineCache& cache, ShaderSet& set,
                                         const ReactiveInputs& inputs) noexcept;

    // 연 CS 지도를 놓는다(다음 Add가 다시 연다).
    void Reset() noexcept;

private:
    Result<void> Open(ShaderSet& set) noexcept;

    Allocator* allocator_ = nullptr;
    ShaderSet* set_ = nullptr;
    uint64 epoch_ = 0;
    UpscalerComputePass motion_;
    UpscalerComputePass reactive_;
    bool missingShadersLogged_ = false;
};

} // namespace rocks::render
