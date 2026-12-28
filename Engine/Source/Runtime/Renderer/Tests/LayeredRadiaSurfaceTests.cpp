#include <Renderer/LayeredRadiaSurfaceGpu.h>
#include <Shared/LayeredSurfaceLayout.h>
#include <TestSupport/Test.h>

// closure마다 구하는 간접광의 개수(Docs/Design/LayeredSurface 14.1절)의 시험이다.
using namespace rocks;

namespace layered_radia_surface_tests_file {

using render::LayeredMaxClosures;
using render::LayeredRadiaClosureCount;

TEST(LayeredRadiaSurface_CountsClosures) {
    // 보이는 수와 설정 가운데 작은 쪽이다.
    CHECK(LayeredRadiaClosureCount(3, 8) == 3);
    CHECK(LayeredRadiaClosureCount(8, 2) == 2);
    CHECK(LayeredRadiaClosureCount(LayeredMaxClosures, LayeredMaxClosures) == LayeredMaxClosures);
    // 1이면 closure마다 구하지 않는다.
    CHECK(LayeredRadiaClosureCount(1, 8) == 1);
    CHECK(LayeredRadiaClosureCount(8, 1) == 1);
    // 벗어난 값은 범위로 자른다.
    CHECK(LayeredRadiaClosureCount(0, 0) == 1);
    CHECK(LayeredRadiaClosureCount(LayeredMaxClosures + 4, 64) == LayeredMaxClosures);
}

} // namespace layered_radia_surface_tests_file
