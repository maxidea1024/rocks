#include "AssetImportLog.h"

#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

// AssetDatabase 모듈의 수명 객체다(Docs/Design/MeshEditor 10.12절 2, BuildTargets 3.13절): 임포터
// 묶음과 에셋 타입 hook 묶음의 목록을 호스트 서비스로 올린다. 그것을 쓰는 플러그인은 이 모듈에
// 의존하므로 뒤에 시작하고 먼저 내려간다.
class AssetDatabaseModule final : public ModuleImplementation {
public:
    AssetDatabaseModule() noexcept : importerSets_(allocator_), hookSets_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = context.Services().Register(importerSets_); !registered) {
            Log::Error(LogAssetImport,
                       "The asset importer sets could not be offered as a host service ({Error})",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto registered = context.Services().Register(hookSets_); !registered) {
            Log::Error(LogAssetImport,
                       "The asset type hook sets could not be offered as a host service ({Error})",
                       ErrorCodeName(registered.Error()));
            (void)context.Services().Unregister(importerSets_);
            return registered;
        }

        services_ = &context.Services();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        (void)services_->Unregister(hookSets_);
        (void)services_->Unregister(importerSets_);
        services_ = nullptr;
    }

private:
    SystemAllocator allocator_;
    AssetImporterSetRegistry importerSets_;
    AssetTypeHookSetRegistry hookSets_;
    // 목록을 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
};

} // namespace

} // namespace rocks

// AssetDatabase 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AssetDatabaseModule, AssetDatabase)
