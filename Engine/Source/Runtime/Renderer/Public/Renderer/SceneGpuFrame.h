#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <RenderBase/RenderHandle.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class PipelineCache;
class RenderGraph;
class ShaderSet;

// 장면의 GPU 자원을 한 그래프에서 갱신할 때 쓰는 장치와 그래프다(거리장·Radia).
//
// 사용 예(장면 pass 앞):
//   const SceneGpuFrame frame{device, handles, graph, cache, shaders, retired, frameNumber};
//   (void)distanceFields.Prepare(frame, renderer.DistanceFields(), scene);
struct SceneGpuFrame {
    graphics::Device& device;
    RenderHandleTable& handles;
    RenderGraph& graph;
    PipelineCache& cache;
    ShaderSet& shaders;
    Array<RenderHandle>& retired;
    // 렌더러 프레임 번호다. 같은 번호의 장면들은 한 그래프에 있다.
    uint64 number = 0;
};

} // namespace rocks::render
