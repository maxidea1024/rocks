#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeLiveContentSource.h>
#include <NodeGraph/GraphDocument.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphBlendPicture;
class AnimationGraphLive;
class AnimationGraphLiveControl;
class AnimationGraphPlaybackSlider;

// 캔버스 하나의 노드 안에 재생 위치 막대와 블렌드의 그림을 둔다(Docs/Design/AnimationGraph 26.4절).
// 요소는 노드가 쥐고 여기서는 약하게 잡는다. UI 스레드 전용이다.
//
// 사용 예(AnimationGraphLiveCanvas):
//   content->Start(live, control, shaper);   // 셋은 Stop까지 산다
//   canvas.SetNodeLiveContentSource(content);
//   ... 자료가 바뀔 때마다: content->Refresh();
//   content->Stop();
class AnimationGraphLiveContent final : public GraphNodeLiveContentSource,
                                        public EnableSharedFromThis<AnimationGraphLiveContent> {
public:
    // allocator는 만든 요소보다 오래 산다.
    explicit AnimationGraphLiveContent(Allocator& allocator) noexcept
        : allocator_(allocator), shown_(allocator) {
    }

    void Start(const AnimationGraphLive& live, AnimationGraphLiveControl& control,
               const SharedPtr<ui::TextShaper>& shaper) noexcept;
    // 여러 번 불러도 된다. 남은 요소는 아무 일도 하지 않는다.
    void Stop() noexcept;

    // 화면에 보이는 자료를 요소들에 넣는다.
    void Refresh() noexcept;

    // node의 요소다(시험·진단). 없거나 다른 종류면 null이다.
    SharedPtr<AnimationGraphPlaybackSlider> FindSlider(Guid node) const noexcept;
    SharedPtr<AnimationGraphBlendPicture> FindPicture(Guid node) const noexcept;

    // --- GraphNodeLiveContentSource ---
    Optional<Vec2> LiveContentSize(const nodegraph::GraphNode& node) const noexcept override;
    Result<SharedPtr<ui::Element>> MakeLiveContent(Guid node) noexcept override;

private:
    // 노드 하나에 둔 것이다. 둘 가운데 하나만 있다.
    struct Shown {
        Guid node;
        WeakPtr<AnimationGraphPlaybackSlider> slider;
        WeakPtr<AnimationGraphBlendPicture> picture;
    };

    enum class Kind : uint8 {
        None,
        Playback,
        Blend,
    };

    Kind KindOf(const nodegraph::GraphNode& node) const noexcept;
    Result<Kind> ReadKind(Guid node) const noexcept;
    Result<SharedPtr<ui::Element>> MakeSlider(Guid node) noexcept;
    Result<SharedPtr<ui::Element>> MakePicture(Guid node) noexcept;
    void ShowPlayback(Guid node, AnimationGraphPlaybackSlider& slider) const noexcept;
    void ShowBlend(Guid node, AnimationGraphBlendPicture& picture) const noexcept;
    // 손잡이를 옮겼다. 이 수보다 뒤에 모은 자료가 옮긴 뒤의 것이다.
    Optional<uint64> MovePlayback(Guid node, float ratio) noexcept;

    Allocator& allocator_;
    const AnimationGraphLive* live_ = nullptr;
    AnimationGraphLiveControl* control_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    Array<Shown> shown_;
};

} // namespace rocks::editor
