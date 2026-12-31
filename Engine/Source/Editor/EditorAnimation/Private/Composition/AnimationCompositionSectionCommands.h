#pragma once

#include "AnimationCompositionSelection.h"
#include "AnimationCompositionWorkspace.h"

#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 섹션에 하는 일이다(Docs/Design/AnimationComposition 13.8.1, 13.14.6절). 어느 것이든 실행 취소 한
// 단계이고, 할 수 없으면 아무것도 바꾸지 않는다. number는
// AnimationCompositionEdits::SectionNumber다. AnimationCompositionCommands가 쥔다. UI 스레드
// 전용이다.
class AnimationCompositionSectionCommands final {
public:
    // workspace는 이 객체보다 오래 산다. 비워지면(놓인 창) 부르지 않는다.
    AnimationCompositionSectionCommands(Allocator& allocator,
                                        const AnimationCompositionWorkspace& workspace) noexcept;

    // time(초)에 놓을 새 섹션의 시간이다. 프레임에 맞추는 중이면 맞추고, 0과 끝의 한 프레임 앞
    // 사이로 자른다.
    double NewTime(double time) const noexcept;
    // NewTime의 자리에 만들 수 없는 까닭이다. 만들 수 있으면 빈 Text다.
    Text AddProblem(double time) const noexcept;
    // name을 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 Text다. self는 이름을 바꾸는 섹션이고, 새
    // 섹션이면 비어 있다.
    Text NameProblem(StringView name, const Optional<uint32>& self) const noexcept;

    // NewTime의 자리에 만들고 고른다.
    void Add(StringView name, double time) noexcept;
    // 없어진 번호면 아무 일도 하지 않는다. SetTime도 같다.
    void Rename(uint32 number, StringView name) noexcept;
    // time(초)으로 옮긴다. 한 프레임과 끝의 한 프레임 앞 사이로 자른다. 첫 섹션은 그대로다.
    void SetTime(uint32 number, double time) noexcept;

    // ---- 연결 ----

    // number 뒤에 next가 이어지게 한다. 비어 있으면 끝난다. 없어진 번호면 아무 일도 하지 않는다.
    void SetNext(uint32 number, const Optional<uint32>& next) noexcept;
    // 놓인 순서로 잇고 마지막은 비운다. 이미 그러면 할 수 없다.
    bool CanLinkInOrder() const noexcept;
    void LinkInOrder() noexcept;
    // 모두 비운다. 이미 비었으면 할 수 없다.
    bool CanClearLinks() const noexcept;
    void ClearLinks() noexcept;

    // 고른 섹션이 하나뿐이고 다른 것은 고르지 않았으면 그 번호다.
    Optional<uint32> OnlySelected() const noexcept;
    // 하나는 남아야 한다.
    bool CanRemove() const noexcept;
    // 고른 섹션만 지운다. 모두 골랐으면 첫 섹션이 남는다. 함께 고른 세그먼트는 남는다.
    void Remove() noexcept;

private:
    AnimationCompositionSelection Read() const noexcept;
    double FrameLength() const noexcept;

    Allocator& allocator_;
    const AnimationCompositionWorkspace& workspace_;
};

} // namespace rocks::editor
