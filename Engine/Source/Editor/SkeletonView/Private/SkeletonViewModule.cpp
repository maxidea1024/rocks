#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Module/ModuleImplementation.h>
#include <Core/Result.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SkeletonView/SkeletonViewSettings.generated.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::editor {

namespace {

// 뼈대 보기 모듈 객체다(Docs/Design/AnimationGraph 23.8절). 메시 편집기와 애니메이션 편집기가 함께
// 쓰는 사용자 설정을 올린다. 그 밖에는 시작할 것이 없다.
class SkeletonViewModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<SkeletonViewSettings>();
    }

    Result<void> Startup(ModuleStartContext&) noexcept override {
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
    }
};

} // namespace

} // namespace rocks::editor

// SkeletonView 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::SkeletonViewModule, SkeletonView)
