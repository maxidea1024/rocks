#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Renderer/TemporalUpscalerRegistry.h>

#include "Mac/MetalFXFactory.h"
#include "Mac/MetalFXLog.h"

namespace rocks::metalfx {

namespace {

// AppleMetalFXUpscaler 모듈의 진입점이다(Docs/Design/Renderer 50.8b절 UP6c). 시작 때(Default —
// 화면 장치를 만들기 전) 호스트가 올린 업스케일러 등록부에 MetalFX 공장을 넣는다. 공장과 만든
// 어댑터의 코드가 이 모듈 안에 있으므로 실행 중 해제를 거부한다.
class AppleMetalFXUpscalerModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        upscalers_ = context.Services().Find<render::TemporalUpscalerRegistry>();
        if (upscalers_ != nullptr &&
            !upscalers_->Claim(render::TemporalUpscalerMethod::MetalFx, &CreateMetalFXUpscaler)) {
            Log::Warning(LogMetalFX, "Another plugin already provides the MetalFX temporal "
                                     "upscaler; Apple MetalFX is not registered");
            upscalers_ = nullptr;
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (upscalers_ != nullptr) {
            upscalers_->Release(render::TemporalUpscalerMethod::MetalFx, &CreateMetalFXUpscaler);
            upscalers_ = nullptr;
        }
    }

    bool SupportsUnload() const noexcept override {
        return false;
    }

private:
    render::TemporalUpscalerRegistry* upscalers_ = nullptr;
};

} // namespace

} // namespace rocks::metalfx

ROCKS_IMPLEMENT_MODULE(rocks::metalfx::AppleMetalFXUpscalerModule, AppleMetalFXUpscaler)
