#include "ComponentAssetWorldTestSupport.h"

#include <EngineAssets/ComponentAssetLoader.h>

// 컴포넌트 에셋 World 시험 도구의 정의다(ComponentAssetWorldTestSupport.h).
namespace rocks::engine_audio_test {

WorldSubsystemType ComponentAssetSubsystemType() noexcept {
    return ComponentAssetLoader::Type();
}

Result<void> BindComponentAssets(World& world, AssetManager& manager) noexcept {
    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr ? loader->BindManager(manager)
                             : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::engine_audio_test
