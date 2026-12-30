#include <D3D12Graphics/D3D12Device.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Module/ModuleEntry.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::graphics {

namespace {

constexpr LogCategory LogD3D12GraphicsModule{"D3D12Graphics"};

// D3D12Graphics 모듈의 수명 객체다(Docs/Design/RocksStrata 16.12절, ModuleLoader 3.12절). 호스트가
// GraphicsBackendRegistry를 서비스로 올렸으면 D3D12 칸에 장치 생성 함수를 넣고 Shutdown에서 자기
// 것일 때만 뺀다. 서비스가 없으면(backend를 직접 링크하는 호스트) 아무 일도 하지 않는다.
class D3D12GraphicsModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        GraphicsBackendRegistry* registry = context.Services().Find<GraphicsBackendRegistry>();
        if (registry == nullptr) {
            return Result<void>::Success();
        }

        if (!registry->Claim(Backend::D3D12, Factory())) {
            Log::Info(LogD3D12GraphicsModule,
                      "Another D3D12 device factory is already registered; this module stays idle");
            return Result<void>::Success();
        }

        registry_ = registry;
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (registry_ != nullptr) {
            registry_->Release(Backend::D3D12, Factory());
            registry_ = nullptr;
        }
    }

private:
    static GraphicsDeviceFactory Factory() noexcept {
        return &CreateD3D12Device;
    }

    GraphicsBackendRegistry* registry_ = nullptr;
};

} // namespace

} // namespace rocks::graphics

// D3D12Graphics 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::graphics::D3D12GraphicsModule, D3D12Graphics)
