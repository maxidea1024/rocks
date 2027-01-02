// MeshModelingTools 모듈의 진입점과 형식 등록이다(Docs/Design/MeshModeling 1.2절).
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <MeshModelingTools/MeshModelingTools.module.generated.h>
#include <MeshModelingTools/MeshModelingToolsModule.h>
#include <MeshModelingTools/MeshModelingToolsModuleApi.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/Tools/StandardMeshTools.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

Result<void> RegisterMeshModelingToolsTypes(ModuleRegistration& registration) noexcept {
    return generated::MeshModelingTools::RegisterModuleTypes(registration);
}

namespace {

// 도구 목록을 갖고 갖춘 도구를 올린다.
class MeshModelingToolsModule final : public MeshModelingToolsModuleApi {
public:
    MeshModelingToolsModule() noexcept : registry_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        return tools_.Register(registry_, context.Lease());
    }

    void Shutdown() noexcept override {
        tools_.Release();
    }

    MeshToolRegistry& Tools() noexcept override {
        return registry_;
    }

private:
    SystemAllocator allocator_;
    MeshToolRegistry registry_;
    StandardMeshTools tools_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::MeshModelingToolsModule, MeshModelingTools)
