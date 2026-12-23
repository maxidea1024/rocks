#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PostVisualizeMotion.h>

// 움직임 가시화 PS 둘(Docs/Design/Renderer 51.6.8절 PP3d·PP3e)의 열기와 pass다. 후처리 사슬이 tone
// map 뒤에 넣는다.
namespace rocks::render {

// PS 하나다. color·previous slot은 재투영만 쓴다.
struct VisualizeMotionShader {
    GraphicsPipelineRequest request;
    uint32 block = 0;
    uint32 depthSlot = 0;
    uint32 velocitySlot = 0;
    uint32 colorSlot = 0;
    uint32 previousSlot = 0;
};

struct VisualizeMotionShaders {
    VisualizeMotionShader motionBlur;
    VisualizeMotionShader reprojection;
};

// 엔진 집합에서 PS 둘을 연다. 셰이더가 없으면(옛 쿠킹) Error를 남기고 그 오류를 준다.
Result<void> OpenVisualizeMotion(ShaderSet& shaders, VisualizeMotionShaders& out) noexcept;

// 두 가시화가 같이 쓰는 움직임 입력이다.
struct VisualizeMotionSource {
    // 1표본 device Z와 velocity(velocity가 null이면 모두 카메라 움직임이다), 그 안의 view
    // 사각형이다.
    GraphTexture depth;
    GraphTexture velocity;
    IntVec2 rectMin;
    IntVec2 rectSize;
    Mat4d clipToPrevClip = Mat4d::Identity();
    bool orthographic = false;
};

// output(format, 원점 사각형 size)을 덮는다. 오류는 그래프·파이프라인 오류다.
Result<void> AddVisualizeMotionBlurPass(RenderGraph& graph, PipelineCache& cache,
                                        const VisualizeMotionShaders& opened,
                                        const VisualizeMotionSource& source,
                                        const MotionBlurVisualization& visualization,
                                        GraphTexture output, IntVec2 size,
                                        graphics::PixelFormat format = PostLdrFormat) noexcept;

// color는 지금 프레임의 LDR(output과 같은 크기), previous는 이전 프레임의 LDR과 그 크기다.
struct VisualizeReprojectionInputs {
    GraphTexture color;
    GraphTexture previous;
    IntVec2 previousSize;
};

Result<void> AddVisualizeReprojectionPass(RenderGraph& graph, PipelineCache& cache,
                                          const VisualizeMotionShaders& opened,
                                          const VisualizeMotionSource& source,
                                          const VisualizeReprojectionInputs& inputs,
                                          GraphTexture output, IntVec2 size,
                                          graphics::PixelFormat format = PostLdrFormat) noexcept;

} // namespace rocks::render
