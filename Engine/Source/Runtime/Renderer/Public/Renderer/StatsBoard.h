#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/ReadbackRing.h>
#include <Renderer/SceneGpuFrame.h>

namespace rocks {
class TraceScopeName;
}

namespace rocks::render {

// 판과 함께 기억했다가 내용을 읽을 때 돌려주는 값이다. 뜻은 쓰는 쪽이 정한다.
struct StatsBoardInfo {
    uint32 rows = 0;
    uint32 capacity = 0;
    uint32 frame = 0;
    float bias = 0.0f;
};

// GPU가 센 수를 몇 프레임 뒤에 CPU로 읽는 판(R32Uint 텍스처)이다. CS가 칸마다 수 하나를 적는다.
//
// 사용 예(렌더 lane, 프레임마다):
//   StatsBoardInfo info;
//   while (board.TryRead(device, info)) { ... board.Words()에 줄이 이어져 있다 ... }
//   board.RequestReadback(frame);                     // 그래프 기록 전
//   auto view = board.Create(frame.graph, 4, rows, ClearPassName);
//   ... view에 쓰는 CS ...
//   auto exported = board.Export(frame, StatsBoardInfo{rows, capacity});
class StatsBoard {
public:
    // name은 텍스처의 이름이고 오류를 알릴 때도 쓴다. 문자열 상수여야 한다.
    ROCKS_RENDERER_API StatsBoard(Allocator& allocator, const char* name) noexcept;
    StatsBoard(const StatsBoard&) = delete;
    StatsBoard& operator=(const StatsBoard&) = delete;

    // 0으로 지운 판을 만들고 CS가 쓰는 view를 준다. 오류: 그래프 오류.
    ROCKS_RENDERER_API Result<GraphTextureView>
    Create(RenderGraph& graph, uint32 width, uint32 height, TraceScopeName& clearPass) noexcept;

    // 이 그래프의 판을 읽을 것으로 남긴다. Create한 그래프마다 한 번 부른다.
    ROCKS_RENDERER_API Result<void> Export(const SceneGpuFrame& frame,
                                           const StatsBoardInfo& info) noexcept;

    // 직전 그래프의 판을 장치에 요청한다. 장치가 기록 중이 아닐 때 부른다. 실패하면 Error를 한 번
    // 내고 그 판은 건너뛴다.
    ROCKS_RENDERER_API void RequestReadback(const SceneGpuFrame& frame) noexcept;

    // 다 온 판을 오래된 것부터 하나 읽어 Words에 둔다. 온 것이 없으면 false다.
    ROCKS_RENDERER_API bool TryRead(graphics::Device& device, StatsBoardInfo& info) noexcept;

    Span<const uint32> Words() const noexcept {
        return words_.View();
    }

    // 판과 진행 중인 readback을 놓는다.
    ROCKS_RENDERER_API void Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept;

private:
    void ReportFailure(const char* what, ErrorCode error) noexcept;

    const char* name_;
    // 이 그래프의 판이다.
    GraphTexture texture_;
    uint32 width_ = 0;
    // 직전 그래프가 내보낸 판이다.
    RenderHandle handle_;
    StatsBoardInfo info_;
    usize bytes_ = 0;
    SizedReadbackRing readback_;
    StatsBoardInfo pending_[ReadbackRingSize];
    Array<uint32> words_;
};

} // namespace rocks::render
