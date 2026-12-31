#include "ProductCookLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ProductCookProcessors/PluginCookProcessors.h>

namespace rocks {

namespace {

// ProductCookProcessors 모듈의 수명 객체다(Docs/Design/BuildTargets 3.13절): 플러그인 쿠킹 처리기
// 묶음의 목록을 호스트 서비스로 올린다. 그것을 쓰는 플러그인은 이 모듈에 의존하므로 뒤에 시작하고
// 먼저 내려간다.
class ProductCookProcessorsModule final : public ModuleImplementation {
public:
    ProductCookProcessorsModule() noexcept : pluginSets_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = context.Services().Register(pluginSets_); !registered) {
            Log::Error(LogProductCook,
                       "The plugin cook processors could not be offered as a host service "
                       "({Error})",
                       StringView(ErrorCodeName(registered.Error())));
            return registered;
        }

        services_ = &context.Services();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        (void)services_->Unregister(pluginSets_);
        services_ = nullptr;
    }

private:
    SystemAllocator allocator_;
    PluginCookProcessorRegistry pluginSets_;
    // 목록을 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
};

} // namespace

} // namespace rocks

// ProductCookProcessors 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::ProductCookProcessorsModule, ProductCookProcessors)
