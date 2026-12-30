#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SoundGraph/SoundGraphTypes.h>

// SoundGraph Clip·String·배열 파라미터 값의 소유자다(Docs/Design/AudioSystem 3.57.31절). 게임
// 스레드가 Make*로 만들고(할당은 여기서) 제어 쪽이 재생 clip 칸이 끝날 때까지 쥔다. 인스턴스 값
// 칸에는 Value()의 주소만 간다(AudioRT는 이 객체를 놓지 않는다). 만든 뒤에는 바뀌지 않는다.
//
// 사용 예:
//   auto value = SoundGraphParameterValue::MakeString(allocator, "Footsteps");
//   if (value) {
//       instance.SetValue(input, value.Value()->Value());  // 소유자는 인스턴스보다 오래 산다
//   }
namespace rocks::soundgraph {

class ROCKS_SOUNDGRAPH_API SoundGraphParameterValue {
public:
    using Made = Result<SharedPtr<const SoundGraphParameterValue>>;

    explicit SoundGraphParameterValue(Allocator& allocator) noexcept;

    SoundGraphParameterValue(const SoundGraphParameterValue&) = delete;
    SoundGraphParameterValue& operator=(const SoundGraphParameterValue&) = delete;

    // Clip 값이다(PCM도 stream도 없으면 clip 없음 — info는 cue 정보).
    static Made MakeClip(Allocator& allocator, SoundGraphClip clip) noexcept;

    // String 값이다.
    static Made MakeString(Allocator& allocator, StringView text) noexcept;

    // Float·Int·Bool·Time 배열이다(elements는 원소 타입 값). 오류: 배열 타입이 아니거나 원소
    // 타입이 다르면 InvalidArgument, MaxSoundGraphArray 초과 CapacityExceeded, 할당 실패.
    static Made MakeScalarArray(Allocator& allocator, SoundPinType arrayType,
                                Span<const SoundValue> elements) noexcept;

    // String 배열이다. 오류는 MakeScalarArray와 같다.
    static Made MakeStringArray(Allocator& allocator, Span<const StringView> texts) noexcept;

    // Clip 배열이다(소스가 없는 원소는 clip 없음). 오류는 MakeScalarArray와 같다.
    static Made MakeClipArray(Allocator& allocator, Span<const SoundGraphClip> clips) noexcept;

    // WaveTable 값이다(3.57.47절 f10d1 — Float 표, finalValue 0). 오류: 유한하지 않은 표본
    // InvalidArgument, MaxSoundGraphArray 초과 CapacityExceeded, 할당 실패.
    static Made MakeWaveTable(Allocator& allocator, Span<const float> samples) noexcept;

    // WaveTableBank 값이다(null은 bank 없음 — 소유자가 bank를 쥔다).
    static Made MakeWaveTableBank(Allocator& allocator, WaveTableBankRef bank) noexcept;

    // WaveTableBank 배열이다(null 원소는 bank 없음). 오류: MaxSoundGraphArray 초과
    // CapacityExceeded, 할당 실패.
    static Made MakeWaveTableBankArray(Allocator& allocator,
                                       Span<const WaveTableBankRef> banks) noexcept;

    // 인스턴스 값 칸에 넣을 값이다(이 객체 안의 주소).
    const SoundValue& Value() const noexcept {
        return value_;
    }

    // 내용이 같은가(타입, Clip은 PCM이나 stream 주소, String은 원문, 배열·WaveTable은 원소, bank는
    // 주소).
    bool SameContent(const SoundGraphParameterValue& other) const noexcept;

private:
    SoundValue value_;
    SoundGraphClip clip_;
    SoundGraphString text_;
    SoundGraphArray array_;
    Array<SoundGraphClip> clips_;
    Array<SoundGraphString> strings_;
    WaveTableBankRef bank_;
    Array<WaveTableBankRef> banks_;
};

} // namespace rocks::soundgraph
