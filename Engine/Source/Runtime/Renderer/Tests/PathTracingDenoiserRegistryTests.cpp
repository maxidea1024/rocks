#include <Renderer/PathTracingDenoiserRegistry.h>
#include <TestSupport/Test.h>

// 경로 추적 잡음 제거기의 등록부 시험이다(Docs/Design/RayScene 11.5절).
using namespace rocks;
namespace path_tracing_denoiser_registry_tests_file {

using namespace rocks::render;

namespace {

Result<UniquePtr<PathTracingDenoiser>> FirstFactory(Allocator&, graphics::Device&) noexcept {
    return Result<UniquePtr<PathTracingDenoiser>>::Failure(ErrorCode::Unsupported);
}

Result<UniquePtr<PathTracingDenoiser>> SecondFactory(Allocator&, graphics::Device&) noexcept {
    return Result<UniquePtr<PathTracingDenoiser>>::Failure(ErrorCode::NotFound);
}

} // namespace

TEST(PathTracingDenoiserRegistry_HoldsOneFactory) {
    PathTracingDenoiserRegistry registry;
    CHECK(registry.Factory() == nullptr);
    CHECK(!registry.Claim(nullptr));
    CHECK(registry.Claim(&FirstFactory) && registry.Claim(&FirstFactory));
    CHECK(!registry.Claim(&SecondFactory) && registry.Factory() == &FirstFactory);
    // 남의 공장은 빼지 않는다.
    registry.Release(&SecondFactory);
    CHECK(registry.Factory() == &FirstFactory);
    registry.Release(&FirstFactory);
    CHECK(registry.Factory() == nullptr);
    CHECK(registry.Claim(&SecondFactory) && registry.Factory() == &SecondFactory);
}

} // namespace path_tracing_denoiser_registry_tests_file
