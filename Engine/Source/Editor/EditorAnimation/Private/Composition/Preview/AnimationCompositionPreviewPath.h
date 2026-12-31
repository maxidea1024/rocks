#pragma once

#include "AnimationCompositionPlace.h"

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 지금 미리 보는 길이다(Docs/Design/AnimationComposition 13.15.4절): 지나갈 섹션의 차례와, 마지막
// 섹션에서 돌아갈 섹션. 이 재생의 연결은 에셋이 아니라 길이 정한다. 길에 없는 섹션은 이어지지 않아
// 역재생도 길을 벗어나지 않는다. 컴포넌트와 이름을 모른다.
//
// 사용 예:
//   AnimationCompositionPreviewPath path(allocator);
//   if (auto built = path.Build(sections, chains.Sections(0), chains.LoopsTo(0)); !built) { ... }
//   place = path.Step(place, 1, frameRate);          // 한 프레임 앞
//   if (path.IsAtEnd(place, true)) { place = path.Start(); }
//
// 스레드: UI 스레드 전용이다.
class AnimationCompositionPreviewPath final {
public:
    explicit AnimationCompositionPreviewPath(Allocator& allocator) noexcept
        : steps_(allocator), sections_(allocator) {
    }

    // sections는 놓인 순서의 모든 섹션이다. next와 previous는 보지 않는다. order는 지나갈 섹션이고
    // 비어 있지 않으며 같은 것이 두 번 들지 않는다. loopsTo는 order에 있거나 없음이다. 오류: 위에
    // 어긋나면 InvalidArgument, 할당 실패. 그때 앞의 것이 남는다.
    Result<void> Build(Span<const AnimationCompositionTimelineSection> sections,
                       Span<const uint32> order, uint32 loopsTo) noexcept;

    void Clear() noexcept;

    bool IsEmpty() const noexcept {
        return steps_.IsEmpty();
    }

    // 지나갈 섹션이다. 다음 Build까지 유효하다.
    Span<const uint32> Steps() const noexcept {
        return steps_.View();
    }

    // section의 차례다. 길에 없으면 AnimationCompositionNoSection이다.
    uint32 StepOf(uint32 section) const noexcept;

    bool Contains(uint32 section) const noexcept {
        return StepOf(section) != AnimationCompositionNoSection;
    }

    // 이 재생에서 section의 앞과 뒤다. 없거나 길에 없는 섹션이면 AnimationCompositionNoSection이다.
    // 앞이 둘이면 런타임처럼 뒤에 놓인 것이다.
    uint32 Next(uint32 section) const noexcept;
    uint32 Previous(uint32 section) const noexcept;

    // 첫 섹션의 시작과 마지막 섹션의 끝이다. 비어 있으면 부르지 않는다.
    AnimationCompositionPlace Start() const noexcept;
    AnimationCompositionPlace End() const noexcept;

    // 시간이 앞으로(isForward) 또는 뒤로 갈 때 더 갈 곳이 없는 자리인지다.
    bool IsAtEnd(const AnimationCompositionPlace& place, bool isForward) const noexcept;

    // from에서 frames만큼 눈금을 따라간다. 음수면 뒤로다. frameRate가 0보다 크지 않거나 from이 길에
    // 없으면 from이다. 규칙은 13.15.4절의 표다.
    AnimationCompositionPlace Step(const AnimationCompositionPlace& from, int32 frames,
                                   double frameRate) const noexcept;

private:
    struct Section {
        float start = 0.0f;
        float end = 0.0f;
        uint32 step = AnimationCompositionNoSection;
        uint32 next = AnimationCompositionNoSection;
        uint32 previous = AnimationCompositionNoSection;
    };

    AnimationCompositionPlace StepForward(const AnimationCompositionPlace& from,
                                          double frameRate) const noexcept;
    AnimationCompositionPlace StepBackward(const AnimationCompositionPlace& from,
                                           double frameRate) const noexcept;
    // section 안에서 time보다 앞의 마지막 자리다. 눈금이 없으면 시작이다.
    AnimationCompositionPlace LastBefore(uint32 section, float time,
                                         double frameRate) const noexcept;

    Array<uint32> steps_;
    // 놓인 순서다.
    Array<Section> sections_;
};

} // namespace rocks::editor
