#include "MaterialCookLog.h"

#include <Core/Module/ModuleEntry.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

// MaterialCook 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절, MaterialSystem 12.8절 MS3d4).
// Startup이 머티리얼 셰이더 묶음 원천을 프로세스 원천 표(MaterialShaderBundleSources)에 명시
// 등록하고 Shutdown이 뺀다(정적 초기화 순서에 기대지 않는다 — ShaderSystem 12.3.1절 SSD41). 이미
// 다른 원천이 있거나(시험의 가짜 원천) 표가 사용 중이면 Warning만 남기고 등록하지 않은 채 시작한다.
// Shutdown은 개발 묶음 표(DevelopmentMaterialBundles)에 올린 snapshot도 놓는다.
namespace rocks {

namespace {

class MaterialCookModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        (void)context;
        if (auto registered =
                shader::MaterialShaderBundleSources().Register(MaterialCookShaderBundles());
            !registered) {
            Log::Warning(LogMaterialCook,
                         "The material shader bundle source is not registered ({Error}); another "
                         "source is registered or a cook is running",
                         ErrorCodeName(registered.Error()));
            return Result<void>::Success();
        }

        registered_ = true;
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (registered_) {
            (void)shader::MaterialShaderBundleSources().Unregister(MaterialCookShaderBundles());
        }

        registered_ = false;
        // 프로세스 묶음 표(ShaderCompiler 소유 — 이 모듈보다 늦게 내려간다)의 snapshot은 이 모듈의
        // 코드와 allocator로 만들었다. 남겨 두면 표가 부서질 때 이미 내려간 코드를 부른다.
        shader::DevelopmentMaterialBundles().Reset();
    }

private:
    bool registered_ = false;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::MaterialCookModule, MaterialCook)
