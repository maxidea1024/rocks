#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

constexpr LogCategory LogHlodBuildInterface{"Hlod"};

// 소스 변환과 빌더의 표를 호스트 서비스로 올린다. 등록하는 모듈은 이 모듈에 의존하므로 뒤에
// 시작하고 먼저 내려간다.
class HlodBuildInterfaceModule final : public ModuleImplementation {
public:
    HlodBuildInterfaceModule() noexcept : sources_(allocator_), builders_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = context.Services().Register(sources_); !registered) {
            Log::Error(
                LogHlodBuildInterface,
                "The HLOD source converters could not be offered as a host service ({Error})",
                ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto registered = context.Services().Register(builders_); !registered) {
            (void)context.Services().Unregister(sources_);
            Log::Error(LogHlodBuildInterface,
                       "The HLOD builders could not be offered as a host service ({Error})",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        services_ = &context.Services();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        (void)services_->Unregister(builders_);
        (void)services_->Unregister(sources_);
        services_ = nullptr;
    }

private:
    SystemAllocator allocator_;
    HlodSourceTable sources_;
    HlodBuilderTable builders_;
    // 두 표를 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
};

} // namespace

} // namespace rocks

// HlodBuildInterface 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::HlodBuildInterfaceModule, HlodBuildInterface)
