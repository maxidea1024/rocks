#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>

namespace rocks::editor {

namespace {

// SettingsEditor 모듈 객체다(Docs/Design/RocksStrata 31장): 절 덮어쓰기 등록부를 갖고
// SettingsEditorModuleApi로 내놓는다. 패널 둘·Edit 메뉴 항목은 ST5g4가 더한다.
class SettingsEditorModule final : public SettingsEditorModuleApi {
public:
    SettingsEditorModule() noexcept : sections_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        (void)context;
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
    }

    SettingsSections& Sections() noexcept override {
        return sections_;
    }

private:
    SystemAllocator allocator_;
    SettingsSections sections_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::SettingsEditorModule, SettingsEditor)
