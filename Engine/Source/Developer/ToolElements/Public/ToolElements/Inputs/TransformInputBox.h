#pragma once

#include <Core/Math/Transform.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class TextLabel;

// 이름 칸 최소 폭이다(UE ComponentTransformDetails 240행). 이름 칸 여백·행 사이 간격은 테마 키
// "TransformInputBox.NamePadding"·"TransformInputBox.RowGap"이다(Docs/Design/UiToolkit 42.7절
// UWS3a3).
inline constexpr float TransformNameMinWidth = 50.0f;

// 변환 입력 설정이다(34.3절).
struct TransformInputOptions {
    float fontSize = 0;
    // 행 구성이다(UE ConstructLocation/Rotation/Scale — 끈 행은 두지 않는다).
    bool showLocation = true;
    bool showRotation = true;
    bool showScale = true;
    // 대상이 여럿이면 스핀을 끈다(UE 528·573·653행). 첫 상태다 — 실행 중에는 SetMultipleTargets.
    bool multipleTargets = false;
    // 위치 단위(cm) 기호 표시다(UE bDisplayUnitsOnComponentTransforms 기본 false). 꺼도 "1m"
    // 입력은 받는다(Docs/Design/UiToolkit 24.4절 단위 숨김 — UE는 받지 않는다).
    bool displayLocationUnits = false;
};

// 변환 입력이다(Docs/Design/UiToolkit 34.3절 — UE 디테일 패널 Transform 행,
// ComponentTransformDetails). 행마다 [이름(Location·Rotation·Scale)][값 칸(TransformRowValue —
// 배율은 잠금)][기본값 되돌리기]다. 값은 행별 Optional 성분 아홉(섞인 값은 빈 성분)이고 회전은
// Euler 그대로 지킨다(quaternion을 거치지 않는다). 되돌리기 화살표는 기본과 다르거나 값이 섞였을 때
// 보인다(UE 1046–1113행). 판단·동작은 행 콜백(SetDiffersFromDefault·SetOnResetToDefault)으로 받고,
// 없으면 위치·회전 0, 배율 1과 비교·복원한다. 이름 칸 오른쪽 클릭은 Copy·Paste 메뉴다(UE
// CopyAction·PasteAction — 글자는 UE ToString 형식, TransformRowText). 디테일 격자(35장)는 이 상자
// 대신 TransformRowValue를 행마다 쓴다.
//
// 사용 예:
//   auto box = SharedPtr<TransformInputBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)box.Value()->Initialize({.fontSize = 10});
//   (void)box.Value()->SetComponent(TransformRow::Location, 0, 100.0);
//   box.Value()->SetOnComponentCommitted(...);
class ROCKS_TOOLELEMENTS_API TransformInputBox final : public Element {
    ROCKS_UI_ELEMENT(TransformInputBox, Element)

public:
    using RowQuery = Delegate<bool(TransformRow)>;
    using RowAction = Delegate<void(TransformRow)>;

    TransformInputBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                      Platform platform) noexcept;
    ~TransformInputBox() noexcept override;

    // 한 번만 부른다(두 번째는 AlreadyExists). 행이 하나도 없거나 글꼴 크기가 잘못되면
    // InvalidArgument다.
    Result<void> Initialize(const TransformInputOptions& options) noexcept;

    // 행의 값 칸이다(끈 행은 null).
    TransformRowValue* RowValue(TransformRow row) const noexcept;
    ResetToDefaultButton* RowReset(TransformRow row) const noexcept;

    // 성분 하나를 준다(비우면 섞인 값). 끈 행이면 NotFound, 번호가 범위 밖이면 InvalidArgument다.
    Result<void> SetComponent(TransformRow row, uint32 component, Optional<double> value) noexcept;
    Optional<double> GetComponent(TransformRow row, uint32 component) const noexcept;
    // 대상이 여럿인지다(true면 모든 행의 스핀을 끈다 — 글자 입력만, UE 528·573·653행). 선택이
    // 바뀌는 디테일 패널이 다시 만들지 않고 부른다.
    Result<void> SetMultipleTargets(bool multiple) noexcept;
    bool IsMultipleTargets() const noexcept;
    // 보조 편의다: 회전은 quaternion을 거쳐 정규화된다(yaw 190 → −170 — 34.3절). Euler를 지키려면
    // SetComponent를 쓴다.
    Result<void> SetTransform(const Transform& transform) noexcept;

    // 기본값 판단·복원이다(UE FResetToDefaultOverride). 비우면 위치·회전 0, 배율 1 기준이다.
    void SetDiffersFromDefault(RowQuery&& query) noexcept;
    void SetOnResetToDefault(RowAction&& action) noexcept;
    // 되돌리기 화살표 보임을 다시 정한다(바깥에서 값·기본값이 바뀌었을 때).
    void RefreshResetButtons() noexcept;

    void SetOnComponentChanged(Delegate<void(TransformRow, uint32, double)>&& callback) noexcept;
    void SetOnComponentCommitted(
        Delegate<void(TransformRow, uint32, double, SpinCommitReason)>&& callback) noexcept;
    void SetOnDragBegin(Delegate<void(TransformRow, uint32)>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void(TransformRow, uint32, double)>&& callback) noexcept;

    // 행 값을 클립보드에 쓰고 읽는다(이름 칸 메뉴 Copy·Paste — 섞인 값이면 Copy는 InvalidArgument,
    // 클립보드가 없으면 NotReady, 글자가 형식에 맞지 않으면 그 오류). Paste·기본값 복원은 세 성분을
    // 먼저 모두 정하고(하나라도 실패하면 앞 값으로 되돌리고 그 오류) 성분마다 확정 콜백(Enter 사유
    // — 코드가 준 확정)을 칸이 맞춘 값으로 부른다.
    Result<void> CopyRow(TransformRow row) noexcept;
    Result<void> PasteRow(TransformRow row) noexcept;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // 이름 칸 여백·행 사이 간격을 테마 키("TransformInputBox.*")로 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    struct RowParts {
        SharedPtr<Element> line;
        // 이름 칸 상자다(최소 폭 50 — 오른쪽 클릭 메뉴 판정).
        SharedPtr<Element> nameCell;
        SharedPtr<TextLabel> name;
        SharedPtr<TransformRowValue> value;
        SharedPtr<ResetToDefaultButton> reset;
    };

    Result<void> BuildRow(TransformRow row, const TransformInputOptions& options) noexcept;
    bool RowDiffers(TransformRow row) const noexcept;
    void ResetRow(TransformRow row) noexcept;
    Result<SharedPtr<Element>> MakeRowMenu(TransformRow row) noexcept;
    // 세 성분을 한꺼번에 정하고(실패하면 앞 값으로 되돌림) 확정 콜백을 칸 값으로 부른다.
    Result<void> CommitRow(TransformRow row,
                           const double (&values)[TransformComponentCount]) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    RowParts rows_[TransformRowCount];
    SharedPtr<Element> column_;
    SharedPtr<MenuAnchor> menu_;
    RowQuery differs_;
    RowAction reset_;
    bool multipleTargets_ = false;
    Delegate<void(TransformRow, uint32, double)> changed_;
    Delegate<void(TransformRow, uint32, double, SpinCommitReason)> committed_;
    Delegate<void(TransformRow, uint32)> dragBegin_;
    Delegate<void(TransformRow, uint32, double)> dragEnd_;
};

} // namespace rocks::ui
