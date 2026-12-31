#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <UnrealExchange/UnrealExchange.module.generated.h>
#include <UnrealExchange/UnrealExchangeImporterSet.h>
#include <UnrealExchange/UnrealExchangeTypes.h>

namespace rocks {

namespace {

// 임포터 묶음의 이름이다. 어느 플러그인의 것인지 찾을 수 있게 모듈 이름을 쓴다.
constexpr StringView UnrealExchangeModuleName = "UnrealExchange";

// UnrealExchange 모듈의 수명 객체다(Docs/Design/BuildTargets 3.15절 BD67): 교환 임포터 묶음을
// AssetDatabase의 목록에 올리고 Shutdown에서 뺀다. 그래서 프로젝트가 이 플러그인을 켜면 에디터와
// 명령이 모두 교환 에셋을 다시 가져온다.
class UnrealExchangeModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        // AssetDatabase 모듈이 먼저 시작해 목록을 올렸다.
        registry_ = context.Services().Find<AssetImporterSetRegistry>();
        return registry_ != nullptr ? registry_->Add(UnrealExchangeModuleName,
                                                     &RegisterUnrealExchangeImporters, &importers_)
                                    : Result<void>::Failure(ErrorCode::NotFound);
    }

    void Shutdown() noexcept override {
        (void)registry_->Remove(UnrealExchangeModuleName);
        registry_ = nullptr;
    }

private:
    UnrealExchangeImporterSet importers_;
    AssetImporterSetRegistry* registry_ = nullptr;
};

} // namespace

Result<void> RegisterUnrealExchangeTypes(ModuleRegistration& registration) noexcept {
    return generated::UnrealExchange::RegisterModuleTypes(registration);
}

} // namespace rocks

// UnrealExchange 모듈의 진입점과 리플렉션 등록이다(Docs/Design/ModuleLoader 3.2절, UnrealExchange
// 10.6절 3번 — 임포트 옵션 struct).
ROCKS_IMPLEMENT_MODULE(rocks::UnrealExchangeModule, UnrealExchange)
