#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <LevelAssets/LevelAssets.module.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssets/MapsSettings.h>

namespace rocks {

namespace {

// LevelAssets 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작할 일은 없고, 맵
// 설정(MapsSettings — Docs/Design/RocksStrata/38-StartupLevel.ko.md STD205)은 HostSettings가 설정
// 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
class LevelAssetsModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<MapsSettings>();
    }
};

} // namespace

Result<void> RegisterLevelAssetsTypes(ModuleRegistration& registration) noexcept {
    return generated::LevelAssets::RegisterModuleTypes(registration);
}

} // namespace rocks

// LevelAssets 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::LevelAssetsModule, LevelAssets)
