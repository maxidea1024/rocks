#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;
struct AnimationCompositionData;

} // namespace rocks

namespace rocks::editor {

class AnimationCompositionEdits;

// 미리 보기에 쓴 판의 항목 번호다. 로드한 자료에는 번호가 없으므로, 쓸 때의 문서에서 적어 둔다.
struct AnimationCompositionPreviewVersion {
    explicit AnimationCompositionPreviewVersion(Allocator& allocator) noexcept
        : sectionNames(allocator), nextNames(allocator), startTimes(allocator), sections(allocator),
          slotNames(allocator), tracks(allocator) {
    }

    // 놓인 순서의 섹션과 줄이다. 이름과 번호의 수가 같다.
    Array<Text> sectionNames;
    Array<Text> nextNames;
    Array<float> startTimes;
    Array<uint32> sections;
    Array<Text> slotNames;
    Array<uint32> tracks;
    // 컴포지션의 길이다(초). 세그먼트만 고친 판은 섹션이 앞의 것과 같다.
    float length = 0.0f;
    // 눈금의 frame rate다.
    double frameRate = 0.0;
};

// 미리 보기에 쓴 판을 로드한 자료와 짝짓는다(Docs/Design/AnimationComposition 13.15.5절). 쓴 것이
// 로드되기 전에 또 쓸 수 있으므로 최근의 것 여럿을 기억한다. World와 편집기는 이름 풀이 달라 글로
// 견준다.
//
// 사용 예:
//   (void)versions.Add(edits);                          // 미리 보기 에셋에 썼을 때
//   if (auto* found = versions.Match(*data, names)) {   // 새 자료를 로드했을 때
//       content.numbers = found->sections.View();
//   }
//
// 스레드: UI 스레드 전용이다.
class AnimationCompositionPreviewVersions final {
public:
    explicit AnimationCompositionPreviewVersions(Allocator& allocator) noexcept
        : versions_(allocator) {
    }

    // 에셋에 있는 값을 적는다. 편집 묶음이 열려 있으면 번호가 아직 에셋에 없는 값의 것이라
    // Busy다. 섹션, 줄, 길이가 마지막에 적은 것과 같으면 더하지 않고, MaxVersions를 넘으면 가장
    // 오래된 것을 버린다. 오류: 할당 실패도 있다. 실패하면 그대로다.
    Result<void> Add(const AnimationCompositionEdits& edits) noexcept;

    // data와 섹션(이름, 연결, 시작 시간), 슬롯의 이름, 길이가 모두 같은, 가장 나중에 적은 판이다.
    // 없으면 이름만 모두 같은 가장 나중 판이고, 그것도 없으면 null이다. 다음 호출까지 유효하다.
    const AnimationCompositionPreviewVersion* Match(const AnimationCompositionData& data,
                                                    NamePool& names) noexcept;

    // 마지막 Match의 data가 가장 나중에 적은 판인지다. 이름만 같으면 거짓이다.
    bool IsLatest() const noexcept {
        return isLatest_;
    }

    usize Count() const noexcept {
        return versions_.Size();
    }

    void Clear() noexcept {
        versions_.Clear();
        isLatest_ = false;
    }

    // Viewport가 가려진 동안에는 로드하지 않으므로 편집마다 쌓인다.
    static constexpr usize MaxVersions = 32;

private:
    Array<AnimationCompositionPreviewVersion> versions_;
    bool isLatest_ = false;
};

} // namespace rocks::editor
