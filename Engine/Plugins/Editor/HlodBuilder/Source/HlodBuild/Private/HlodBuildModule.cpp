#include <Core/Module/ModuleEntry.h>
#include <HlodBuild/StaticMeshSourceConverter.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks {

namespace {

// 메시 Component의 소스 변환을 표에 올린다.
class HlodBuildModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        // HlodBuildInterface 모듈이 먼저 시작해 표를 올렸다.
        sources_ = context.Services().Find<HlodSourceTable>();
        if (sources_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = sources_->Add(meshes_); !added) {
            return added;
        }

        auto added = sources_->Add(splines_);
        if (!added) {
            (void)sources_->Remove(meshes_);
        }

        return added;
    }

    void Shutdown() noexcept override {
        (void)sources_->Remove(splines_);
        (void)sources_->Remove(meshes_);
        sources_ = nullptr;
    }

private:
    StaticMeshSourceConverter meshes_{GeneratedType<StaticMeshComponent>::Id()};
    StaticMeshSourceConverter splines_{GeneratedType<SplineMeshComponent>::Id()};
    HlodSourceTable* sources_ = nullptr;
};

} // namespace

} // namespace rocks

// HlodBuild 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::HlodBuildModule, HlodBuild)
