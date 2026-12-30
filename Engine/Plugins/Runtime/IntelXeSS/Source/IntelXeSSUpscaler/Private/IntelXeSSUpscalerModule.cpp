#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <Graphics/VulkanExtensionRequests.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Renderer/TemporalUpscalerRegistry.h>

#include "Win64/IntelXeSSLibrary.h"
#include "Win64/IntelXeSSLog.h"
#include "Win64/IntelXeSSUpscaler.h"
#include "Win64/IntelXeSSVulkanExtensions.h"

namespace rocks::xess {

namespace {

// 모듈이 시작해 있는 동안의 라이브러리다. 공장은 인자가 정해진 함수
// 포인터(TemporalUpscalerFactory)라 모듈 안 상태로 넘긴다(모듈은 내려가지 않고 Shutdown이 공장을
// 먼저 뺀다).
IntelXeSSLibrary* ActiveLibrary = nullptr;
// Vulkan 확장 요청 등록부에 넣은 provider다(넣지 못했으면 null — Vulkan XeSS는 Unsupported).
const IntelXeSSVulkanExtensions* ActiveVulkanProvider = nullptr;

Result<UniquePtr<render::TemporalUpscalerAdapter>>
CreateXeSSUpscaler(Allocator& allocator, graphics::Device& device) noexcept {
    return IntelXeSSUpscaler::Create(allocator, device, ActiveLibrary, ActiveVulkanProvider);
}

// IntelXeSSUpscaler 모듈의 진입점이다(Docs/Design/Renderer 50.8절 UP4d, ModuleLoader 3.2절). 시작
// 때(Default — 엔진 묶음, Renderer 뒤. 화면 장치는 Engine::Initialize 뒤에 만든다) 호스트가 올린
// 업스케일러 등록부에 XeSS 공장을, Vulkan 확장 요청 등록부에 XeSS
// 확장·기능 provider를 넣는다. libxess.dll은 처음 쓸 때 연다(provider 질의 또는 공장 — 없으면
// 공장이 쓸 수 없음 어댑터를 내고 고르기가 Unsupported Warning). 공장·provider·만든 어댑터의 코드가
// 이 모듈 안에 있으므로 실행 중 해제를 거부한다.
class IntelXeSSUpscalerModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        ActiveLibrary = &library_;
        upscalers_ = context.Services().Find<render::TemporalUpscalerRegistry>();
        if (upscalers_ != nullptr &&
            !upscalers_->Claim(render::TemporalUpscalerMethod::XeSS, &CreateXeSSUpscaler)) {
            Log::Warning(LogIntelXeSS, "Another plugin already provides the XeSS temporal "
                                       "upscaler; Intel XeSS is not registered");
            upscalers_ = nullptr;
        }

        extensions_ = context.Services().Find<graphics::VulkanExtensionRequests>();
        if (extensions_ != nullptr) {
            if (auto added = extensions_->Add(provider_); !added) {
                Log::Warning(LogIntelXeSS,
                             "Intel XeSS could not register its Vulkan extensions ({Error}); "
                             "XeSS may be unsupported on Vulkan",
                             ErrorCodeName(added.Error()));
                extensions_ = nullptr;
            } else {
                ActiveVulkanProvider = &provider_;
            }
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (upscalers_ != nullptr) {
            upscalers_->Release(render::TemporalUpscalerMethod::XeSS, &CreateXeSSUpscaler);
            upscalers_ = nullptr;
        }

        if (extensions_ != nullptr) {
            extensions_->Remove(provider_);
            extensions_ = nullptr;
        }

        ActiveVulkanProvider = nullptr;
        ActiveLibrary = nullptr;
    }

    bool SupportsUnload() const noexcept override {
        return false;
    }

private:
    IntelXeSSLibrary library_;
    IntelXeSSVulkanExtensions provider_{library_};
    render::TemporalUpscalerRegistry* upscalers_ = nullptr;
    graphics::VulkanExtensionRequests* extensions_ = nullptr;
};

} // namespace

} // namespace rocks::xess

ROCKS_IMPLEMENT_MODULE(rocks::xess::IntelXeSSUpscalerModule, IntelXeSSUpscaler)
