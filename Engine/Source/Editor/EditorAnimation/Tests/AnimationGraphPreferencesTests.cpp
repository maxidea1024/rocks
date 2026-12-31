#include "../Private/Graph/AnimationGraphPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAnimation/AnimationGraphUserSettings.generated.h>
#include <EditorAnimation/EditorAnimation.module.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// 애니메이션 그래프 창의 사용자 설정 시험이다(Docs/Design/AnimationGraph 28.3절): 붙지 않으면 자기
// 값, 붙으면 사용자 층에 써서 저장하고, 떼면 마지막 값을 갖는다.
namespace animation_graph_preferences_tests_file {

using namespace rocks;
using editor::AnimationGraphPreferences;
using editor::AnimationGraphUserSettings;

namespace {

constexpr uint32 GraphRegistryTag = 0x41475052;
constexpr StringView GraphProjectName = "Game";

RegistryOptions GraphRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// EditorAnimation의 설정을 등록한 문맥이다. 사용자 폴더는 현재 폴더 아래고 끝나면 지운다.
struct GraphConfig {
    GraphConfig() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {GraphRegistryTag, 1}, GraphRegistryOptions(names)),
          root(allocator) {
        made = root.TryAppendFormat("rocks-animation-graph-preferences-{}",
                                    static_cast<uint64>(platform::CurrentProcessId())) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
        REQUIRE(made && names.Initialize());
        REQUIRE(generated::EditorAnimation::RegisterModuleTypes(registration));
        Reopen();
    }

    ~GraphConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                                root.View().ByteCount()));
        }
    }

    // 문맥을 새로 만들어 저장한 사용자 파일을 다시 읽는다.
    void Reopen() noexcept {
        config = nullptr;
        config = MakeContext(true);
    }

    UniquePtr<config::ConfigContext> MakeContext(bool hasSettings) noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = GraphProjectName;
        options.userDataDir = root.View();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        CHECK(context);
        if (!context) {
            return {};
        }

        config::ConfigContext& opened = *context.Value();
        CHECK(opened.Initialize());
        CHECK(!hasSettings || opened.RegisterSettings<AnimationGraphUserSettings>());
        CHECK(config::LoadConfigFiles(opened, platform::PhysicalFileSystem()));
        CHECK(opened.Sync());
        return Move(context.Value());
    }

    // 사용자 파일이 있는지다.
    bool HasFile() noexcept {
        StringBuilder<> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        return path.TryAppendFormat("{}/{}/Config/Editor.json", root.View(), GraphProjectName) &&
               ReadWholeFile(platform::PhysicalFileSystem(), path.View(), uint64{1} << 20, bytes,
                             existed) &&
               existed;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    StringBuilder<> root;
    UniquePtr<config::ConfigContext> config;
    bool made = false;
};

} // namespace

TEST(EditorAnimation_GraphPreferencesKeepTheirOwnValues) {
    AnimationGraphPreferences preferences;
    CHECK(!preferences.WatchesSelectedNodes());
    REQUIRE(preferences.SetWatchesSelectedNodes(true));
    CHECK(preferences.WatchesSelectedNodes());
    preferences.Detach();
    CHECK(preferences.WatchesSelectedNodes());
}

TEST(EditorAnimation_GraphPreferencesSaveToTheUserLayer) {
    GraphConfig fixture;
    REQUIRE(fixture.config);
    AnimationGraphPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(!preferences.WatchesSelectedNodes());
    // 같은 값은 쓰지 않는다.
    REQUIRE(preferences.SetWatchesSelectedNodes(false));
    CHECK(!fixture.HasFile());
    REQUIRE(preferences.SetWatchesSelectedNodes(true));
    CHECK(fixture.HasFile() && preferences.WatchesSelectedNodes());

    // 바깥에서 바꾼 값(설정 화면)도 보인다.
    REQUIRE(
        config::SetUserValue(*fixture.config, "Editor.AnimationGraph.watchSelectedNodes", "false"));
    REQUIRE(fixture.config->Sync());
    CHECK(!preferences.WatchesSelectedNodes());
    REQUIRE(preferences.SetWatchesSelectedNodes(true));

    // 떼면 마지막 값이 남고, 저장한 것은 새 문맥이 읽는다.
    preferences.Detach();
    CHECK(preferences.WatchesSelectedNodes());
    fixture.Reopen();
    REQUIRE(fixture.config);
    AnimationGraphPreferences next;
    REQUIRE(next.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(next.WatchesSelectedNodes());
    next.Detach();
}

TEST(EditorAnimation_GraphPreferencesRefuseOtherContexts) {
    GraphConfig fixture;
    const auto bare = fixture.MakeContext(false);
    REQUIRE(fixture.config && bare);
    AnimationGraphPreferences preferences;
    CHECK(preferences.Attach(*bare, platform::PhysicalFileSystem()).Error() == ErrorCode::NotFound);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.Attach(*bare, platform::PhysicalFileSystem()).Error() ==
          ErrorCode::InvalidArgument);
    preferences.Detach();
}

} // namespace animation_graph_preferences_tests_file
