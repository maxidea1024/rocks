#include "GraphParameterValues.h"

#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::engine_audio_detail {

namespace {

using soundgraph::SoundGraphParameterValue;
using soundgraph::SoundPinType;
using soundgraph::SoundValue;
using Made = Result<GraphValueRef>;

// 길이 초과는 인자 오류로 알린다.
Made Checked(Made made) noexcept {
    return !made && made.Error() == ErrorCode::CapacityExceeded
               ? Made::Failure(ErrorCode::InvalidArgument)
               : Move(made);
}

template <class T, class ToValue>
Made MakeScalars(Allocator& allocator, SoundPinType arrayType, Span<const T> values,
                 ToValue toValue) noexcept {
    if (values.Size() > soundgraph::MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    Array<SoundValue> elements(allocator);
    if (!elements.TryReserve(values.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const T value : values) {
        (void)elements.TryPushBack(toValue(value));
    }

    return Checked(
        SoundGraphParameterValue::MakeScalarArray(allocator, arrayType, elements.View()));
}

template <class T>
bool AllFinite(Span<const T> values) noexcept {
    for (const T value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<GraphValueRef> MakeGraphString(Allocator& allocator, StringView text) noexcept {
    return SoundGraphParameterValue::MakeString(allocator, text);
}

Result<GraphValueRef> MakeGraphFloats(Allocator& allocator, Span<const float> values) noexcept {
    return AllFinite(values)
               ? MakeScalars(allocator, SoundPinType::FloatArray, values,
                             [](float value) noexcept { return SoundValue::Float(value); })
               : Made::Failure(ErrorCode::InvalidArgument);
}

Result<GraphValueRef> MakeGraphInts(Allocator& allocator, Span<const int32> values) noexcept {
    return MakeScalars(allocator, SoundPinType::IntArray, values,
                       [](int32 value) noexcept { return SoundValue::Int(value); });
}

Result<GraphValueRef> MakeGraphBools(Allocator& allocator, Span<const bool> values) noexcept {
    return MakeScalars(allocator, SoundPinType::BoolArray, values,
                       [](bool value) noexcept { return SoundValue::Bool(value); });
}

Result<GraphValueRef> MakeGraphTimes(Allocator& allocator, Span<const double> seconds) noexcept {
    return AllFinite(seconds)
               ? MakeScalars(allocator, SoundPinType::TimeArray, seconds,
                             [](double value) noexcept { return SoundValue::Time(value); })
               : Made::Failure(ErrorCode::InvalidArgument);
}

Result<GraphValueRef> MakeGraphStrings(Allocator& allocator,
                                       Span<const StringView> texts) noexcept {
    return Checked(SoundGraphParameterValue::MakeStringArray(allocator, texts));
}

Result<GraphValueRef> MakeGraphClips(Allocator& allocator,
                                     Span<const SoundClip* const> clips) noexcept {
    if (clips.Size() > soundgraph::MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    Array<soundgraph::SoundGraphClip> values(allocator);
    if (!values.TryReserve(clips.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoundClip* clip : clips) {
        auto value = GraphClipOf(allocator, clip);
        if (!value) {
            return Made::Failure(value.Error());
        }

        (void)values.TryPushBack(Move(value.Value()));
    }

    return Checked(SoundGraphParameterValue::MakeClipArray(allocator, values.View()));
}

Result<GraphValueRef> MakeGraphBanks(Allocator& allocator,
                                     Span<const WaveTableBank* const> banks) noexcept {
    if (banks.Size() > soundgraph::MaxSoundGraphArray) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    Array<WaveTableBankRef> values(allocator);
    if (!values.TryReserve(banks.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const WaveTableBank* bank : banks) {
        auto value = GraphBankOf(bank);
        if (!value) {
            return Made::Failure(value.Error());
        }

        (void)values.TryPushBack(Move(value.Value()));
    }

    return Checked(SoundGraphParameterValue::MakeWaveTableBankArray(allocator, values.View()));
}

Result<GraphValueRef> MakeGraphClip(Allocator& allocator, const SoundClip* clip) noexcept {
    auto value = GraphClipOf(allocator, clip);
    return value ? SoundGraphParameterValue::MakeClip(allocator, Move(value.Value()))
                 : Made::Failure(value.Error());
}

Result<GraphValueRef> MakeGraphBank(Allocator& allocator, const WaveTableBank* bank) noexcept {
    auto value = GraphBankOf(bank);
    return value ? SoundGraphParameterValue::MakeWaveTableBank(allocator, Move(value.Value()))
                 : Made::Failure(value.Error());
}

Result<GraphValueRef> MakeGraphWaveTable(Allocator& allocator, Span<const float> samples) noexcept {
    return Checked(SoundGraphParameterValue::MakeWaveTable(allocator, samples));
}

Result<soundgraph::SoundGraphClip> GraphClipOf(Allocator& allocator,
                                               const SoundClip* clip) noexcept {
    using MadeClip = Result<soundgraph::SoundGraphClip>;
    if (clip == nullptr) {
        return MadeClip::Success(soundgraph::SoundGraphClip{});
    }

    if (!clip->Pcm() && !clip->Stream()) {
        return MadeClip::Failure(ErrorCode::NotReady);
    }

    auto info =
        soundgraph::MakeSoundGraphClipInfo(allocator, Span<const SoundCuePoint>(clip->cues.View()));
    if (!info) {
        return MadeClip::Failure(info.Error());
    }

    soundgraph::SoundGraphClip value;
    value.pcm = clip->Pcm();
    value.info = Move(info.Value());
    value.stream = clip->Pcm() ? SharedPtr<const SoundStreamData>() : clip->Stream();
    return MadeClip::Success(Move(value));
}

Result<WaveTableBankRef> GraphBankOf(const WaveTableBank* bank) noexcept {
    return bank != nullptr ? bank->MakeRef()
                           : Result<WaveTableBankRef>::Success(WaveTableBankRef());
}

} // namespace rocks::engine_audio_detail
