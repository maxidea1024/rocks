#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 섹션의 연결에서 찾은 사슬들이다(Docs/Design/AnimationComposition 13.7.2, 13.15.4절). 사슬은 어느
// 섹션에서 연결을 따라, 이어지는 섹션이 없거나 이미 지난 섹션으로 돌아올 때까지 간 길이다. 앞의
// 어느 사슬에도 들지 않은 섹션마다 하나를 만들고, 두 섹션이 한 섹션을 가리키면 그 섹션은 두 사슬에
// 든다. 미리 보기와 Composition Sections 패널이 함께 쓴다.
//
// 사용 예:
//   AnimationCompositionChains chains(allocator);
//   if (auto built = chains.Build(sections); !built) { return built; }
//   for (uint32 chain = 0; chain < chains.Count(); ++chain) {
//       ShowRow(chains.Sections(chain), chains.LoopsTo(chain));
//   }
//
// 섹션은 놓인 순서의 번호로 가리킨다. 이름과 시간은 보지 않는다. 스레드: UI 스레드 전용이다.
class AnimationCompositionChains final {
public:
    explicit AnimationCompositionChains(Allocator& allocator) noexcept
        : sections_(allocator), chains_(allocator) {
    }

    // sections의 next를 따라 다시 찾는다. 범위를 벗어난 next는 없음으로 본다. 오류: 할당 실패. 그때
    // 앞의 것이 남는다.
    Result<void> Build(Span<const AnimationCompositionTimelineSection> sections) noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(chains_.Size());
    }

    // 사슬의 섹션을 지나는 순서로 준다. 비어 있지 않고 같은 것이 두 번 들지 않는다. 다음 Build까지
    // 유효하다. chain은 Count() 미만이어야 한다.
    Span<const uint32> Sections(uint32 chain) const noexcept;

    // 마지막 섹션이 돌아가는 이 사슬의 섹션이다. 없으면 AnimationCompositionNoSection이다.
    uint32 LoopsTo(uint32 chain) const noexcept {
        return chains_[chain].loopsTo;
    }

    bool Contains(uint32 chain, uint32 section) const noexcept;
    // 이 사슬에서 되풀이하는 섹션인지다.
    bool IsLooped(uint32 chain, uint32 section) const noexcept;

    // section이 든 첫 사슬이다. 섹션마다 하나는 있다. 없는 섹션이면 NoChain이다.
    uint32 FindFirst(uint32 section) const noexcept;
    // section에서 시작하는 사슬이다. 없으면 NoChain이다.
    uint32 FindHead(uint32 section) const noexcept;

    static constexpr uint32 NoChain = AnimationCompositionNoSection;

private:
    struct Chain {
        // sections_에서 시작하는 자리와 수다.
        uint32 first = 0;
        uint32 count = 0;
        uint32 loopsTo = AnimationCompositionNoSection;
    };

    Array<uint32> sections_;
    Array<Chain> chains_;
};

} // namespace rocks::editor
