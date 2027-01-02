#pragma once

#include "AnimationCompositionNewSegment.h"
#include "AnimationCompositionWorkspace.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

class DragOperation;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AssetDragOperation;

// Asset Browser에서 끌어 온 클립을 슬롯 줄에 놓는다(Docs/Design/AnimationComposition 13.14.7절).
// 끄는 동안 들어갈 자리에 세로선을 보이고, 할 일이나 놓을 수 없는 까닭을 끌기 장식에 적는다. 파생
// 컴포지션이면 세그먼트 위에서만 받고 그 클립을 바꾼다(14.5절).
//
// 사용 예:
//   auto drops = SharedPtr<AnimationCompositionDropTarget>::TryMake(allocator, allocator);
//   (void)drops.Value()->Start(Move(workspace));
//   ...
//   drops.Value()->Stop();   // edits를 놓기 전에
//
// UI 스레드 전용이다.
class AnimationCompositionDropTarget final
    : public EnableSharedFromThis<AnimationCompositionDropTarget> {
public:
    explicit AnimationCompositionDropTarget(Allocator& allocator) noexcept;
    ~AnimationCompositionDropTarget() noexcept;

    AnimationCompositionDropTarget(const AnimationCompositionDropTarget&) = delete;
    AnimationCompositionDropTarget& operator=(const AnimationCompositionDropTarget&) = delete;

    // 트랙의 끌기 처리기를 단다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(AnimationCompositionWorkspace&& workspace) noexcept;
    // 처리기를 떼고 재료를 놓는다.
    void Stop() noexcept;

private:
    // 끄는 클립 하나다.
    struct Clip {
        AssetId asset{};
        Text name{};
    };

    // 놓을 자리다. track은 초안의 자리이고, 줄이 하나도 없으면 0이다.
    struct Spot {
        uint32 track = 0;
        double time = 0.0;
        // 클립을 바꿀 세그먼트다. 비어 있으면 새로 넣는다.
        Optional<uint32> segment{};
    };

    // 놓으면 생기는 일이다. hint는 받으면 할 일, 받지 않으면 그 까닭이다.
    struct Plan {
        Optional<Spot> spot{};
        Text hint{};
    };

    ui::DragOverReply Over(const ui::DragEvent& event) noexcept;
    bool Drop(const ui::DragEvent& event) noexcept;
    void Leave(const ui::DragEvent& event) noexcept;

    // 끄는 것을 연다. 하나라도 놓을 수 없으면 refusal_에 까닭을 적는다.
    void ReadDragged(const AssetDragOperation& drag) noexcept;
    // 창 좌표 position의 줄과 시간이다. 받지 않는 곳이면 비어 있다.
    Optional<Spot> FindSpot(Vec2 position) const noexcept;
    // 초안의 사본에 넣어 보고 세로선을 옮긴다.
    Plan MakePlan(Vec2 position) noexcept;
    // 자식에서 position의 세그먼트의 클립을 바꾸는 계획이다.
    Plan MakeReplacePlan(Vec2 position) noexcept;
    Result<void> Insert(const Spot& spot) noexcept;
    Text PlacedText(uint32 track) const noexcept;

    Allocator& allocator_;
    AnimationCompositionWorkspace workspace_{};
    // clips_를 읽은 끌기다.
    WeakPtr<ui::DragOperation> read_;
    Array<Clip> clips_;
    // clips_와 같은 순서다.
    Array<AnimationCompositionNewSegment> segments_;
    Text refusal_{};
    // 줄이 없는 에셋에 만드는 줄의 슬롯이다.
    Name newSlot_{};
    // 마지막 Over의 판정이다. 받지 않은 자리에 놓아도 OnDrop이 온다.
    bool isAccepted_ = false;
};

} // namespace rocks::editor
