#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderTypeRegistry.h>

namespace rocks::render {

namespace {

constexpr LogCategory LogRendererShadersModule{"RendererShaders"};

// RendererShaders 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.12절, Renderer 21.2절). 호스트가
// 셰이더 타입 등록부를 서비스로 올렸으면 렌더러 셰이더 타입과 정적 메시 정점 입력 타입을 등록한다.
// 쿠커는 엔진 모듈 묶음을 시작해 이 타입을 본다(Renderer 3.2절 개정 14). 등록 실패는 모듈 시작
// 실패다.
class RendererShadersModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = shaders_.Startup(context); !registered) {
            Log::Error(LogRendererShadersModule,
                       "Renderer shader types could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        shaders_.Shutdown();
    }

private:
    shader::ShaderTypeModuleRegistration shaders_{RendererShaderTypes(),
                                                  RendererVertexInputTypes()};
};

} // namespace

} // namespace rocks::render

ROCKS_IMPLEMENT_MODULE(rocks::render::RendererShadersModule, RendererShaders)
