#include "../Private/Preview/AnimationSkeletonPreferences.h"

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
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SkeletonView/SkeletonView.module.generated.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <SkeletonView/SkeletonViewSettings.generated.h>
#include <TestSupport/Test.h>

// 애니메이션 창들의 스켈레톤 보기 설정 시험이다(Docs/Design/AnimationGraph 23.8.1절): 붙지 않으면
// 자기 값, 붙으면 사용자 층에 써서 저장하고, 떼면 마지막 값을 갖는다.
namespace animation_skeleton_preferences_tests_file {

using namespace rocks;
using editor::AnimationSkeletonPreferences;
using editor::BoneDrawMode;
using editor::LocalAxesMode;
using editor::SkeletonViewFlag;
using editor::SkeletonViewSettings;

namespace {

constexpr uint32 SkeletonRegistryTag = 0x41535052;
constexpr StringView SkeletonProjectName = "Game";

RegistryOptions SkeletonRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// SkeletonView의 설정을 등록한 문맥이다. 사용자 폴더는 현재 폴더 아래고 끝나면 지운다.
struct SkeletonConfig {
    SkeletonConfig() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {SkeletonRegistryTag, 1}, SkeletonRegistryOptions(names)),
          root(allocator) {
        made = root.TryAppendFormat("rocks-animation-skeleton-preferences-{}",
                                    static_cast<uint64>(platform::CurrentProcessId())) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
        REQUIRE(made && names.Initialize());
        REQUIRE(generated::SkeletonView::RegisterModuleTypes(registration));
        Reopen();
    }

    ~SkeletonConfig() noexcept {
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
        options.projectName = SkeletonProjectName;
        options.userDataDir = root.View();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        CHECK(context);
        if (!context) {
            return {};
        }

        config::ConfigContext& opened = *context.Value();
        CHECK(opened.Initialize());
        CHECK(!hasSettings || opened.RegisterSettings<SkeletonViewSettings>());
        CHECK(config::LoadConfigFiles(opened, platform::PhysicalFileSystem()));
        CHECK(opened.Sync());
        return Move(context.Value());
    }

    // 사용자 파일이 있는지다.
    bool HasFile() noexcept {
        StringBuilder<> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        return path.TryAppendFormat("{}/{}/Config/Editor.json", root.View(), SkeletonProjectName) &&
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

TEST(EditorAnimation_SkeletonPreferencesKeepTheirOwnValues) {
    AnimationSkeletonPreferences preferences;
    CHECK(preferences.Options().boneDrawMode == BoneDrawMode::Selected &&
          preferences.Options().localAxesMode == LocalAxesMode::All &&
          !preferences.Options().multiColorBones);
    REQUIRE(preferences.SetBoneDrawMode(BoneDrawMode::None));
    REQUIRE(preferences.SetLocalAxesMode(LocalAxesMode::Selected));
    REQUIRE(preferences.SetFlag(SkeletonViewFlag::MultiColorBones, true));
    preferences.Detach();
    CHECK(preferences.Options().boneDrawMode == BoneDrawMode::None &&
          preferences.Options().localAxesMode == LocalAxesMode::Selected &&
          preferences.Options().multiColorBones);
}

// 열거형의 값마다 저장한 이름을 새 문맥이 다시 읽는다.
TEST(EditorAnimation_SkeletonPreferencesSaveToTheUserLayer) {
    SkeletonConfig fixture;
    REQUIRE(fixture.config);
    AnimationSkeletonPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    // 같은 값은 쓰지 않는다.
    REQUIRE(preferences.SetBoneDrawMode(BoneDrawMode::Selected));
    CHECK(!fixture.HasFile());
    REQUIRE(preferences.SetFlag(SkeletonViewFlag::MultiColorBones, true));
    CHECK(fixture.HasFile() && preferences.Options().multiColorBones);

    constexpr BoneDrawMode modes[] = {BoneDrawMode::None,
                                      BoneDrawMode::SelectedAndParents,
                                      BoneDrawMode::SelectedAndChildren,
                                      BoneDrawMode::SelectedAndParentsAndChildren,
                                      BoneDrawMode::All,
                                      BoneDrawMode::Selected};
    for (const BoneDrawMode mode : modes) {
        REQUIRE(preferences.SetBoneDrawMode(mode));
        CHECK(preferences.Options().boneDrawMode == mode);
    }

    constexpr LocalAxesMode axes[] = {LocalAxesMode::None, LocalAxesMode::All,
                                      LocalAxesMode::Selected};
    for (const LocalAxesMode mode : axes) {
        REQUIRE(preferences.SetLocalAxesMode(mode));
        CHECK(preferences.Options().localAxesMode == mode);
    }

    // 바깥에서 바꾼 값(설정 화면, 메시 편집기)도 보인다.
    REQUIRE(config::SetUserValue(*fixture.config, "Editor.SkeletonView.boneDrawMode", "All"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.Options().boneDrawMode == BoneDrawMode::All);
    REQUIRE(preferences.SetBoneDrawMode(BoneDrawMode::SelectedAndParents));

    // 떼면 마지막 값이 남고, 저장한 것은 새 문맥이 읽는다.
    preferences.Detach();
    CHECK(preferences.Options().boneDrawMode == BoneDrawMode::SelectedAndParents);
    fixture.Reopen();
    REQUIRE(fixture.config);
    AnimationSkeletonPreferences next;
    REQUIRE(next.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(next.Options().boneDrawMode == BoneDrawMode::SelectedAndParents &&
          next.Options().localAxesMode == LocalAxesMode::Selected &&
          next.Options().multiColorBones);
    next.Detach();
}

TEST(EditorAnimation_SkeletonPreferencesRefuseOtherContexts) {
    SkeletonConfig fixture;
    const auto bare = fixture.MakeContext(false);
    REQUIRE(fixture.config && bare);
    AnimationSkeletonPreferences preferences;
    CHECK(preferences.Attach(*bare, platform::PhysicalFileSystem()).Error() == ErrorCode::NotFound);
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));
    CHECK(preferences.Attach(*bare, platform::PhysicalFileSystem()).Error() ==
          ErrorCode::InvalidArgument);
    preferences.Detach();
}

} // namespace animation_skeleton_preferences_tests_file
