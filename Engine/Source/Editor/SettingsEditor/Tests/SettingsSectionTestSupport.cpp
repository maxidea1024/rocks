#include "SettingsSectionTestSupport.h"

#include "../Private/SessionSectionEditing.h"
#include "../Private/SettingsSessionHost.h"

namespace rocks::settings_section_test {

SectionSessions::SectionSessions(Allocator& allocator, ModuleTable table,
                                 const char* module) noexcept
    : sections(allocator), memory(allocator) {
    auto hosted = UniquePtr<editor::SettingsSessionHost>::TryMake(allocator, allocator, sections,
                                                                  platform::PhysicalFileSystem());
    auto created = ModuleLoader::TryCreate(allocator, table);
    if (hosted && created) {
        host = Move(hosted.Value());
        loader = Move(created.Value());
        ready = loader->Load(module).IsOk();
    }
}

SectionSessions::~SectionSessions() noexcept = default;

Result<UniquePtr<editor::SettingsSectionEditing>>
SectionSessions::Edit(config::ConfigContext& config, TypeId type) noexcept {
    return editor::SessionSectionEditing::Make(memory, *host, config, *loader, type);
}

} // namespace rocks::settings_section_test
