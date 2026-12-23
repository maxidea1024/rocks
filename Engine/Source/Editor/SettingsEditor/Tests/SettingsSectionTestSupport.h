#pragma once

#include "../Private/SessionSectionEditing.h"
#include "../Private/SettingsSessionHost.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SettingsEditor/SettingsSections.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 설정 절 하나를 고치는 창구(SettingsSectionEditing)를 셸 없이 여는 시험 재료다. 설정 화면 밖에서
// 그 창구를 쓰는 모듈의 시험도 쓴다.
namespace rocks::settings_section_test {

// 사용자 층 폴더다(현재 폴더 아래 — 끝나면 지운다).
struct UserFolder {
    explicit UserFolder(const char* tag) noexcept {
        const int count = snprintf(path, sizeof(path), "rocks-settings-section-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        bytes = count > 0 ? static_cast<usize>(count) : 0;
        made = bytes != 0 && bytes < sizeof(path) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path, bytes);
        CHECK(made);
    }

    ~UserFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), path, bytes));
        }
    }

    UserFolder(const UserFolder&) = delete;
    UserFolder& operator=(const UserFolder&) = delete;

    config::ConfigContextOptions Options() const noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = "Game";
        options.userDataDir = StringView(path, bytes);
        return options;
    }

    char path[96] = {};
    usize bytes = 0;
    bool made = false;
};

// 시험 모듈 하나를 싣는 로더와 그 형식으로 여는 설정 세션이다. table의 module이 설정 struct와
// SettingsEditor 형식을 등록한다. config보다 먼저 부순다.
struct SectionSessions {
    SectionSessions(Allocator& allocator, ModuleTable table, const char* module) noexcept
        : sections(allocator), host(allocator, sections, platform::PhysicalFileSystem()),
          memory(allocator) {
        auto created = ModuleLoader::TryCreate(allocator, table);
        if (created) {
            loader = Move(created.Value());
            ready = loader->Load(module).IsOk();
        }
    }

    Result<UniquePtr<editor::SettingsSectionEditing>> Edit(config::ConfigContext& config,
                                                           TypeId type) noexcept {
        return editor::SessionSectionEditing::Make(memory, host, config, *loader, type);
    }

    editor::SettingsSections sections;
    UniquePtr<ModuleLoader> loader;
    editor::SettingsSessionHost host;
    Allocator& memory;
    bool ready = false;
};

} // namespace rocks::settings_section_test
