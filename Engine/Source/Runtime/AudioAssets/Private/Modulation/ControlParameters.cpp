#include <AudioAssets/Modulation/ControlAdditiveParameter.h>
#include <AudioAssets/Modulation/ControlAdditiveParameter.generated.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.generated.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlScaledParameter.h>
#include <AudioAssets/Modulation/ControlScaledParameter.generated.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.generated.h>

// 제어 매개변수의 스냅숏 값이다(Docs/Design/AudioSystem 3.53.2절 AU10b2).
namespace rocks {

audio::ControlParameterValues
ControlParameter::BaseValues(audio::ControlParameterKind kind) const noexcept {
    audio::ControlParameterValues values = audio::DefaultControlParameter(kind);
    values.defaultNormalized = defaultNormalized;
    values.clampToNormalizedRange = clampToNormalizedRange;
    return values;
}

audio::ControlParameterValues ControlParameter::Values() const noexcept {
    return BaseValues(audio::ControlParameterKind::Linear);
}

audio::ControlParameterValues ControlScaledParameter::Values() const noexcept {
    audio::ControlParameterValues values = BaseValues(audio::ControlParameterKind::Scaled);
    values.unitMin = unitMin;
    values.unitMax = unitMax;
    return values;
}

audio::ControlParameterValues ControlFrequencyParameter::Values() const noexcept {
    audio::ControlParameterValues values = BaseValues(audio::ControlParameterKind::Frequency);
    values.unitMin = unitMin;
    values.unitMax = unitMax;
    return values;
}

audio::ControlParameterValues ControlFilterFrequencyParameter::Values() const noexcept {
    return BaseValues(audio::ControlParameterKind::FilterFrequency);
}

audio::ControlParameterValues ControlLowPassParameter::Values() const noexcept {
    return BaseValues(audio::ControlParameterKind::LowPass);
}

audio::ControlParameterValues ControlHighPassParameter::Values() const noexcept {
    return BaseValues(audio::ControlParameterKind::HighPass);
}

audio::ControlParameterValues ControlBipolarParameter::Values() const noexcept {
    audio::ControlParameterValues values = BaseValues(audio::ControlParameterKind::Bipolar);
    values.unitRange = unitRange;
    return values;
}

audio::ControlParameterValues ControlVolumeParameter::Values() const noexcept {
    audio::ControlParameterValues values = BaseValues(audio::ControlParameterKind::Volume);
    values.minVolumeDb = minVolumeDb;
    values.volumeLimitDb = volumeLimitDb;
    return values;
}

audio::ControlParameterValues ControlAdditiveParameter::Values() const noexcept {
    audio::ControlParameterValues values = BaseValues(audio::ControlParameterKind::Additive);
    values.unitMin = unitMin;
    values.unitMax = unitMax;
    return values;
}

} // namespace rocks
