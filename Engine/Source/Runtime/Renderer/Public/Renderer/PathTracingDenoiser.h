#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

struct SceneGpuFrame;

// 잡음을 없앨 그림들이다. 넷 다 크기가 size인 RGBA32Float 텍스처다.
struct PathTracingDenoiserInputs {
    // 노출을 곱하지 않은 밝기(rgb)와 표면이 덮은 비율(a)이다.
    GraphTexture color;
    // 안내 그림이다: 표면의 색(rgb), world 법선(xyz — 픽셀 안에서 평균 낸 것이라 길이가 1이
    // 아니다). 거울과 유리의 픽셀에는 그 너머에서 만난 표면의 것이 더해져 있다.
    GraphTexture albedo;
    GraphTexture normal;
    // 결과의 rgb를 쓴다. 용도는 Storage다. 알파는 읽지 않는다.
    GraphTexture output;
    IntVec2 size;
};

// 다 쌓은 경로 추적 그림의 잡음을 없애는 것이다(Docs/Design/RayScene 11.5절 — UE
// IPathTracingDenoiser). 엔진은 구현을 싣지 않고, 플러그인이 PathTracingDenoiserRegistry로 낸다.
// 렌더 lane에서만 부른다.
//
// 사용 예(플러그인):
//   class MyDenoiser final : public render::PathTracingDenoiser {
//       Result<void> AddPasses(const render::SceneGpuFrame& frame,
//                              const render::PathTracingDenoiserInputs& inputs) noexcept override {
//           ... inputs.color, albedo, normal을 읽어 inputs.output을 쓰는 pass를 frame.graph에
//           넣는다
//       }
//   };
class PathTracingDenoiser {
public:
    PathTracingDenoiser() noexcept = default;
    // 렌더러가 닫을 때 부른다. 자기 GPU 자원이 있으면 장치가 쉬기를 스스로 기다린 뒤 놓는다.
    virtual ~PathTracingDenoiser() = default;

    PathTracingDenoiser(const PathTracingDenoiser&) = delete;
    PathTracingDenoiser& operator=(const PathTracingDenoiser&) = delete;

    // frame.graph에 output을 쓰는 pass를 넣는다. 그림마다 한 번, 표본을 다 모은 프레임에 불린다.
    // 실패를 돌려주면 렌더러는 원래 그림을 보인다. 성공이면 output의 모든 픽셀을 써야 한다.
    virtual Result<void> AddPasses(const SceneGpuFrame& frame,
                                   const PathTracingDenoiserInputs& inputs) noexcept = 0;
};

// 잡음 제거기를 만드는 함수다. allocator와 device는 만든 것보다 오래 산다. 쓸 수 없는 장치면 실패를
// 돌려준다.
using PathTracingDenoiserFactory = Result<UniquePtr<PathTracingDenoiser>> (*)(
    Allocator& allocator, graphics::Device& device) noexcept;

} // namespace rocks::render
