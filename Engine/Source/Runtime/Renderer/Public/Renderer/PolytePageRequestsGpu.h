#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/ReadbackRing.h>
#include <Renderer/SceneGpuFrame.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class PolytePageStreaming;

// 이 프레임의 요청 판이다. 만든 그래프에서만 쓴다.
struct PolytePageRequestBoard {
    // R32Uint 쓰기 view다. 셰이더가 묶어야 하므로 요청을 받지 않아도 있다.
    GraphTextureView view;
    // 적을 수 있는 요청 번호의 수다. 0이면 적지 않는다.
    uint32 count = 0;
};

// culling 셰이더가 필요한 page를 적는 판과 그 readback이다(Docs/Design/Polyte 4.2절). page마다
// texel 하나이고 큰 값이 남으므로, 요청이 아무리 많아도 넘치지 않는다. PolyteGpu가 하나를 갖는다.
//
// 사용 예(렌더 lane):
//   requests.Collect(device, streaming);              // 스트리밍 갱신 앞
//   requests.RequestReadback(frame);                  // 그래프 기록 전: 직전 그래프의 판
//   auto board = requests.AddBoard(frame, streaming.RequestCount());
//   ... culling pass들이 board.view에 적는다 ...
//
// 스레드: 렌더 lane 전용이다.
class PolytePageRequestsGpu {
public:
    explicit PolytePageRequestsGpu(Allocator& allocator) noexcept;
    PolytePageRequestsGpu(const PolytePageRequestsGpu&) = delete;
    PolytePageRequestsGpu& operator=(const PolytePageRequestsGpu&) = delete;

    // 다 온 판을 streaming에 넘긴다.
    void Collect(graphics::Device& device, PolytePageStreaming& streaming) noexcept;

    // 직전 그래프의 판을 장치에 요청한다. 장치가 기록 중이 아닐 때 부른다.
    void RequestReadback(const SceneGpuFrame& frame) noexcept;

    // 0으로 지운 판을 그래프에 만든다. count가 0이면 readback이 없는 1×1 판이다. 오류: 할당·그래프
    // 오류.
    Result<PolytePageRequestBoard> AddBoard(const SceneGpuFrame& frame, uint32 count) noexcept;

    // 진행 readback을 버리고 판을 넘긴다.
    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

private:
    void ReportFailure(const char* what, ErrorCode error) noexcept;

    Array<uint32> words_;
    // 직전 그래프가 적은 판이다.
    RenderHandle board_;
    usize boardBytes_ = 0;
    SizedReadbackRing readback_;
};

} // namespace rocks::render
