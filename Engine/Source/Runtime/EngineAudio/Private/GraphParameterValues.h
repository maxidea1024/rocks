#pragma once

#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SoundGraph/SoundGraphParameterValue.h>

// 내용을 따로 쥐는 SoundGraph 파라미터 값을 검사해 만드는
// 함수다(Docs/Design/AudioSystem 3.57.31·3.63.15절). AudioEngineSubsystem(재생에 바로 보낸다)과
// AudioComponent(남겨 두었다가 보낸다)가 쓴다. Float·Int·Bool·Time은 SoundValue에 다 들어가므로
// 여기 없다. 오류: 비유한 수와 MaxSoundGraphArray를 넘는 배열 InvalidArgument, 데이터가 없는 clip과
// bank NotReady, 할당 실패.
namespace rocks::engine_audio_detail {

using GraphValueRef = SharedPtr<const soundgraph::SoundGraphParameterValue>;

Result<GraphValueRef> MakeGraphString(Allocator& allocator, StringView text) noexcept;
Result<GraphValueRef> MakeGraphFloats(Allocator& allocator, Span<const float> values) noexcept;
Result<GraphValueRef> MakeGraphInts(Allocator& allocator, Span<const int32> values) noexcept;
Result<GraphValueRef> MakeGraphBools(Allocator& allocator, Span<const bool> values) noexcept;
Result<GraphValueRef> MakeGraphTimes(Allocator& allocator, Span<const double> seconds) noexcept;
Result<GraphValueRef> MakeGraphStrings(Allocator& allocator, Span<const StringView> texts) noexcept;
Result<GraphValueRef> MakeGraphClips(Allocator& allocator,
                                     Span<const SoundClip* const> clips) noexcept;
Result<GraphValueRef> MakeGraphBanks(Allocator& allocator,
                                     Span<const WaveTableBank* const> banks) noexcept;
Result<GraphValueRef> MakeGraphClip(Allocator& allocator, const SoundClip* clip) noexcept;
Result<GraphValueRef> MakeGraphBank(Allocator& allocator, const WaveTableBank* bank) noexcept;
Result<GraphValueRef> MakeGraphWaveTable(Allocator& allocator, Span<const float> samples) noexcept;

// 에셋 하나의 그래프 값이다(null은 값 없음).
Result<soundgraph::SoundGraphClip> GraphClipOf(Allocator& allocator,
                                               const SoundClip* clip) noexcept;
Result<WaveTableBankRef> GraphBankOf(const WaveTableBank* bank) noexcept;

} // namespace rocks::engine_audio_detail
