#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Module/ModuleEntry.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <UsdImporter/UsdImporterSet.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

#include "UsdMeshReader.h"
#include "UsdSourceInspection.h"

namespace rocks {

namespace {

// 임포터 묶음의 이름이다. 어느 플러그인의 것인지 찾을 수 있게 모듈 이름을 쓴다.
constexpr StringView UsdImporterModuleName = "UsdImporter";

// 메시 파일 읽기의 이름이다(로그).
constexpr StringView UsdMeshReaderName = "USD";

// UsdImporter 모듈의 수명 객체다(Docs/Design/MeshEditor 10.12절 2): 임포터 묶음을 AssetDatabase의
// 목록에, 메시 파일 읽기를 MeshTools의 목록에(10.14절 1) 올리고 Shutdown에서 뺀다.
class UsdImporterModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        // AssetDatabase·MeshTools 모듈이 먼저 시작해 목록을 올렸다.
        registry_ = context.Services().Find<AssetImporterSetRegistry>();
        readers_ = context.Services().Find<MeshFileReaderRegistry>();
        if (registry_ == nullptr || readers_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = registry_->Add(UsdImporterModuleName, &RegisterUsdImporters, &importers_);
            !added) {
            return added;
        }

        auto added = readers_->Add({.name = UsdMeshReaderName,
                                    .extensions = mesh_import::UsdExtensions,
                                    .read = &mesh_import::ReadUsd,
                                    .inspect = &mesh_import::InspectUsd});
        if (!added) {
            (void)registry_->Remove(UsdImporterModuleName);
        }

        return added;
    }

    void Shutdown() noexcept override {
        (void)readers_->Remove(UsdMeshReaderName);
        (void)registry_->Remove(UsdImporterModuleName);
        readers_ = nullptr;
        registry_ = nullptr;
    }

private:
    UsdImporterSet importers_;
    AssetImporterSetRegistry* registry_ = nullptr;
    MeshFileReaderRegistry* readers_ = nullptr;
};

} // namespace

} // namespace rocks

// UsdImporter 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::UsdImporterModule, UsdImporter)
