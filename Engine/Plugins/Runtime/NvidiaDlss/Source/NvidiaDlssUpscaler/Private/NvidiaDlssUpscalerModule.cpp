#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <Graphics/VulkanExtensionRequests.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Renderer/TemporalUpscalerRegistry.h>

#include "Win64/NvidiaDlssLog.h"
#include "Win64/NvidiaDlssSettings.h"
#include "Win64/NvidiaDlssUpscaler.h"
#include "Win64/NvidiaDlssVulkanExtensions.h"

namespace rocks::dlss {

namespace {

// 모듈이 시작해 있는 동안의 신원이다. 공장은 인자가 정해진 함수 포인터(TemporalUpscalerFactory)라
// 모듈 안 상태로 넘긴다(모듈은 내려가지 않고 Shutdown이 공장을 먼저 뺀다).
const NvidiaDlssIdentity* ActiveIdentity = nullptr;

Result<UniquePtr<render::TemporalUpscalerAdapter>>
CreateDlssUpscaler(Allocator& allocator, graphics::Device& device) noexcept {
    return NvidiaDlssUpscaler::Create(allocator, device, ActiveIdentity);
}

// NvidiaDlssUpscaler 모듈의 진입점이다(Docs/Design/Renderer 50.7절 UP3c·UP3d, ModuleLoader 3.2절).
// 시작 때(Default — 엔진 묶음, Renderer 뒤. 설정은 봉인됐고 화면 장치는 Engine::Initialize 뒤에
// 만든다) 신원을 읽고, 호스트가 올린 업스케일러 등록부에 Dlss
// 공장을, Vulkan 확장 요청 등록부에 NGX 확장 provider를 넣는다(신원이 없으면 provider는 넣지 않고
// 공장은 쓸 수 없음 어댑터를 낸다 — 고르기가 Unsupported Warning). 공장·provider·만든 어댑터의
// 코드가 이 모듈 안에 있으므로 실행 중 해제를 거부한다.
class NvidiaDlssUpscalerModule final : public ModuleImplementation {
public:
    // 설정 파일을 읽기 전에 부팅 CVar를 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterNvidiaDlssSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        const bool identified = static_cast<bool>(
            ReadNvidiaDlssIdentity(context.Services().Find<config::ConfigContext>(), identity_));
        ActiveIdentity = &identity_;
        upscalers_ = context.Services().Find<render::TemporalUpscalerRegistry>();
        if (upscalers_ != nullptr &&
            !upscalers_->Claim(render::TemporalUpscalerMethod::Dlss, &CreateDlssUpscaler)) {
            Log::Warning(LogNvidiaDlss, "Another plugin already provides the Dlss temporal "
                                        "upscaler; NVIDIA DLSS is not registered");
            upscalers_ = nullptr;
        }

        extensions_ =
            identified ? context.Services().Find<graphics::VulkanExtensionRequests>() : nullptr;
        if (extensions_ != nullptr) {
            if (auto added = extensions_->Add(provider_); !added) {
                Log::Warning(LogNvidiaDlss,
                             "NVIDIA DLSS could not register its Vulkan extensions ({Error}); "
                             "DLSS may be unsupported on Vulkan",
                             ErrorCodeName(added.Error()));
                extensions_ = nullptr;
            }
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (upscalers_ != nullptr) {
            upscalers_->Release(render::TemporalUpscalerMethod::Dlss, &CreateDlssUpscaler);
            upscalers_ = nullptr;
        }

        if (extensions_ != nullptr) {
            extensions_->Remove(provider_);
            extensions_ = nullptr;
        }

        ActiveIdentity = nullptr;
    }

    bool SupportsUnload() const noexcept override {
        return false;
    }

private:
    NvidiaDlssIdentity identity_;
    NvidiaDlssVulkanExtensions provider_{identity_};
    render::TemporalUpscalerRegistry* upscalers_ = nullptr;
    graphics::VulkanExtensionRequests* extensions_ = nullptr;
};

} // namespace

} // namespace rocks::dlss

ROCKS_IMPLEMENT_MODULE(rocks::dlss::NvidiaDlssUpscalerModule, NvidiaDlssUpscaler)
