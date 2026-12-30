#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlumeRender/PlumeSceneSubsystem.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

// PlumeRender 모듈 수명
// 객체다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4절). 시작 때
// PlumeSceneSubsystem을 World catalog에 올린다(EnginePlume과 같은 방식 — 이 모듈을 싣지 않는 전용
// 서버에는 장면 표현이 없다).
namespace rocks {

namespace {

class PlumeRenderModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {PlumeSceneSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "PlumeRender",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::PlumeRenderModule, PlumeRender)
