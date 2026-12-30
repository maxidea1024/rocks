#include "SoundPropertiesSchema.h"

#include <Meta/GeneratedType.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>

namespace rocks::soundgraph {

const TypeSchema* SoundPropertiesSchema(const SoundDocumentNodeType& type) noexcept {
    switch (type.properties) {
    case SoundDocumentProperties::None:
        break;
    case SoundDocumentProperties::Delay:
        return &GeneratedType<SoundDelayProperties>::Schema();
    case SoundDocumentProperties::ArrayRandom:
        return &GeneratedType<SoundArrayRandomProperties>::Schema();
    case SoundDocumentProperties::SuperOscillator:
        return &GeneratedType<SoundSuperOscillatorProperties>::Schema();
    case SoundDocumentProperties::StereoDelay:
        return &GeneratedType<SoundStereoDelayProperties>::Schema();
    case SoundDocumentProperties::GrainDelay:
        return &GeneratedType<SoundGrainDelayProperties>::Schema();
    case SoundDocumentProperties::Transmit:
        return &GeneratedType<SoundTransmitProperties>::Schema();
    case SoundDocumentProperties::Modulator:
        return &GeneratedType<SoundModulatorProperties>::Schema();
    case SoundDocumentProperties::MixModulators:
        return &GeneratedType<SoundMixModulatorsProperties>::Schema();
    case SoundDocumentProperties::SignalBus:
        return &GeneratedType<SoundSignalBusProperties>::Schema();
    case SoundDocumentProperties::BeatClock:
        return &GeneratedType<SoundBeatClockProperties>::Schema();
    case SoundDocumentProperties::ClipPlayer:
        return &GeneratedType<SoundClipPlayerProperties>::Schema();
    }

    switch (type.role) {
    case SoundDocumentRole::Patch:
        return &GeneratedType<SoundPatchProperties>::Schema();
    case SoundDocumentRole::Constant:
        return &GeneratedType<SoundConstantProperties>::Schema();
    case SoundDocumentRole::Input:
        return &GeneratedType<SoundGraphInputProperties>::Schema();
    case SoundDocumentRole::ValueOutput:
        return &GeneratedType<SoundGraphOutputProperties>::Schema();
    case SoundDocumentRole::VariableGet:
    case SoundDocumentRole::VariableSet:
    case SoundDocumentRole::VariableGetDelayed:
        return &GeneratedType<SoundVariableProperties>::Schema();
    default:
        return nullptr;
    }
}

} // namespace rocks::soundgraph
