#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderData/PostSettings.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/TemporalUpscalerRegistry.h>
#include <TestSupport/Test.h>

// 플러그인 업스케일러 공장 등록부 시험이다(Docs/Design/Renderer 50.7절 UP3c 8): 플러그인 방식만
// 받기(Builtin·Fsr·범위 밖·null 거부), 같은 공장 다시 참·다른 공장 거짓, 남의 공장 Release 무시,
// 놓은 뒤 다른 공장.
using namespace rocks;
namespace temporal_upscaler_registry_tests_file {

using namespace rocks::render;

namespace {

Result<UniquePtr<TemporalUpscalerAdapter>> FirstFactory(Allocator&, graphics::Device&) noexcept {
    return Result<UniquePtr<TemporalUpscalerAdapter>>::Failure(ErrorCode::Unsupported);
}

Result<UniquePtr<TemporalUpscalerAdapter>> SecondFactory(Allocator&, graphics::Device&) noexcept {
    return Result<UniquePtr<TemporalUpscalerAdapter>>::Failure(ErrorCode::NotFound);
}

} // namespace

TEST(TemporalUpscalerRegistry_ClaimsOnlyPluginMethods) {
    TemporalUpscalerRegistry registry;
    CHECK(!registry.Claim(TemporalUpscalerMethod::Builtin, &FirstFactory));
    CHECK(!registry.Claim(TemporalUpscalerMethod::Fsr, &FirstFactory));
    CHECK(!registry.Claim(TemporalUpscalerMethod::SuperResolution, &FirstFactory));
    CHECK(!registry.Claim(static_cast<TemporalUpscalerMethod>(TemporalUpscalerMethodCount),
                          &FirstFactory));
    CHECK(!registry.Claim(TemporalUpscalerMethod::Dlss, nullptr));
    CHECK(registry.Factory(TemporalUpscalerMethod::Builtin) == nullptr);
    CHECK(registry.Factory(TemporalUpscalerMethod::Fsr) == nullptr);
    CHECK(registry.Factory(static_cast<TemporalUpscalerMethod>(200)) == nullptr);

    CHECK(registry.Claim(TemporalUpscalerMethod::Dlss, &FirstFactory));
    CHECK(registry.Claim(TemporalUpscalerMethod::XeSS, &SecondFactory));
    CHECK(registry.Claim(TemporalUpscalerMethod::MetalFx, &FirstFactory));
    CHECK(registry.Factory(TemporalUpscalerMethod::MetalFx) == &FirstFactory);
    CHECK(registry.Factory(TemporalUpscalerMethod::Dlss) == &FirstFactory);
    CHECK(registry.Factory(TemporalUpscalerMethod::XeSS) == &SecondFactory);
}

TEST(TemporalUpscalerRegistry_ConflictsAndRelease) {
    TemporalUpscalerRegistry registry;
    CHECK(registry.Claim(TemporalUpscalerMethod::Dlss, &FirstFactory));
    // 같은 공장은 다시 참, 다른 공장은 거짓이고 그대로 둔다.
    CHECK(registry.Claim(TemporalUpscalerMethod::Dlss, &FirstFactory));
    CHECK(!registry.Claim(TemporalUpscalerMethod::Dlss, &SecondFactory));
    CHECK(registry.Factory(TemporalUpscalerMethod::Dlss) == &FirstFactory);

    // 남의 공장으로 Release하면 아무것도 하지 않는다.
    registry.Release(TemporalUpscalerMethod::Dlss, &SecondFactory);
    CHECK(registry.Factory(TemporalUpscalerMethod::Dlss) == &FirstFactory);

    // 놓은 뒤에는 다른 공장이 넣는다.
    registry.Release(TemporalUpscalerMethod::Dlss, &FirstFactory);
    CHECK(registry.Factory(TemporalUpscalerMethod::Dlss) == nullptr);
    CHECK(registry.Claim(TemporalUpscalerMethod::Dlss, &SecondFactory));
    CHECK(registry.Factory(TemporalUpscalerMethod::Dlss) == &SecondFactory);

    // 엔진 방식 Release는 무시한다.
    registry.Release(TemporalUpscalerMethod::Fsr, &SecondFactory);
    CHECK(registry.Factory(TemporalUpscalerMethod::Dlss) == &SecondFactory);
}
} // namespace temporal_upscaler_registry_tests_file
