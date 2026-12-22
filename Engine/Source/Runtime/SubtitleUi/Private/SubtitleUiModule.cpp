#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SubtitleUi/SubtitleDisplaySubsystem.h>
#include <SubtitleUi/SubtitleUiSettings.generated.h>
#include <SubtitleUi/SubtitleUiSettings.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// SubtitleUi 모듈의 수명 객체다(Docs/Design/AudioSystem 3.59.4절). 설정은 호스트가 설정 파일을 읽기
// 전에 모든 모듈의 RegisterSettings를 부를 때 등록하고, 시작 때 표시 Subsystem을 World catalog에
// 올린다.
class SubtitleUiModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterSubtitleUiSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {SubtitleDisplaySubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "SubtitleUi",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterSubtitleUiSettings(config::ConfigContext& context) noexcept {
    return context.RegisterSettings<SubtitleUiSettings>();
}

const SubtitleUiSettings* FindSubtitleUiSettings(const config::ConfigContext* context) noexcept {
    return context != nullptr ? static_cast<const SubtitleUiSettings*>(
                                    context->FindSettings(GeneratedType<SubtitleUiSettings>::Id()))
                              : nullptr;
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::SubtitleUiModule, SubtitleUi)
