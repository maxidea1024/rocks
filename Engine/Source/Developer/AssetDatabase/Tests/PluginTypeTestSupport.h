#pragma once

#include "AssetDatabaseTestSupport.h"

#include <AssetDatabase/PluginTypeOwners.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringBuilder.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>

// 타입 하나를 플러그인의 것으로 꾸미는 시험 장면이다(Docs/Design/BuildTargets 3.15절): 에디터가
// 없는 타입의 플러그인을 찾는 시험이 같이 쓴다.
namespace rocks::plugin_type_test {

inline const ModuleEntry& StonesModuleEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("StonesModule");
    return entry;
}

inline const ModuleEntry& GravelModuleEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("GravelModule");
    return entry;
}

inline constexpr ModuleTableRow PluginTypeRows[] = {
    {"StonesModule", &StonesModuleEntry, nullptr, 0, LoadingPhase::Default, false},
};

// 플러그인의 모듈이 없는 실행 파일의 테이블이다. 로더는 빈 테이블을 받지 않는다.
inline constexpr ModuleTableRow OtherModuleRows[] = {
    {"GravelModule", &GravelModuleEntry, nullptr, 0, LoadingPhase::Default, false},
};

// folder/name에 text를 쓴다(폴더도 만든다).
inline bool WritePluginFile(Allocator& allocator, StringView folder, StringView name,
                            StringView text) noexcept {
    auto path = TryFormat(allocator, "{}/{}", folder, name);
    platform::File file;
    return path &&
           platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder.Data(),
                                       folder.ByteCount()) &&
           file.Open(platform::PhysicalFileSystem(), path.Value().View().Data(),
                     path.Value().View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
}

// type이 "Stones" 플러그인(보일 이름 "Stones and Moss")의 rocks::OldStone인 프로젝트다. 프로젝트
// 파일은 Quarry.rocksproject다. state에 맞게 플러그인을 켜고 끄고, 모듈을 실행 파일의 테이블에 넣고
// 뺀다. 세션보다 오래 산다.
//
// 사용 예:
//   PluginTypeScene stones(allocator, "my-test", type, PluginTypeState::Disabled);
//   REQUIRE(stones.ready);
//   session.SetPlugins(stones.plugins, *stones.loader);
struct PluginTypeScene {
    PluginTypeScene(Allocator& allocator, const char* tag, const TypeId& type,
                    PluginTypeState state) noexcept
        : root(tag), layout(allocator) {
        const bool enabled = state != PluginTypeState::Disabled;
        auto project = TryFormat(allocator, "{}/Project", root.Root());
        auto plugin = TryFormat(allocator, "{}/Project/Plugins/Stones", root.Root());
        auto module =
            TryFormat(allocator, "{}/Project/Plugins/Stones/Source/StonesModule", root.Root());
        auto descriptor = TryFormat(allocator,
                                    "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", "
                                    "\"plugins\": [ {{ \"name\": \"Stones\", \"enabled\": {} }} ] "
                                    "}}\n",
                                    enabled ? StringView("true") : StringView("false"));
        auto identities = TryFormat(
            allocator,
            "{{ \"schema\": 1, \"entries\": [ {{ \"kind\": \"type\", "
            "\"name\": \"rocks::OldStone\", \"id\": \"{}\", "
            "\"retired\": {} }} ] }}\n",
            type, state == PluginTypeState::Retired ? StringView("true") : StringView("false"));
        if (!root.made || !project || !plugin || !module || !descriptor || !identities ||
            !WritePluginFile(allocator, project.Value().View(), "Quarry.rocksproject",
                             descriptor.Value().View()) ||
            !WritePluginFile(allocator, plugin.Value().View(), "Stones.rocksplugin",
                             "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                             "\"friendlyName\": \"Stones and Moss\", \"modules\": [ "
                             "{ \"name\": \"StonesModule\", \"type\": \"Editor\" } ] }\n") ||
            !WritePluginFile(allocator, module.Value().View(), "StonesModule.rocksids.json",
                             identities.Value().View())) {
            return;
        }

        const bool isLinked = state != PluginTypeState::NotInBuild;
        auto made = ModuleLoader::TryCreate(allocator, isLinked ? ModuleTable(PluginTypeRows)
                                                                : ModuleTable(OtherModuleRows));
        if (!made || !layout.Initialize(project.Value().View(), StringView()) ||
            !ResolveToolPlugins(layout, plugins)) {
            return;
        }

        loader = rocks::Move(made.Value());
        ready = true;
    }

    asset_database_test::TempProject root;
    ProjectLayout layout;
    ProjectPluginSet plugins;
    UniquePtr<ModuleLoader> loader;
    bool ready = false;
};

} // namespace rocks::plugin_type_test
