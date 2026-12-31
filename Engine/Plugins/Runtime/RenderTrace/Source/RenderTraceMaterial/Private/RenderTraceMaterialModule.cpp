// RenderTraceMaterial 모듈의 진입점과 형식 등록이다(Docs/Design/MaterialSystem 21.4절 RT2).
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeRegistration.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <RenderTraceMaterial/RenderTraceMaterial.module.generated.h>
#include <RenderTraceMaterial/RenderTraceMaterialModule.h>
#include <RenderTraceMaterial/RenderTraceMaterialNodes.h>

namespace rocks {

namespace {

// 모듈이 올라와 있는 동안 노드를 등록해 둔다(Docs/Design/ModuleLoader 3.2절). 등록하지 못하면
// 모듈도 시작하지 않는다: 노드 없이 쿠킹하면 출력이 빠진 머티리얼이 경고만 남기고 만들어진다.
class RenderTraceMaterialModuleImplementation final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto registered =
            material::RegisterMaterialNodes(RenderTraceMaterialNodes(context.Lease()));
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        nodes_ = Move(registered.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        nodes_.Reset();
    }

private:
    material::MaterialNodeRegistration nodes_;
};

} // namespace

Result<void> RegisterRenderTraceMaterialTypes(ModuleRegistration& registration) noexcept {
    return generated::RenderTraceMaterial::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::RenderTraceMaterialModuleImplementation, RenderTraceMaterial)
