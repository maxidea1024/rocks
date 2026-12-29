#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/PlacedAssetFieldTestSupport.h"
#include "../Private/AudioEditorRegistration.h"
#include "../Private/ImpulseResponseCreation.h"
#include "../Private/SoundPreviewMenu.h"
#include "EditorSoundTestSupport.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/BusConvolutionReverbPreset.generated.h>
#include <AudioAssets/BusConvolutionReverbPreset.h>
#include <AudioAssets/BusDelayPreset.generated.h>
#include <AudioAssets/BusDelayPreset.h>
#include <AudioAssets/BusDynamicsPreset.generated.h>
#include <AudioAssets/BusDynamicsPreset.h>
#include <AudioAssets/BusEqPreset.generated.h>
#include <AudioAssets/BusEqPreset.h>
#include <AudioAssets/BusReverbPreset.generated.h>
#include <AudioAssets/BusReverbPreset.h>
#include <AudioAssets/ConcurrencyGroup.generated.h>
#include <AudioAssets/ConcurrencyGroup.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <AudioAssets/DialogueVoice.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ImpulseResponse.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/MixBus.h>
#include <AudioAssets/MixSnapshot.generated.h>
#include <AudioAssets/MixSnapshot.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.h>
#include <AudioAssets/Modulation/ControlAdditiveParameter.generated.h>
#include <AudioAssets/Modulation/ControlAdditiveParameter.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.generated.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.generated.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlLfo.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <AudioAssets/Modulation/ControlScaledParameter.generated.h>
#include <AudioAssets/Modulation/ControlScaledParameter.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.generated.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <AudioAssets/ReverbPreset.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SignalBus/SignalBus.h>
#include <AudioAssets/SignalBus/SignalBusSound.generated.h>
#include <AudioAssets/SignalBus/SignalBusSound.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <AudioAssets/SoundCategory.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <EditorAudio/ControlMixEditorIds.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AmbientSound.generated.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <Localization/Loc.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <TestSupport/Test.h>

// 오디오 에디터 등록 시험이다(Docs/Design/AudioSystem 3.60.5절): 종류와 프레임 확장을 올리고,
// 들을 수 있는 종류에만 미리듣기와 Playback 메뉴 묶음이 있다. 두 번이면 AlreadyExists, 종류가 이미
// 있으면 올린 것을 모두 되감는다.
namespace audio_editor_registration_tests_file {

using namespace rocks;
using namespace rocks::editor_sound_test;
using editor::AssetKindRegistry;
using editor::AudioEditorRegistration;
using editor::EditorNotifications;
using editor::ShellExtensions;

// 오디오 종류 수다.
constexpr usize KindCount = editor::AudioAssetKinds::Count;

struct AudioEditorTestShell {
    AudioEditorTestShell() noexcept
        : sounds(env), extensions(env.allocator), commands(env.allocator), menus(env.allocator),
          kinds(env.allocator) {
    }

    ~AudioEditorTestShell() noexcept {
        kinds.AttachMenus(nullptr);
        kinds.SetTypes(nullptr);
    }

    // 셸이 창을 띄울 때 하는 일이다. 모듈은 그 전에 시작한다.
    void Run() noexcept {
        kinds.SetTypes(&env.types);
        kinds.AttachMenus(&menus);
    }

    // type의 종류 메뉴에 section 묶음이 있는지다.
    bool HasMenuSection(TypeId type, StringView section) noexcept {
        String name(env.allocator);
        Array<editor::MenuOutlineItem> items(env.allocator);
        if (!kinds.MenuName(type, name) || !menus.Outline(name.View(), items)) {
            return false;
        }

        for (const editor::MenuOutlineItem& item : items) {
            if (item.kind == editor::MenuOutlineKind::Section && item.name == section) {
                return true;
            }
        }

        return false;
    }

    AudioEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions,
                .kinds = kinds,
                .commands = commands,
                .menus = menus,
                .notifications = notifications,
                .modules = test::ProcessModules()};
    }

    AssetEnv env;
    editor_sound_test::SoundTypes sounds;
    ShellExtensions extensions;
    editor::EditorCommands commands;
    editor::MenuRegistry menus;
    AssetKindRegistry kinds;
    EditorNotifications notifications;
};

TEST(EditorAudio_RegistersKindsWithPreview) {
    AudioEditorTestShell shell;
    REQUIRE(shell.sounds.ready);
    Allocator& allocator = shell.env.allocator;
    struct Expected {
        TypeId type;
        StringView name;
        bool preview;
        bool create;
        StringView menu;
        StringView section;
    };
    const Expected expected[] = {
        {ObjectTypeIdOf<SoundClip>(), "Sound Clip", true, false, "", ""},
        {ObjectTypeIdOf<SoundGraph>(), "Sound Graph", true, true, "", ""},
        {ObjectTypeIdOf<SoundGraphPatch>(), "Sound Graph Patch", false, true, "", ""},
        {ObjectTypeIdOf<AttenuationSettings>(), "Sound Attenuation", false, true, "", ""},
        {ObjectTypeIdOf<ConcurrencyGroup>(), "Concurrency Group", false, true, "", ""},
        {ObjectTypeIdOf<ImpulseResponse>(), "Impulse Response", false, false, "", ""},
        {ObjectTypeIdOf<MixBus>(), "Mix Bus", false, true, "", "Routing"},
        {ObjectTypeIdOf<SignalBus>(), "Signal Bus", false, true, "", "Routing"},
        {ObjectTypeIdOf<SignalBusSound>(), "Signal Bus Sound", false, true, "", "Routing"},
        {ObjectTypeIdOf<SoundCategory>(), "Sound Category", false, true, "", "Properties"},
        {ObjectTypeIdOf<MixSnapshot>(), "Mix Snapshot", false, true, "", "Properties"},
        {ObjectTypeIdOf<ReverbPreset>(), "Reverb Preset", false, true, "", "Properties"},
        {ObjectTypeIdOf<DialogueLine>(), "Dialogue Line", true, true, "", "Dialogue"},
        {ObjectTypeIdOf<DialogueVoice>(), "Dialogue Voice", false, true, "", "Dialogue"},
        {ObjectTypeIdOf<BusReverbPreset>(), "Bus Reverb Preset", false, true,
         "DSP Effects and Synthesis", ""},
        {ObjectTypeIdOf<BusDelayPreset>(), "Bus Delay Preset", false, true,
         "DSP Effects and Synthesis", ""},
        {ObjectTypeIdOf<BusDynamicsPreset>(), "Bus Dynamics Preset", false, true,
         "DSP Effects and Synthesis", ""},
        {ObjectTypeIdOf<BusEqPreset>(), "Bus EQ Preset", false, true, "DSP Effects and Synthesis",
         ""},
        {ObjectTypeIdOf<BusConvolutionReverbPreset>(), "Bus Convolution Reverb Preset", false, true,
         "DSP Effects and Synthesis", ""},
        {ObjectTypeIdOf<WaveTableBank>(), "WaveTable Bank", false, true,
         "DSP Effects and Synthesis", ""},
        {ObjectTypeIdOf<ControlBus>(), "Control Bus", false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlMix>(), "Control Mix", false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlPatch>(), "Control Patch", false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlLfo>(), "Control LFO", false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlAdEnvelope>(), "Control AD Envelope", false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlEnvelopeFollower>(), "Control Envelope Follower", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlParameter>(), "Control Parameter", false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlVolumeParameter>(), "Control Volume Parameter", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlFrequencyParameter>(), "Control Frequency Parameter", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlFilterFrequencyParameter>(), "Control Filter Frequency Parameter",
         false, true, "Modulation", ""},
        {ObjectTypeIdOf<ControlLowPassParameter>(), "Control Low Pass Parameter", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlHighPassParameter>(), "Control High Pass Parameter", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlBipolarParameter>(), "Control Bipolar Parameter", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlAdditiveParameter>(), "Control Additive Parameter", false, true,
         "Modulation", ""},
        {ObjectTypeIdOf<ControlScaledParameter>(), "Control Scaled Parameter", false, true,
         "Modulation", ""}};
    static_assert(sizeof(expected) / sizeof(expected[0]) == KindCount);

    AudioEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(registration.IsRegistered());
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlLfo>()) ==
          editor::ControlLfoEditorName);
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlAdEnvelope>()) ==
          editor::ControlAdEnvelopeEditorName);
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlMix>()) ==
          editor::ControlMixEditorName);
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlPatch>()) ==
          editor::ControlPatchEditorName);
    shell.Run();
    CHECK(shell.kinds.Count() == KindCount);
    for (const Expected& each : expected) {
        const editor::AssetKindDesc* kind = shell.kinds.FindExact(each.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == each.name);
        CHECK(kind->categories == editor::AssetCategoryBit(editor::AssetCategory::Audio));
        CHECK(!kind->open.IsBound() && kind->create.IsBound() == each.create);
        CHECK(kind->createMenu.SourcePattern() == each.menu);
        CHECK(kind->createSection.SourcePattern() == each.section);
        CHECK((shell.kinds.Preview(each.type) != nullptr) == each.preview);
        CHECK(shell.HasMenuSection(each.type, editor::SoundPreviewMenuSection) == each.preview);
        CHECK(shell.HasMenuSection(each.type, editor::ImpulseResponseCreation::MenuSection) ==
              (each.type == ObjectTypeIdOf<SoundClip>()));
    }

    CHECK(shell.extensions.TryoutExtensionCount() == 1);
    CHECK(registration.Tryout().Audio() == nullptr);

    // 재생하기 전에는 엔진이 없고 재생 중인 것도 없다.
    const editor::AssetPreview* preview = shell.kinds.Preview(ObjectTypeIdOf<SoundClip>());
    REQUIRE(preview != nullptr);
    CHECK(!preview->isPlaying.Execute(AssetId{Guid{1, 1}}));
    CHECK(registration.Player().Audio() == nullptr);

    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    AudioEditorRegistration other(allocator);
    CHECK(other.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered());
    CHECK(shell.kinds.FindExact(ObjectTypeIdOf<SoundClip>()) != nullptr);

    registration.Release();
    CHECK(!registration.IsRegistered() && shell.kinds.Count() == 0);
    CHECK(shell.extensions.TryoutExtensionCount() == 0);
    REQUIRE(other.Register(shell.Shell(), {}));
    other.Release();
    CHECK(shell.kinds.Count() == 0);
}

// 레벨에 놓을 수 있는 소리는 클립, 그래프, 신호 버스 사운드이고, AmbientSound의 루트에 참조를
// 쓴다(3.63.13절).
TEST(EditorAudio_PlaceableSounds) {
    AudioEditorTestShell shell;
    REQUIRE(shell.sounds.ready);
    AudioEditorRegistration registration(shell.env.allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.kinds.Placement(ObjectTypeIdOf<SoundGraphPatch>()) == nullptr);
    CHECK(shell.kinds.Placement(ObjectTypeIdOf<DialogueLine>()) == nullptr);

    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(RegisterEngineAudioTypes(modules));
    const TypeId sounds[] = {ObjectTypeIdOf<SoundClip>(), ObjectTypeIdOf<SoundGraph>(),
                             ObjectTypeIdOf<SignalBusSound>()};
    for (const TypeId type : sounds) {
        const editor::AssetPlacement* placement = shell.kinds.Placement(type);
        REQUIRE(placement != nullptr);
        CHECK(placement->actor == ObjectTypeIdOf<AmbientSound>());
        CHECK(editor_placement_test::TakesPlacedAsset(allocator, types, placement->actor,
                                                      placement->rootField));
    }

    CHECK(modules.Unregister());
    registration.Release();
}

TEST(EditorAudio_RegisterRollsBackOnKindClash) {
    AudioEditorTestShell shell;
    REQUIRE(shell.sounds.ready);
    Allocator& allocator = shell.env.allocator;
    auto clash = shell.kinds.Register({.type = ObjectTypeIdOf<DialogueVoice>(),
                                       .displayName = Text(Invariant("Dialogue Voice"))});
    REQUIRE(clash);
    AudioEditorRegistration registration(allocator);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.kinds.Count() == 1);
    // 먼저 올린 편집기도 남지 않는다.
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<SoundGraph>()).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlMix>()).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlLfo>()).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<ControlAdEnvelope>()).IsEmpty());

    clash.Value().Reset();
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.kinds.Count() == KindCount);
    registration.Release();
}

} // namespace audio_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
