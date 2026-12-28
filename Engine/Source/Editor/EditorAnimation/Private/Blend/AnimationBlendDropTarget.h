#pragma once

#include "AnimationBlendDropSpot.h"

#include <AnimationTools/AnimationBlendDraftClip.h>
#include <AnimationTools/AnimationBlendPlacement.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiCore/DragOverReply.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class DragOperation;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendEdits;
class AnimationBlendGridView;
class AnimationBlendMeasurements;
class AssetDragOperation;

// Asset Browser에서 끌어 온 클립을 격자 화면에 놓는다(Docs/Design/AnimationBlend 10.5.4절). 표본의
// 위면 클립을 바꾸고, 그 밖에는 표본을 더한다. 분석이 있는 축은 잰 값에 놓는다. 끄는 동안 놓을
// 자리를 화면에 표시하고, 할 일이나 놓을 수 없는 까닭을 끌기 장식에 적는다.
//
// 사용 예:
//   auto drops = SharedPtr<AnimationBlendDropTarget>::TryMake(allocator, allocator);
//   (void)drops.Value()->Start({.edits = &edits, .measurements = &measurements,
//                               .packages = &packages, .view = view, .onNotice = notify});
//   ...
//   drops.Value()->Stop();   // edits를 놓기 전에
//
// UI 스레드 전용이다.
class AnimationBlendDropTarget final : public EnableSharedFromThis<AnimationBlendDropTarget> {
public:
    using NoticeHandler = Delegate<void(const Text&)>;

    // 포인터는 Stop까지 산다. onNotice는 놓았지만 재지 못한 클립이 있다고 알린다(없어도 된다). 놓지
    // 못한 까닭은 edits의 onFailed로 간다.
    struct StartArgs {
        AnimationBlendEdits* edits = nullptr;
        AnimationBlendMeasurements* measurements = nullptr;
        EditorPackageSet* packages = nullptr;
        SharedPtr<AnimationBlendGridView> view{};
        NoticeHandler onNotice{};
    };

    explicit AnimationBlendDropTarget(Allocator& allocator) noexcept;
    ~AnimationBlendDropTarget() noexcept;

    AnimationBlendDropTarget(const AnimationBlendDropTarget&) = delete;
    AnimationBlendDropTarget& operator=(const AnimationBlendDropTarget&) = delete;

    // 화면의 끌기 처리기를 단다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // 처리기를 떼고 재료를 놓는다. onNotice 안에서 불러도 된다.
    void Stop() noexcept;

private:
    // 끄는 클립 하나다.
    struct Clip {
        ObjectHandle object{};
        AnimationBlendDraftClip value{};
        Text name{};
    };

    // 놓으면 생기는 일이다. hint는 받으면 할 일, 받지 않으면 그 까닭이다.
    struct Plan {
        bool isAccepted = false;
        bool isReplacing = false;
        AnimationBlendPlacement placement{};
        Text hint{};
    };

    ui::DragOverReply Over(const AnimationBlendDropSpot& spot, const ui::DragEvent& event) noexcept;
    bool Drop(const AnimationBlendDropSpot& spot, const ui::DragEvent& event) noexcept;
    void Leave(const ui::DragEvent& event) noexcept;

    // 끄는 것을 연다. 하나라도 놓을 수 없으면 refusal_에 까닭을 적는다.
    void ReadDragged(const AssetDragOperation& drag) noexcept;
    // 열지 않고 아는 까닭이다. 없으면 빈 Text다.
    Text FindTypeRefusal(const AssetDragOperation& drag) const noexcept;
    // 여럿을 끌면 까닭 앞에 클립의 이름을 붙인다.
    static Text NamedReason(usize count, Text&& name, Text&& reason) noexcept;
    Result<void> ReadClip(const AssetDragOperation& drag, usize item) noexcept;
    // 클립마다 분석이 있는 축을 잰다. 재지 못한 것은 unmeasured_에 센다.
    Result<void> MeasureClips() noexcept;
    Plan MakePlan(const AnimationBlendDropSpot& spot) noexcept;
    Text PlacedText(const Plan& plan, uint32 replaced, Vec2 first) const noexcept;
    Text BlockedText(const AnimationBlendPlaced& placed) const noexcept;
    void NotifyUnmeasured() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // clips_를 읽은 끌기다.
    WeakPtr<ui::DragOperation> read_;
    Array<Clip> clips_;
    Text refusal_{};
    // clips_와 같은 순서다. 배치가 빌린다.
    Array<AnimationBlendPlacedClip> placed_;
    uint32 unmeasured_ = 0;
    // 재지 못한 첫 클립과 그 까닭이다.
    uint32 firstUnmeasured_ = 0;
    ErrorCode measureError_ = ErrorCode::None;
    // 마지막 Over의 판정이다. 받지 않은 자리에 놓아도 OnDrop이 온다.
    bool isAccepted_ = false;
};

} // namespace rocks::editor
