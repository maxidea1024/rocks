#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/LaneTransfer.h>
#include <Platform/Sync.h>
#include <TextureGraphGpu/TextureGraphGpuRunner.h>
#include <TextureGraphTools/TextureGraphProgram.h>
#include <TextureGraphTools/TextureImage.h>

// TextureGraphGpuQueue가 두 스레드에서 함께 쓰는 상태와 렌더 lane 작업이다.
namespace rocks::render {

class RenderLaneContext;

} // namespace rocks::render

namespace rocks::texturegraph {

struct TextureGraphGpuState {
    enum class Phase : uint8 {
        // 렌더 lane이 아직 보지 않았다.
        Posted,
        // GPU가 끝나기를 기다린다.
        Reading,
        Done,
        Failed
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : image(allocator) {
        }

        uint64 id = 0;
        Phase phase = Phase::Posted;
        // 받을 쪽이 없다. 렌더 lane이 지운다.
        bool cancelled = false;
        ErrorCode error = ErrorCode::None;
        TextureGraphGpuRunner::Pending pending;
        TextureImage image;
    };

    explicit TextureGraphGpuState(Allocator& stateAllocator) noexcept
        : allocator(stateAllocator), entries(stateAllocator) {
    }

    // id의 칸이다. 없으면 null이다. gate를 잡고 부른다.
    Entry* Find(uint64 id) noexcept;
    void Remove(uint64 id) noexcept;

    Allocator& allocator;
    platform::Mutex gate;
    // 아래 셋은 gate가 지킨다.
    Array<Entry> entries;
    bool collectPosted = false;
    bool unsupported = false;
    // 렌더 lane만 쓴다.
    UniquePtr<TextureGraphGpuRunner> runner;
};

struct TextureGraphGpuSubmitTask {
    SharedPtr<TextureGraphGpuState> state;
    uint64 id = 0;
    TextureGraphProgram program;
};

struct TextureGraphGpuStateTask {
    SharedPtr<TextureGraphGpuState> state;
    // 끝나지 않은 GPU 일을 기다린다.
    bool waits = false;
};

// 계산을 제출한다.
void SubmitTextureGraphOnLane(render::RenderLaneContext& context,
                              TextureGraphGpuSubmitTask& task) noexcept;
// 끝난 결과를 읽어 둔다.
void CollectTextureGraphsOnLane(render::RenderLaneContext& context,
                                TextureGraphGpuStateTask& task) noexcept;
// 장치의 것을 모두 돌려준다.
void CloseTextureGraphsOnLane(render::RenderLaneContext& context,
                              TextureGraphGpuStateTask& task) noexcept;

} // namespace rocks::texturegraph

ROCKS_LANE_TRANSFERABLE(rocks::texturegraph::TextureGraphGpuSubmitTask);
ROCKS_LANE_TRANSFERABLE(rocks::texturegraph::TextureGraphGpuStateTask);
