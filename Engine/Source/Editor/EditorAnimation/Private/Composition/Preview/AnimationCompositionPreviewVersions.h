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
        : sectionNames(allocator), sections(allocator), slotNames(allocator), tracks(allocator) {
    }

    // 놓인 순서의 섹션과 줄이다. 이름과 번호의 수가 같다.
    Array<Text> sectionNames;
    Array<uint32> sections;
    Array<Text> slotNames;
    Array<uint32> tracks;
    // 눈금의 frame rate다.
    double frameRate = 0.0;
};

// 미리 보기에 쓴 판을 로드한 자료와 짝짓는다(Docs/Design/AnimationComposition 13.15.5절). 쓴 것이
// 로드되기 전에 또 쓸 수 있으므로 짝이 정해질 때까지 모두 기억한다. World와 편집기는 이름 풀이 달라
// 글로 견준다.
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
    // Busy다. 오류: 할당 실패도 있다. 실패하면 그대로다.
    Result<void> Add(const AnimationCompositionEdits& edits) noexcept;

    // data와 섹션과 슬롯의 이름이 모두 같은, 가장 나중에 적은 판이다. 그보다 먼저 적은 것은 버린다.
    // 섹션과 줄이 같으면 다른 판과 짝지어도 번호가 같다. 없으면 null이다. 다음 호출까지 유효하다.
    const AnimationCompositionPreviewVersion* Match(const AnimationCompositionData& data,
                                                    NamePool& names) noexcept;

    // 마지막 Match가 준 것이 가장 나중에 적은 판인지다.
    bool IsLatest() const noexcept {
        return versions_.Size() == 1;
    }

    void Clear() noexcept {
        versions_.Clear();
    }

private:
    Array<AnimationCompositionPreviewVersion> versions_;
};

} // namespace rocks::editor
