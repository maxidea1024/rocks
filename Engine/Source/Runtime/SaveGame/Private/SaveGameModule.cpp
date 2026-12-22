#include <Core/Module/ModuleEntry.h>
#include <SaveGame/SaveGame.module.generated.h>
#include <SaveGame/SaveGameModule.h>
#include <SaveGame/SaveGameSubsystem.h>

namespace rocks {

namespace {

// SaveGame 모듈의 수명 객체다. HostSettings가 설정 파일을 읽기 전에 `save.*`를 등록하게 한다
// (Docs/Design/ModuleLoader 3.10절). Subsystem은 호스트가 엔진 설정에 넣는다.
class SaveGameModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterSaveGameSettings(context);
    }
};

} // namespace

Result<void> RegisterSaveGameTypes(ModuleRegistration& registration) noexcept {
    return generated::SaveGame::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::SaveGameModule, SaveGame)
