#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <RenderBase/EngineShaderHost.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSharedSlots.h>

namespace rocks::render {

namespace {

// Renderer 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.12절, Renderer 22.8절). 호스트가
// EngineShaderHost를 서비스로 올렸으면 렌더러 공유 상수 slot(View·Scene)을 표에 등록한다. 서비스가
// 없으면(쿠커·시험 호스트) 등록하지 않는다. 등록 실패(Freeze 뒤, 다른 선언과 이름 겹침)는 모듈 시작
// 실패다(호스트 구성 오류). 표에 slot 해제가 없어 Shutdown은 등록을 그대로 둔다.
class RendererModule final : public ModuleImplementation {
public:
    // 호스트 설정 읽기 전에 렌더러 CVar를 등록한다(render.gpu_scene.max_instances — 22.9.2절).
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterRendererSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        EngineShaderHost* host = context.Services().Find<EngineShaderHost>();
        if (host == nullptr) {
            return Result<void>::Success();
        }

        return RegisterRendererSharedConstantSlots(host->SharedConstantSlots());
    }

    void Shutdown() noexcept override {
    }
};

} // namespace

} // namespace rocks::render

ROCKS_IMPLEMENT_MODULE(rocks::render::RendererModule, Renderer)
