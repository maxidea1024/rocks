#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <EngineAudio/AmbientSound.generated.h>
#include <EngineAudio/AudioVolume.generated.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <UiCore/VectorImageKey.h>
#include <World/Volume.generated.h>
#include <World/World.h>

// 배치 목록에 나오는 소리 Actor의 시험이다(Docs/Design/AudioSystem 3.63.13절). 목록을 모으는 규칙은
// LevelEditor의 PlacementCatalog가 시험하고, LevelEditor는 오디오를 모른다. 여기서는 그 규칙이 보는
// 값(부모 타입, 타입 표시, 이름, 아이콘)을 확인한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace audio_placement_tests_file {

using editor::ClassIcons;

namespace {

struct AudioActorTypes {
    AudioActorTypes() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterEngineAudioTypes(modules).IsOk();
    }

    ~AudioActorTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// 배치 목록에 그대로 나오는 타입인지다.
bool IsListed(const TypeSchema& schema) noexcept {
    const bool usable = !HasFlag(schema.flags, TypeFlags::Abstract) &&
                        !HasFlag(schema.flags, TypeFlags::Deprecated);
    return usable && (schema.editor == nullptr ||
                      (!HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable) &&
                       !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker)));
}

void CheckPlacement(AudioActorTypes& fixture, TypeId type, bool volume, StringView shown,
                    StringView icon) noexcept {
    auto lease = fixture.types.Acquire(type);
    REQUIRE(lease);
    CHECK(lease.Value().IsA(ObjectTypeIdOf<Actor>()));
    CHECK(lease.Value().IsA(ObjectTypeIdOf<Volume>()) == volume);
    CHECK(IsListed(lease.Value().Schema()));

    auto name = TypeDisplayName(lease.Value().Schema());
    REQUIRE(name);
    CHECK(name.Value().SourcePattern() == shown);

    auto iconName = ClassIcons::NameOf(fixture.types, type);
    REQUIRE(iconName);
    CHECK(ClassIcons::KeyOf(iconName.Value()) == ui::VectorImageKey::FromPath(icon));
}

} // namespace

// 소리 Actor는 All에, 소리 영역은 Volumes에도 나온다. 둘 다 자기 그림을 쓴다.
TEST(EditorAudio_PlacementActors) {
    AudioActorTypes fixture;
    REQUIRE(fixture.registered);
    CheckPlacement(fixture, ObjectTypeIdOf<AmbientSound>(), false, "Ambient Sound",
                   "ClassIcons/AudioComponent");
    CheckPlacement(fixture, ObjectTypeIdOf<AudioVolume>(), true, "Audio Volume",
                   "ClassIcons/AudioVolume");
}

} // namespace audio_placement_tests_file

#endif
