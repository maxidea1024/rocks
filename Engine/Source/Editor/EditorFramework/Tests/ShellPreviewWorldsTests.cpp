#include "../Private/Rendering/ShellPreviewWorlds.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 셸 미리보기 World 서비스 시험이다(Docs/Design/RocksStrata 48.4절 2): 렌더 재료가 없으면
// NotReady, 프레임 갱신을 더한 순서로 부름, 갱신 도중에 빼고 더하기, 같은 것 두 번 거절.
namespace shell_preview_worlds_tests_file {

using namespace rocks;
using editor::PreviewWorldFrameClient;
using editor::ShellPreviewWorlds;

namespace {

// 부른 수를 세고, 정하면 갱신 도중에 다른 client를 빼거나 더한다.
struct CountingClient final : PreviewWorldFrameClient {
    void UpdateFrame(double seconds) noexcept override {
        ++calls;
        lastSeconds = seconds;
        if (host != nullptr && removes != nullptr) {
            host->RemoveFrameClient(*removes);
        }

        if (host != nullptr && adds != nullptr) {
            CHECK(host->AddFrameClient(*adds));
            adds = nullptr;
        }
    }

    ShellPreviewWorlds* host = nullptr;
    PreviewWorldFrameClient* removes = nullptr;
    PreviewWorldFrameClient* adds = nullptr;
    int32 calls = 0;
    double lastSeconds = -1.0;
};

} // namespace

TEST(ShellPreviewWorlds_NeedsSceneRendering) {
    SystemAllocator allocator;
    ShellPreviewWorlds previews(allocator, {});
    CHECK(!previews.IsReady());
    CHECK(previews.MakeWorld("Preview").Error() == ErrorCode::NotReady);
}

TEST(ShellPreviewWorlds_FrameClients) {
    SystemAllocator allocator;
    ShellPreviewWorlds previews(allocator, {});
    CountingClient first;
    CountingClient second;
    CountingClient late;
    REQUIRE(previews.AddFrameClient(first));
    REQUIRE(previews.AddFrameClient(second));
    CHECK(previews.AddFrameClient(first).Error() == ErrorCode::AlreadyExists);
    CHECK(previews.FrameClientCount() == 2);

    constexpr double frame = 0.25;
    previews.UpdateFrames(frame);
    CHECK(first.calls == 1 && second.calls == 1);
    CHECK(second.lastSeconds == frame);

    // 갱신 도중에 뒤의 것을 빼면 이번 프레임부터 부르지 않고, 더한 것은 다음 프레임부터다.
    first.host = &previews;
    first.removes = &second;
    first.adds = &late;
    previews.UpdateFrames(frame);
    CHECK(first.calls == 2 && second.calls == 1 && late.calls == 0);
    CHECK(previews.FrameClientCount() == 2);

    // 자기 자신을 빼도 된다.
    first.removes = &first;
    previews.UpdateFrames(frame);
    CHECK(first.calls == 3 && late.calls == 1);
    CHECK(previews.FrameClientCount() == 1);

    // 없는 것을 빼는 일은 무시한다.
    previews.RemoveFrameClient(first);
    previews.RemoveFrameClient(late);
    CHECK(previews.FrameClientCount() == 0);
    previews.UpdateFrames(frame);
    CHECK(late.calls == 1);
}

} // namespace shell_preview_worlds_tests_file
