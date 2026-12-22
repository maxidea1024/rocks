#include "StreamingWorldTestSupport.h"

// WorldStreamingSubsystem의 할당이 하나씩 실패할 때의 시험이다(Docs/Design/WorldStreaming 5.5절
// WS5): 맵이나 셀이 Failed가 되거나 다음 프레임에 이어서 하고, 남는 객체가 없다.
namespace rocks::world_streaming_allocation_tests_file {

using namespace streaming_world_test;

namespace {

// 정한 번째 할당 하나만 실패한다.
class OneFailureAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        if (remaining != 0 && --remaining == 0) {
            failed = true;
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        ++live;
        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        live -= address != nullptr ? 1 : 0;
        return inner_.Deallocate(address);
    }

    // 0이면 실패하지 않는다.
    uint64 remaining = 0;
    int64 live = 0;
    bool failed = false;

private:
    SystemAllocator inner_;
};

// Subsystem 생성 함수는 값을 쥐지 못해 할당기를 여기서 넘긴다.
OneFailureAllocator* gStreamingAllocator = nullptr;

struct StreamingAllocatorScope {
    explicit StreamingAllocatorScope(OneFailureAllocator& allocator) noexcept {
        gStreamingAllocator = &allocator;
    }

    ~StreamingAllocatorScope() {
        gStreamingAllocator = nullptr;
    }
};

Result<UniquePtr<WorldSubsystem>> CreateStreaming(Allocator&) noexcept {
    using Out = Result<UniquePtr<WorldSubsystem>>;
    OneFailureAllocator& allocator = *gStreamingAllocator;
    auto made = UniquePtr<WorldStreamingSubsystem>::TryMake(allocator, allocator);
    return made ? Out::Success(UniquePtr<WorldSubsystem>(Move(made.Value())))
                : Out::Failure(made.Error());
}

// at번째 할당이 실패한 맵을 돌린다. 실패할 할당이 없었으면 거짓이다.
bool RunWithFailure(uint64 at) noexcept {
    OneFailureAllocator allocator;
    {
        StreamingAllocatorScope installed(allocator);
        StreamingScene scene({.cells = 2, .createStreaming = &CreateStreaming});
        CHECK(scene.ready);
        if (!scene.ready) {
            return false;
        }

        allocator.remaining = at;
        // 스트리밍의 실패는 World Tick의 실패가 아니다.
        CHECK(scene.Frame());
        scene.MoveTo(1);
        CHECK(scene.Frame());
        allocator.remaining = 0;
        CHECK(scene.Frames(2));
        if (scene.streaming->State() == WorldStreamingState::Failed) {
            CHECK(allocator.failed && scene.streaming->Cells().IsEmpty());
        } else {
            CHECK(scene.streaming->State() == WorldStreamingState::Running);
            CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
            if (scene.StateOf(1) == StreamingCellState::Failed) {
                CHECK(allocator.failed && scene.streaming->CellError(1) == ErrorCode::OutOfMemory);
                // 벗어났다가 돌아오면 다시 읽는다.
                scene.MoveTo(0);
                CHECK(scene.Frame());
                scene.MoveTo(1);
                CHECK(scene.Frames(2));
            }

            CHECK(scene.StateOf(1) == StreamingCellState::Activated);
        }
    }

    CHECK(allocator.live == 0);
    return allocator.failed;
}

} // namespace

TEST(WorldStreaming_SurvivesAllocationFailures) {
    uint64 at = 1;
    while (RunWithFailure(at)) {
        ++at;
    }

    // 실패시킬 할당이 하나도 없으면 시험이 아무것도 보지 않은 것이다.
    CHECK(at > 1);
}

} // namespace rocks::world_streaming_allocation_tests_file
