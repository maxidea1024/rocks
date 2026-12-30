// TerrainMaterial 모듈의 진입점과 형식 등록이다(Docs/Design/Terrain 14.6.3절 TN5c1).
#include <Core/Move.h>
#include <Core/Module/ModuleEntry.h>
#include <MaterialCompiler/MaterialNodeModule.h>
#include <MaterialSchema/MaterialNodeRegistration.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <TerrainMaterial/TerrainMaterial.module.generated.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

namespace rocks {

namespace {

// 모듈이 올라와 있는 동안 지형 머티리얼 노드를 등록해 둔다(Docs/Design/ModuleLoader 3.2절).
// 등록하지 못하면 모듈도 시작하지 않는다: 노드 없이 쿠킹하면 지형 머티리얼이 모르는 노드 오류로
// 실패하고 다른 머티리얼의 쿠킹 키도 달라진다.
class TerrainMaterialModuleImplementation final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto registered = material::RegisterMaterialNodes(TerrainMaterialNodes(context.Lease()));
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

Result<void> RegisterTerrainMaterialTypes(ModuleRegistration& registration) noexcept {
    return generated::TerrainMaterial::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::TerrainMaterialModuleImplementation, TerrainMaterial)
