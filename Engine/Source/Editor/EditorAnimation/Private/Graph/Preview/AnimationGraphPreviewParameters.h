#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <UiCore/Element.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::ui {

class PropertyGrid;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphPreview;
class AnimationGraphPreviewRows;

// Preview Parameters 탭의 내용이다(Docs/Design/AnimationGraph 23.7절). 미리 보기의 캐릭터에게 줄
// 파라미터 값과 전이 요청을 보인다. 에셋은 바꾸지 않는다. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto panel = SharedPtr<AnimationGraphPreviewParameters>::TryMake(allocator, allocator);
//   (void)panel.Value()->Initialize({.preview = preview, .names = names, .ui = ui});
//   if (panel.Value()->NeedsUpdate()) { panel.Value()->Update(); }   // preview->Update() 뒤
//   panel.Value()->Release();                                        // preview->Release() 전
class AnimationGraphPreviewParameters final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphPreviewParameters, ui::Element)

public:
    struct Args {
        SharedPtr<AnimationGraphPreview> preview{};
        // 문서의 이름이 든 pool이다.
        NamePool* names = nullptr;
        InspectorRowUi ui{};
    };

    explicit AnimationGraphPreviewParameters(Allocator& allocator) noexcept;
    ~AnimationGraphPreviewParameters() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당과 격자의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 파라미터의 구조가 바뀌었으면 줄을 다시 짓고, 값만 바뀌었으면 칸을 맞춘다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // 미리 보기를 놓고 줄을 비운다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    AnimationGraphPreviewRows* Rows() const noexcept {
        return rows_.Get();
    }

    ui::PropertyGrid* Grid() const noexcept {
        return grid_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 칸에 보이는 것이 달라질 수 있는 상태다.
    struct Seen {
        uint64 values = 0;
        // 기본값이 바뀐 것을 안다.
        uint64 reads = 0;
        // 보이는 바깥 그래프의 것이다. 없으면 0이다.
        uint64 outerValues = 0;
        uint64 outerReads = 0;
        // 핀이 정하는 줄이 화면에 있거나 다른 캐릭터를 따라 할 때만 센다.
        uint64 advances = 0;
        uint64 request = 0;
        bool canRequest = false;
        bool isFollowing = false;

        bool operator==(const Seen&) const noexcept = default;
    };

    Seen Look() const noexcept;

    Allocator& allocator_;
    SharedPtr<AnimationGraphPreview> preview_;
    // 격자보다 오래 산다.
    SharedPtr<AnimationGraphPreviewRows> rows_;
    SharedPtr<ui::PropertyGrid> grid_;
    Seen seen_{};
};

} // namespace rocks::editor
