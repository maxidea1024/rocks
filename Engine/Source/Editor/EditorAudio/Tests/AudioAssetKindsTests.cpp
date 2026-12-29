#include "../Private/AudioAssetKinds.h"
#include "../Private/AudioEditorRegistration.h"
#include "EditorSoundTestSupport.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Meta/TypeSchema.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <TestSupport/Test.h>

// 오디오 에셋 종류의 빠짐과 만들기 시험이다(Docs/Design/AudioSystem 3.67절): 오디오 모듈의 추상
// 아닌 에셋 타입은 모두 종류가 있고, 만들 수 있는 종류는 메뉴의 함수로 만들어 다시 열린다.
#if ROCKS_WITH_EDITOR_DATA

namespace audio_asset_kinds_tests_file {

using namespace rocks;
using namespace rocks::editor_sound_test;

namespace {

bool HasKind(const editor::AudioAssetKinds& kinds, TypeId type) noexcept {
    for (const editor::AudioAssetKind& kind : kinds.All()) {
        if (kind.type == type) {
            return true;
        }
    }

    return false;
}

// 에셋 세션이 있는 셸 재료다.
struct KindScene {
    KindScene(const char* projectTag, const char* engineTag) noexcept
        : sounds(projectTag, engineTag), extensions(sounds.env.allocator),
          commands(sounds.env.allocator), menus(sounds.env.allocator),
          kinds(sounds.env.allocator, &sounds.env.types), registration(sounds.env.allocator) {
        extensions.AttachAssetSession(&sounds.scene.session);
        ready = sounds.ready && registration.Register({.extensions = extensions,
                                                       .kinds = kinds,
                                                       .commands = commands,
                                                       .menus = menus,
                                                       .notifications = notifications,
                                                       .modules = test::ProcessModules()},
                                                      {});
    }

    ~KindScene() noexcept {
        registration.Release();
    }

    // 만든 에셋을 다시 열어 대표 객체가 type인지 본다.
    bool OpensAs(AssetId id, TypeId type) noexcept {
        EditorPackageSet& packages = sounds.Packages();
        auto opened = packages.Open(id);
        if (!opened) {
            return false;
        }

        auto object = packages.Registry().FindChild(packages.Access(), opened.Value(), "");
        bool same = false;
        if (object) {
            auto lease = packages.Registry().AcquireType(packages.Access(), object.Value());
            same = lease && lease.Value().Id() == type;
        }

        return packages.Close(id) && same;
    }

    SoundScene sounds;
    editor::ShellExtensions extensions;
    editor::EditorCommands commands;
    editor::MenuRegistry menus;
    editor::AssetKindRegistry kinds;
    editor::EditorNotifications notifications;
    editor::AudioEditorRegistration registration;
    bool ready = false;
};

} // namespace

// 에셋 타입을 더하고 종류를 빠뜨리면 에셋 브라우저에서 만들 수도 열 수도 없다.
TEST(EditorAudio_EveryAudioAssetTypeHasAKind) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    // 오디오 모듈이 기대는 모듈의 에셋 타입은 그 모듈의 편집기가 등록한다.
    REQUIRE(RegisterCurveAssetsTypes(modules));
    Array<TypeVersionEntry> others(allocator);
    REQUIRE(types.ListTypeVersions(others));
    REQUIRE(RegisterAudioAssetsTypes(modules));
    REQUIRE(RegisterSoundGraphTypes(modules));
    Array<TypeVersionEntry> all(allocator);
    REQUIRE(types.ListTypeVersions(all));

    const editor::AudioAssetKinds kinds;
    usize assets = 0;
    for (const TypeVersionEntry& entry : all) {
        bool isOther = entry.kind != TypeKind::Class;
        for (const TypeVersionEntry& other : others) {
            isOther = isOther || other.type == entry.type;
        }

        if (isOther) {
            continue;
        }

        auto lease = types.Acquire(entry.type);
        REQUIRE(lease);
        if (HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract) ||
            !lease.Value().IsA(ObjectTypeIdOf<Asset>())) {
            continue;
        }

        ++assets;
        CHECK(HasKind(kinds, entry.type));
    }

    // 종류 테이블에 다른 것이나 겹친 것이 없다.
    CHECK(assets == editor::AudioAssetKinds::Count);
    all.Clear();
    CHECK(modules.Unregister());
}

TEST(EditorAudio_EveryCreatableKindIsCreated) {
    KindScene scene("audio-kinds", "audio-kinds-engine");
    REQUIRE(scene.ready);
    const editor::AudioAssetKinds kinds;
    usize created = 0;
    for (const editor::AudioAssetKind& kind : kinds.All()) {
        const bool creatable = kind.creation != editor::AudioAssetCreation::None;
        CHECK(scene.kinds.CanCreate(kind.type) == creatable);
        if (!creatable) {
            continue;
        }

        auto path = TryFormat(scene.sounds.env.allocator, "/Game/Kinds/Kind{}", created);
        REQUIRE(path);
        auto made = scene.kinds.Create({.path = path.Value().View(), .type = kind.type});
        REQUIRE(made);
        CHECK(scene.sounds.Packages().Count() == 0);
        CHECK(scene.OpensAs(made.Value(), kind.type));
        ++created;
    }

    // Sound Clip과 Impulse Response만 만들 수 없다.
    CHECK(created == editor::AudioAssetKinds::Count - 2);
}

} // namespace audio_asset_kinds_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
