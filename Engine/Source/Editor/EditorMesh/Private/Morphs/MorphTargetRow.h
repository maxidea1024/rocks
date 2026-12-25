#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/CheckState.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class SpinBox;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class MorphTargetList;
struct MorphTargetInfo;

// MorphTargetList의 행이다(Docs/Design/MeshEditor 17.10절 MX9f1 3·4): 이름과 LOD 0의 상태, 가중치
// 칸, Auto 체크, 정점 수. 칸 자리는 열 머리를 따른다. 목록이 행을 다시 쓰므로 Bind가 값을 바꾼다.
// 바탕과 글자색은 목록이 맡는다. 소유 스레드 전용이다.
class MorphTargetRow final : public ui::Element {
    ROCKS_UI_ELEMENT(MorphTargetRow, ui::Element)

public:
    MorphTargetRow(Allocator& allocator, MorphTargetList& list) noexcept;
    ~MorphTargetRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당·셰이핑의 오류.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;
    // 가중치 칸과 체크를 상태에 맞춘다. 끌거나 치는 중인 가중치는 그대로 둔다.
    void SyncWeight() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 보이는 morph의 이름이다.
    Name Target() const noexcept {
        return target_;
    }

    // 시험이 보는 칸이다.
    ui::TextLabel* NameLabel() const noexcept;
    ui::TextLabel* Suffix() const noexcept;
    ui::SpinBox* Weight() const noexcept;
    ui::CheckBox* Automatic() const noexcept;
    ui::TextLabel* Vertices() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 끌기 시작할 때의 값이다.
    struct Drag {
        // 덮어쓴 값이다. 빈 값이면 Auto였다.
        Optional<float> prior{};
        bool canceled = false;
    };

    struct Wheel {
        // 덮어쓴 값이다. 빈 값이면 Auto였다.
        Optional<float> prior{};

        // 가중치 칸이 보이던 값이다.
        float Shown() const noexcept {
            return prior.HasValue() ? prior.Value() : 0.0f;
        }
    };

    Result<void> BuildWeight() noexcept;
    Result<void> BindName(const MorphTargetInfo& info) noexcept;
    Result<void> BindToolTips(const MorphTargetInfo& info) noexcept;
    void HandleDragBegin() noexcept;
    void HandleDragCanceled() noexcept;
    void HandleChanged(double value) noexcept;
    void HandleCommitted(double value, ui::SpinCommitReason reason) noexcept;
    void HandleAutomatic(ui::CheckState state) noexcept;
    // target을 앞의 상태로 되돌린다. 빈 값이면 Auto다.
    void RestoreWeight(Name target, Optional<float> prior) noexcept;
    float ShownWeight(Name target) const noexcept;

    Allocator& allocator_;
    MorphTargetList& list_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> suffix_;
    SharedPtr<ui::SpinBox> weight_;
    SharedPtr<ui::CheckBox> automatic_;
    SharedPtr<ui::TextLabel> vertices_;
    ui::TableItem item_{};
    Name target_{};
    // 가중치 칸이 보이는 morph다. 고치는 동안 행이 다른 항목을 받으면 확정은 앞 morph의 것이다.
    Name weightTarget_{};
    Optional<Drag> drag_{};
    // 글을 치는 동안 휠로 바꾸기 전의 상태다. 바꾼 채로 초점이 나가면 고른 것 모두에 쓴다.
    Optional<Wheel> wheel_{};
};

} // namespace rocks::editor
