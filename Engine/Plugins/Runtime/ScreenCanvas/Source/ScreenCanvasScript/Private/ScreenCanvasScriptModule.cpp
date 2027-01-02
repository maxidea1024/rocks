#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScreenCanvasScript/ScreenCanvasScriptBridge.h>

namespace rocks {

namespace {

// ScreenCanvasScript 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). bridge를 목록에 올린다.
class ScreenCanvasScriptModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        return offer_.Offer(context.Services().Find<ScriptBridgeCatalog>(), "ScreenCanvasScript",
                            &ScreenCanvasScriptBridge::Create);
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    ScriptBridgeOffer offer_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScreenCanvasScriptModule, ScreenCanvasScript)
