#include "SettingsSessionHost.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Platform/File.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>

namespace rocks::editor {

namespace {

// SettingsEditor 모듈 객체다(Docs/Design/RocksStrata 31장): 절 덮어쓰기 등록부와 설정 세션
// 수명(세부 11)을 갖고 등록부를 SettingsEditorModuleApi로 내놓는다. 패널 둘·Edit 메뉴 항목은
// ST5g4가 더한다. 내릴 때 남은 세션을 먼저 내린다.
class SettingsEditorModule final : public SettingsEditorModuleApi {
public:
    SettingsEditorModule() noexcept
        : sections_(allocator_), sessions_(allocator_, sections_, platform::PhysicalFileSystem()) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        (void)context;
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        sessions_.Shutdown();
    }

    SettingsSections& Sections() noexcept override {
        return sections_;
    }

private:
    SystemAllocator allocator_;
    SettingsSections sections_;
    SettingsSessionHost sessions_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::SettingsEditorModule, SettingsEditor)
