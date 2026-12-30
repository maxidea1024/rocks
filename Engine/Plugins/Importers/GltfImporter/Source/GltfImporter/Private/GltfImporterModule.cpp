#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Module/ModuleEntry.h>
#include <GltfImporter/GltfImporterSet.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

#include "GltfMeshReader.h"
#include "GltfSourceInspection.h"

namespace rocks {

namespace {

// 이 플러그인의 임포터 묶음과 메시 파일 읽기의 이름이다(로그).
constexpr StringView GltfImporterSetName = "glTF";

// GltfImporter 모듈의 수명 객체다(Docs/Design/MeshEditor 10.12절 2): 임포터 묶음을 AssetDatabase의
// 목록에, 메시 파일 읽기를 MeshTools의 목록에(10.14절 1) 올리고 Shutdown에서 뺀다.
class GltfImporterModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        // AssetDatabase·MeshTools 모듈이 먼저 시작해 목록을 올렸다.
        registry_ = context.Services().Find<AssetImporterSetRegistry>();
        readers_ = context.Services().Find<MeshFileReaderRegistry>();
        if (registry_ == nullptr || readers_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = registry_->Add(GltfImporterSetName, &RegisterGltfImporters, &importers_);
            !added) {
            return added;
        }

        auto added = readers_->Add({.name = GltfImporterSetName,
                                    .extensions = mesh_import::GltfExtensions,
                                    .read = &mesh_import::ReadGltf,
                                    .inspect = &mesh_import::InspectGltf});
        if (!added) {
            (void)registry_->Remove(GltfImporterSetName);
        }

        return added;
    }

    void Shutdown() noexcept override {
        (void)readers_->Remove(GltfImporterSetName);
        (void)registry_->Remove(GltfImporterSetName);
        readers_ = nullptr;
        registry_ = nullptr;
    }

private:
    GltfImporterSet importers_;
    AssetImporterSetRegistry* registry_ = nullptr;
    MeshFileReaderRegistry* readers_ = nullptr;
};

} // namespace

} // namespace rocks

// GltfImporter 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::GltfImporterModule, GltfImporter)
