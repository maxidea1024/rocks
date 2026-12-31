#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioAssetKinds.h"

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
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ModulationMenuText = Loc("AssetKind.ModulationMenu", "Modulation");
constexpr TextLiteral EffectsMenuText = Loc("AssetKind.EffectsMenu", "DSP Effects and Synthesis");
constexpr TextLiteral RoutingSectionText = Loc("AssetKind.RoutingSection", "Routing");
constexpr TextLiteral PropertiesSectionText = Loc("AssetKind.PropertiesSection", "Properties");
constexpr TextLiteral DialogueSectionText = Loc("AssetKind.DialogueSection", "Dialogue");

constexpr ui::VectorImageKey AudioKindIcon(const char* name) noexcept {
    return ui::VectorImageKey::FromPath(name);
}

} // namespace

AudioAssetKinds::AudioAssetKinds() noexcept
    : kinds_{{.type = ObjectTypeIdOf<SoundClip>(),
              .text = Loc("AssetKind.SoundClip", "Sound Clip"),
              .icon = AudioKindIcon("AssetBrowser/Sound"),
              .preview = true,
              .placeable = true},
             {.type = ObjectTypeIdOf<SoundGraph>(),
              .text = Loc("AssetKind.SoundGraph", "Sound Graph"),
              .icon = AudioKindIcon("AssetBrowser/SoundEvent"),
              .creation = AudioAssetCreation::Graph,
              .preview = true,
              .placeable = true},
             {.type = ObjectTypeIdOf<SoundGraphPatch>(),
              .text = Loc("AssetKind.SoundGraphPatch", "Sound Graph Patch"),
              .icon = AudioKindIcon("AssetBrowser/SoundEvent"),
              .creation = AudioAssetCreation::Graph},
             {.type = ObjectTypeIdOf<AttenuationSettings>(),
              .text = Loc("AssetKind.AttenuationSettings", "Sound Attenuation"),
              .icon = AudioKindIcon("AssetBrowser/AttenuationSettings"),
              .creation = AudioAssetCreation::Defaults},
             {.type = ObjectTypeIdOf<ConcurrencyGroup>(),
              .text = Loc("AssetKind.ConcurrencyGroup", "Concurrency Group"),
              .icon = AudioKindIcon("AssetBrowser/ConcurrencyGroup"),
              .creation = AudioAssetCreation::Defaults},
             {.type = ObjectTypeIdOf<ImpulseResponse>(),
              .text = Loc("AssetKind.ImpulseResponse", "Impulse Response"),
              .icon = AudioKindIcon("AssetBrowser/ImpulseResponse")},
             {.type = ObjectTypeIdOf<MixBus>(),
              .text = Loc("AssetKind.MixBus", "Mix Bus"),
              .icon = AudioKindIcon("AssetBrowser/MixBus"),
              .creation = AudioAssetCreation::Defaults,
              .section = &RoutingSectionText},
             {.type = ObjectTypeIdOf<SignalBus>(),
              .text = Loc("AssetKind.SignalBus", "Signal Bus"),
              .icon = AudioKindIcon("AssetBrowser/SignalBus"),
              .creation = AudioAssetCreation::Defaults,
              .section = &RoutingSectionText},
             {.type = ObjectTypeIdOf<SignalBusSound>(),
              .text = Loc("AssetKind.SignalBusSound", "Signal Bus Sound"),
              .icon = AudioKindIcon("AssetBrowser/SignalBus"),
              .creation = AudioAssetCreation::Defaults,
              .section = &RoutingSectionText,
              .placeable = true},
             {.type = ObjectTypeIdOf<SoundCategory>(),
              .text = Loc("AssetKind.SoundCategory", "Sound Category"),
              .icon = AudioKindIcon("AssetBrowser/SoundCategory"),
              .creation = AudioAssetCreation::Defaults,
              .section = &PropertiesSectionText},
             {.type = ObjectTypeIdOf<MixSnapshot>(),
              .text = Loc("AssetKind.MixSnapshot", "Mix Snapshot"),
              .icon = AudioKindIcon("AssetBrowser/MixSnapshot"),
              .creation = AudioAssetCreation::Defaults,
              .section = &PropertiesSectionText},
             {.type = ObjectTypeIdOf<ReverbPreset>(),
              .text = Loc("AssetKind.ReverbPreset", "Reverb Preset"),
              .icon = AudioKindIcon("AssetBrowser/ReverbPreset"),
              .creation = AudioAssetCreation::Defaults,
              .section = &PropertiesSectionText},
             {.type = ObjectTypeIdOf<DialogueLine>(),
              .text = Loc("AssetKind.DialogueLine", "Dialogue Line"),
              .icon = AudioKindIcon("AssetBrowser/Sound"),
              .creation = AudioAssetCreation::Defaults,
              .section = &DialogueSectionText,
              .preview = true},
             {.type = ObjectTypeIdOf<DialogueVoice>(),
              .text = Loc("AssetKind.DialogueVoice", "Dialogue Voice"),
              .icon = AudioKindIcon("AssetBrowser/Sound"),
              .creation = AudioAssetCreation::Defaults,
              .section = &DialogueSectionText},
             {.type = ObjectTypeIdOf<BusReverbPreset>(),
              .text = Loc("AssetKind.BusReverbPreset", "Bus Reverb Preset"),
              .icon = AudioKindIcon("AssetBrowser/BusEffect"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &EffectsMenuText},
             {.type = ObjectTypeIdOf<BusDelayPreset>(),
              .text = Loc("AssetKind.BusDelayPreset", "Bus Delay Preset"),
              .icon = AudioKindIcon("AssetBrowser/BusEffect"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &EffectsMenuText},
             {.type = ObjectTypeIdOf<BusDynamicsPreset>(),
              .text = Loc("AssetKind.BusDynamicsPreset", "Bus Dynamics Preset"),
              .icon = AudioKindIcon("AssetBrowser/BusEffect"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &EffectsMenuText},
             {.type = ObjectTypeIdOf<BusEqPreset>(),
              .text = Loc("AssetKind.BusEqPreset", "Bus EQ Preset"),
              .icon = AudioKindIcon("AssetBrowser/BusEffect"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &EffectsMenuText},
             {.type = ObjectTypeIdOf<BusConvolutionReverbPreset>(),
              .text = Loc("AssetKind.BusConvolutionReverbPreset", "Bus Convolution Reverb Preset"),
              .icon = AudioKindIcon("AssetBrowser/BusEffect"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &EffectsMenuText},
             {.type = ObjectTypeIdOf<WaveTableBank>(),
              .text = Loc("AssetKind.WaveTableBank", "WaveTable Bank"),
              .icon = AudioKindIcon("AssetBrowser/WaveTableBank"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &EffectsMenuText},
             {.type = ObjectTypeIdOf<ControlBus>(),
              .text = Loc("AssetKind.ControlBus", "Control Bus"),
              .icon = AudioKindIcon("AssetBrowser/ControlBus"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlMix>(),
              .text = Loc("AssetKind.ControlMix", "Control Mix"),
              .icon = AudioKindIcon("AssetBrowser/ControlMix"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlPatch>(),
              .text = Loc("AssetKind.ControlPatch", "Control Patch"),
              .icon = AudioKindIcon("AssetBrowser/ControlPatch"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlLfo>(),
              .text = Loc("AssetKind.ControlLfo", "Control LFO"),
              .icon = AudioKindIcon("AssetBrowser/ControlGenerator"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlAdEnvelope>(),
              .text = Loc("AssetKind.ControlAdEnvelope", "Control AD Envelope"),
              .icon = AudioKindIcon("AssetBrowser/ControlGenerator"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlEnvelopeFollower>(),
              .text = Loc("AssetKind.ControlEnvelopeFollower", "Control Envelope Follower"),
              .icon = AudioKindIcon("AssetBrowser/ControlGenerator"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlParameter>(),
              .text = Loc("AssetKind.ControlParameter", "Control Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlVolumeParameter>(),
              .text = Loc("AssetKind.ControlVolumeParameter", "Control Volume Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlFrequencyParameter>(),
              .text = Loc("AssetKind.ControlFrequencyParameter", "Control Frequency Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlFilterFrequencyParameter>(),
              .text = Loc("AssetKind.ControlFilterFrequencyParameter",
                          "Control Filter Frequency Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlLowPassParameter>(),
              .text = Loc("AssetKind.ControlLowPassParameter", "Control Low Pass Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlHighPassParameter>(),
              .text = Loc("AssetKind.ControlHighPassParameter", "Control High Pass Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlBipolarParameter>(),
              .text = Loc("AssetKind.ControlBipolarParameter", "Control Bipolar Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlAdditiveParameter>(),
              .text = Loc("AssetKind.ControlAdditiveParameter", "Control Additive Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText},
             {.type = ObjectTypeIdOf<ControlScaledParameter>(),
              .text = Loc("AssetKind.ControlScaledParameter", "Control Scaled Parameter"),
              .icon = AudioKindIcon("AssetBrowser/ControlParameter"),
              .creation = AudioAssetCreation::Defaults,
              .menu = &ModulationMenuText}} {
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
