#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Module/ModuleEntry.h>
#include <GltfImporter/GltfImporterSet.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

// 이 플러그인의 임포터 묶음 이름이다(로그).
constexpr StringView GltfImporterSetName = "glTF";

// GltfImporter 모듈의 수명 객체다(Docs/Design/MeshEditor 10.12절 2): 임포터 묶음을 AssetDatabase의
// 목록에 올리고 Shutdown에서 뺀다.
class GltfImporterModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        // AssetDatabase 모듈이 먼저 시작해 목록을 올렸다.
        registry_ = context.Services().Find<AssetImporterSetRegistry>();
        return registry_ != nullptr
                   ? registry_->Add(GltfImporterSetName, &RegisterGltfImporters, &importers_)
                   : Result<void>::Failure(ErrorCode::NotFound);
    }

    void Shutdown() noexcept override {
        (void)registry_->Remove(GltfImporterSetName);
        registry_ = nullptr;
    }

private:
    GltfImporterSet importers_;
    AssetImporterSetRegistry* registry_ = nullptr;
};

} // namespace

} // namespace rocks

// GltfImporter 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::GltfImporterModule, GltfImporter)
