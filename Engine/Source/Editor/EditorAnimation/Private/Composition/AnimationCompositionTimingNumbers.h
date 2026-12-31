#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionTiming.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AnimationCompositionEdits;

// 번호를 구했는지다.
enum class AnimationCompositionTimingState : uint8 {
    Ready,
    // 놓을 수 없는 세그먼트나 시간이 틀린 섹션·이벤트가 있다.
    NotReady,
    // 일이 MaxAnimationCompositionTimings보다 많다.
    TooMany,
    // 메모리나 에셋의 오류다. 로그에 남고, 다음 Revision에서 다시 구한다.
    Failed,
};

// 컴포지션에서 일이 일어나는 순서의 번호다(Docs/Design/AnimationComposition 13.16.5·13.16.10절).
// 순서의 규칙은 AnimationRuntime이 정한다(OrderAnimationCompositionTimings). 저장된 초안과 열린
// 클립에서 구한다. 끄는 동안에는 앞의 번호를 둔다. 구할 수 없으면 비어 있다.
//
// 사용 예:
//   (void)numbers.Revision();                                // 바뀌었으면 다시 구한다
//   const Optional<uint32> number = numbers.FindSection(edits.SectionNumber(section));
//
// edits가 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationCompositionTimingNumbers final {
public:
    explicit AnimationCompositionTimingNumbers(AnimationCompositionEdits& edits) noexcept;

    AnimationCompositionTimingNumbers(const AnimationCompositionTimingNumbers&) = delete;
    AnimationCompositionTimingNumbers& operator=(const AnimationCompositionTimingNumbers&) = delete;

    // 에셋, 클립, 색인이 바뀌었으면 다시 구한다. 구할 때마다 커진다. 거듭 실패하는 동안에는
    // 그대로다.
    uint64 Revision() noexcept;

    AnimationCompositionTimingState State() const noexcept {
        return state_;
    }

    // 일어나는 순서다. n번째 것의 번호가 n + 1이다. 다음 Revision까지 산다.
    Span<const AnimationCompositionTiming> Timings() const noexcept {
        return timings_.View();
    }

    // timing의 이벤트다. 섹션이면 null이다. 설정은 비어 있다. 다음 Revision까지 산다.
    const ClipEvent* EventOf(const AnimationCompositionTiming& timing) const noexcept;
    // timing이 클립의 이벤트면 그 클립과 슬롯이다. 아니면 빈 것이다.
    AssetId ClipOf(const AnimationCompositionTiming& timing) const noexcept;
    Name SlotOf(const AnimationCompositionTiming& timing) const noexcept;
    // timing이 섹션이면 그 이름이다.
    Name SectionNameOf(const AnimationCompositionTiming& timing) const noexcept;

    // 섹션과 자체 이벤트의 번호다. 구간이면 시작의 번호다. 인자는 AnimationCompositionEdits의
    // SectionNumber와 EventNumber다. 없으면 비어 있다.
    Optional<uint32> FindSection(uint32 section) const noexcept;
    Optional<uint32> FindEvent(uint32 event) const noexcept;

private:
    Result<void> Read() noexcept;
    // timings_의 번호를 섹션과 자체 이벤트마다 적는다.
    Result<void> NumberItems() noexcept;

    AnimationCompositionEdits& edits_;
    uint64 revision_ = 0;
    // 마지막으로 구한 edits_의 번호다.
    Optional<uint64> read_{};
    AnimationCompositionTimingState state_ = AnimationCompositionTimingState::NotReady;

    AnimationCompositionData data_;
    Array<AnimationCompositionTiming> timings_;
    // data_의 클립마다의 에셋이다.
    Array<AssetId> clips_;
    // data_의 섹션과 자체 이벤트마다의 항목 번호다.
    Array<uint32> sections_;
    Array<uint32> events_;
    // 위의 둘과 짝인 번호다. 번호가 없으면 0이다.
    Array<uint32> sectionTimings_;
    Array<uint32> eventTimings_;
};

} // namespace rocks::editor
