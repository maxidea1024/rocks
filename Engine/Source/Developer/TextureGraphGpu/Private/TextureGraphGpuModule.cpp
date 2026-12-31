#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TextureGraphGpu/TextureGraphShaderTypes.h>

namespace rocks::texturegraph {

namespace {

constexpr LogCategory LogTextureGraphGpu{"TextureGraphGpu"};

// TextureGraphGpu 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.12절). 셰이더 타입을 호스트
// 등록부에 넣는다. 등록 실패는 모듈 시작 실패다.
class TextureGraphGpuModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = shaders_.Startup(context); !registered) {
            Log::Error(LogTextureGraphGpu,
                       "Texture graph shader types could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        shaders_.Shutdown();
    }

private:
    shader::ShaderTypeModuleRegistration shaders_{TextureGraphShaderTypes()};
};

} // namespace

} // namespace rocks::texturegraph

ROCKS_IMPLEMENT_MODULE(rocks::texturegraph::TextureGraphGpuModule, TextureGraphGpu)
