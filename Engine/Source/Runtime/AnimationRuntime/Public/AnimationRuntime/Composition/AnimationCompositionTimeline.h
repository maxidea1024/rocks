#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class AnimationCompositionTimeline;
struct AnimationCompositionSection;

// 섹션 목록과 덮어쓴 연결로 타임라인을 out에 만든다(Docs/Design/AnimationComposition 5.1절).
//
// 인자: sections는 시작 시간 순서이고 첫 섹션은 0초다. 이름은 겹치지 않는다. length는 컴포지션
// 길이(초)다. links는 앞에서부터 적용한다. 같은 섹션이 여러 번 나오면 마지막 것을 쓴다.
//
// 사용 예:
//   AnimationCompositionTimeline timeline(allocator);
//   if (auto built = BuildAnimationCompositionTimeline(sections, length, {}, timeline); !built) {
//       return built;
//   }
//
// 오류: 섹션이 없거나 시간이나 이름이 규칙에 어긋나면 InvalidArgument, nextSection이나 links가 없는
// 섹션을 가리키면 NotFound, 할당 실패는 그 오류다. 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildAnimationCompositionTimeline(Span<const AnimationCompositionSection> sections, float length,
                                  Span<const AnimationCompositionLink> links,
                                  AnimationCompositionTimeline& out) noexcept;

// 섹션의 시간과 연결이다(5.1절). 재생마다 하나를 갖는다. 재생 중에 연결을 바꿔도 에셋과 다른
// 재생에는 영향이 없다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: SetLink와 겹치지 않으면 여러 스레드가
// 동시에 읽어도 된다.
class ROCKS_ANIMATIONRUNTIME_API AnimationCompositionTimeline {
public:
    explicit AnimationCompositionTimeline(Allocator& allocator) noexcept : sections_(allocator) {
    }

    AnimationCompositionTimeline(AnimationCompositionTimeline&&) noexcept = default;
    AnimationCompositionTimeline& operator=(AnimationCompositionTimeline&&) noexcept = default;

    uint32 SectionCount() const noexcept {
        return static_cast<uint32>(sections_.Size());
    }

    // section은 SectionCount() 미만이어야 한다.
    const AnimationCompositionTimelineSection& Section(uint32 section) const noexcept {
        return sections_[section];
    }

    // 컴포지션 길이(초)다. 만들기 전에는 0이다.
    float Length() const noexcept {
        return sections_.IsEmpty() ? 0.0f : sections_.Last().end;
    }

    // 이름이 name인 섹션 번호다. 없으면 AnimationCompositionNoSection이다.
    uint32 FindSection(Name name) const noexcept;

    // position(초)이 놓인 섹션 번호다. 두 섹션이 만나는 시간은 뒤 섹션이고 컴포지션 끝은 마지막
    // 섹션이다. 타임라인 밖이거나 NaN이면 AnimationCompositionNoSection이다.
    uint32 SectionAt(float position) const noexcept;

    // 연결 하나를 바꾸고 이전 섹션을 다시 정한다. 할당하지 않는다.
    //
    // 재생 중에 바꾸면 그 순간의 섹션과 위치로 AnimationCompositionStart를 새로 만들어야 한다. 옛
    // 시작점을 그대로 쓰면 지나온 길까지 새 연결로 다시 계산해 위치가 튄다.
    //
    // 오류: 두 이름 중 하나가 없는 섹션이면 NotFound다(nextSection은 비어 있어도 된다). 실패하면
    // 그대로다.
    Result<void> SetLink(const AnimationCompositionLink& link) noexcept;

private:
    friend ROCKS_ANIMATIONRUNTIME_API Result<void>
    BuildAnimationCompositionTimeline(Span<const AnimationCompositionSection> sections,
                                      float length, Span<const AnimationCompositionLink> links,
                                      AnimationCompositionTimeline& out) noexcept;

    // next만 바꾼다. 이전 섹션은 UpdatePreviousSections가 정한다.
    Result<void> SetNext(const AnimationCompositionLink& link) noexcept;
    void UpdatePreviousSections() noexcept;

    Array<AnimationCompositionTimelineSection> sections_;
};

} // namespace rocks
