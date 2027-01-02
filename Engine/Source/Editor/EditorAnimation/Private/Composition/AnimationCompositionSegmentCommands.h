#pragma once

#include "AnimationCompositionNewSegment.h"
#include "AnimationCompositionSelection.h"
#include "AnimationCompositionWorkspace.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::editor {

struct AnimationCompositionCopiedSegment;

// 붙일 자리다.
struct AnimationCompositionPasteSpot {
    // 줄의 번호(AnimationCompositionEdits::TrackNumber)다. 비어 있으면 첫 줄이다.
    Optional<uint32> track{};
    double time = 0.0;
};

// 고른 세그먼트에 하는 일이다(Docs/Design/AnimationComposition 13.14.6절). 어느 것이든 실행 취소 한
// 단계이고, 할 수 없으면 아무것도 바꾸지 않는다. AnimationCompositionCommands가 쥔다. UI 스레드
// 전용이다.
class AnimationCompositionSegmentCommands final {
public:
    // workspace는 이 객체보다 오래 산다. 비워지면(놓인 창) 부르지 않는다.
    AnimationCompositionSegmentCommands(Allocator& allocator,
                                        const AnimationCompositionWorkspace& workspace) noexcept;

    bool CanRemove() const noexcept;
    bool CanCopy() const noexcept;
    bool CanCut() const noexcept;
    bool CanDuplicate() const noexcept;
    // 클립보드의 글이 세그먼트인지다. 판이 달라도 참이고, 누르면 까닭을 알린다.
    bool CanPaste() const noexcept;
    bool CanResetLength() const noexcept;
    // 복사할 수 없는 까닭이다. 고른 것이 없거나 복사할 수 있으면 빈 Text다. 툴팁에 쓴다.
    Text CopyProblem() const noexcept;

    // 고른 세그먼트만 지운다. 함께 고른 섹션은 남는다.
    void Remove() noexcept;
    // 복사했으면 참이다.
    bool Copy() noexcept;
    void Cut() noexcept;
    // 줄마다 고른 마지막 것의 뒤에 넣고 새것을 고른다.
    void Duplicate() noexcept;
    // spot이 비어 있으면 고른 마지막 세그먼트의 뒤, 고른 것이 없으면 첫 줄의 현재 시간이다.
    void Paste(const Optional<AnimationCompositionPasteSpot>& spot) noexcept;
    void ResetLength() noexcept;

    // number(AnimationCompositionEdits::SegmentNumber)의 클립을 바꾼다. 없어진 번호면 아무 일도
    // 하지 않는다. 놓을 수 없는 클립이면 까닭을 알린다.
    void ReplaceClip(uint32 number, AssetId clip) noexcept;
    // 그 세그먼트의 클립을 clip으로 바꿀 수 있어 보이는지다. 목록을 거를 때 쓴다.
    bool CouldReplace(uint32 number, AssetId clip) const noexcept;
    // 자식의 그 세그먼트에 지울 바꾸기가 있는지다.
    bool CanRevert(uint32 number) const noexcept;
    // 그 세그먼트와, 부모에서 같은 클립을 쓰는 세그먼트를 부모의 클립으로 되돌린다.
    void RevertToParent(uint32 number) noexcept;

private:
    // 고른 것을 읽는다. 읽지 못하면 비어 있고 Warning이다.
    AnimationCompositionSelection Read() const noexcept;
    // 다시 넣을 수 없는 첫 세그먼트다.
    Optional<AnimationCompositionSegmentIndex>
    FindBroken(const AnimationCompositionSelection& picked) const noexcept;
    bool RemovePicked(StringView title, StringView manyTitle) noexcept;
    // 붙일 것의 클립을 연다. 하나라도 넣을 수 없으면 까닭을 알리고 거짓이다.
    bool ReadPasted(Span<const AnimationCompositionCopiedSegment> copied,
                    Array<AnimationCompositionNewSegment>& out) noexcept;
    AnimationCompositionPasteSpot DefaultSpot() const noexcept;
    void Notify(const Text& reason) const noexcept;

    Allocator& allocator_;
    const AnimationCompositionWorkspace& workspace_;
};

} // namespace rocks::editor
