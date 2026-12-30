#include "BakeDenoiser.h"
#include "FireflyDenoiser.h"
#include "NoDenoiser.h"
#include "OidnDenoiser.h"

namespace rocks::ignis {

namespace MakeBakeDenoiser_cpp {

template <class Denoiser, class... Arguments>
Result<UniquePtr<BakeDenoiser>> Make(Allocator& allocator, Arguments&... arguments) noexcept {
    auto made = UniquePtr<Denoiser>::TryMake(allocator, arguments...);
    return made ? Result<UniquePtr<BakeDenoiser>>::Success(
                      static_cast<UniquePtr<Denoiser>&&>(made.Value()))
                : Result<UniquePtr<BakeDenoiser>>::Failure(made.Error());
}

} // namespace MakeBakeDenoiser_cpp

Result<UniquePtr<BakeDenoiser>> MakeBakeDenoiser(const BakeSceneSettings& settings,
                                                 BakeMemoryBudget& budget,
                                                 Allocator& allocator) noexcept {
    using namespace MakeBakeDenoiser_cpp;
    if (settings.denoise == LightBakeDenoiseMode::None) {
        return Make<NoDenoiser>(allocator);
    }

    if (settings.denoiser == LightBakeDenoiser::FireflyRemover) {
        return Make<FireflyDenoiser>(allocator);
    }

    if (!OidnDenoiser::IsSupported()) {
        return Result<UniquePtr<BakeDenoiser>>::Failure(ErrorCode::Unsupported);
    }

    return Make<OidnDenoiser>(allocator, budget, allocator);
}

} // namespace rocks::ignis
