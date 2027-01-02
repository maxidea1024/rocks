#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

HlodActor::HlodActor(Allocator& allocator) noexcept : Actor(allocator) {
}

HlodActor::~HlodActor() noexcept = default;

Result<void> HlodActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&HlodActor::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

} // namespace rocks
