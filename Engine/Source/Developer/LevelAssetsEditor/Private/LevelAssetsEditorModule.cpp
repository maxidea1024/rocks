#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

constexpr LogCategory LogLevelAssetsEditorModule{"LevelAssets"};

// LevelAssetsEditor 모듈의 수명 객체다(Docs/Design/Ignis 14.8.11절): 저장한 인스턴스를 내는 소스의
// 표를 호스트 서비스로 올린다. 표에 넣는 플러그인은 이 모듈에 의존하므로 뒤에 시작하고 먼저
// 내려간다.
class LevelAssetsEditorModule final : public ModuleImplementation {
public:
    LevelAssetsEditorModule() noexcept : instanceSources_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = context.Services().Register(instanceSources_); !registered) {
            Log::Error(LogLevelAssetsEditorModule,
                       "The saved instance sources could not be offered as a host service "
                       "({Error})",
                       StringView(ErrorCodeName(registered.Error())));
            return registered;
        }

        services_ = &context.Services();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        (void)services_->Unregister(instanceSources_);
        services_ = nullptr;
    }

private:
    SystemAllocator allocator_;
    SavedInstanceSourceRegistry instanceSources_;
    // 표를 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
};

} // namespace

} // namespace rocks

// LevelAssetsEditor 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::LevelAssetsEditorModule, LevelAssetsEditor)
