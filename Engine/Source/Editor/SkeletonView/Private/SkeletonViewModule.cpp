#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Result.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SkeletonView/RelatedAssetHistory.h>
#include <SkeletonView/SkeletonViewModuleApi.h>
#include <SkeletonView/SkeletonViewSettings.generated.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::editor {

namespace {

// 뼈대 보기 모듈 객체다(Docs/Design/AnimationGraph 23.8절). 메시 편집기와 애니메이션 편집기가 함께
// 쓰는 사용자 설정을 올리고, 두 편집기의 관련 에셋 줄이 함께 쓰는 기록을
// 갖는다(Docs/Design/MeshEditor 20.3절).
class SkeletonViewModule final : public SkeletonViewModuleApi {
public:
    SkeletonViewModule() noexcept : relatedAssets_(allocator_) {
    }

    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<SkeletonViewSettings>();
    }

    Result<void> Startup(ModuleStartContext&) noexcept override {
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
    }

    RelatedAssetHistory& RelatedAssets() noexcept override {
        return relatedAssets_;
    }

private:
    SystemAllocator allocator_;
    RelatedAssetHistory relatedAssets_;
};

} // namespace

} // namespace rocks::editor

// SkeletonView 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::SkeletonViewModule, SkeletonView)
