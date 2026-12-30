#pragma once

#include <Object/ClassRef.h>
#include <UiWidget/Core/PanelWidget.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Lists/RadialBoxSettings.h>

namespace rocks::ui {

// 엔트리 배치 방식이다(UE EDynamicBoxType — Docs/Design/UiToolkit 46.2절).
ROCKS_ENUM(ScriptType)
enum class DynamicBoxType : uint8 {
    Vertical,
    Horizontal,
    Wrap,
    VerticalWrap,
    Overlay,
    Radial
};

// 모든 엔트리를 유지하는 패널의 배치 방식을 고른다. 엔트리 수가 많아 가상화가 필요하면
// ListViewBaseWidget을 사용한다. 배치 방식을 바꾸려면 화면에서 떼고 ReleaseElements를 호출한다.
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API DynamicEntryBoxBaseWidget : public PanelWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit DynamicEntryBoxBaseWidget(Allocator& allocator) noexcept;
    Result<void> SetBoxType(DynamicBoxType type) noexcept;
    DynamicBoxType BoxType() const noexcept;
    // 가로·세로 상자는 주축 간격, 줄바꿈 상자는 양 축 간격, 겹침 상자는 누적 오프셋으로 쓴다.
    Result<void> SetEntrySpacing(Vec2 spacing) noexcept;
    // 겹침 배치에서 연속된 엔트리 사이에 더할 오프셋을 순환한다. 빈 배열은 기본 간격을 쓴다.
    Result<void> SetSpacingPattern(Span<const Vec2> steps) noexcept;
    Span<const Vec2> GetSpacingPattern() const noexcept;
    Result<void> SetRadialSettings(const RadialBoxSettings& settings) noexcept;
    const RadialBoxSettings& GetRadialSettings() const noexcept;
    Vec2 EntrySpacing() const noexcept;
    Result<ObjectHandle> EntryAt(ObjectRegistry& objects, usize index) const noexcept;
    // 엔트리를 뒤에서부터 반납한다. 제거 실패 시 남은 엔트리는 패널과 풀의 소유권을 유지한다.
    Result<void> ResetEntries(ObjectRegistry& objects) noexcept;
    // UserWidget 엔트리는 회수 풀에 넣고 패널에서 뗀다(다음 CreateEntryInternal이 같은 클래스면
    // 다시 쓴다). 그 밖의 자식은 그냥 뗀다. 오류: 엔트리를 만들거나 떼는 중 Busy, 그 밖은
    // PanelWidget::RemoveChild와 같다.
    Result<void> RemoveChild(ObjectRegistry& objects, ObjectHandle child) noexcept override;

protected:
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    // type의 엔트리를 끝에 붙인다(UE UDynamicEntryBoxBase::CreateEntryInternal — Docs/Design/
    // UiToolkit 51.7절 "UG3c 구현 세부" 1항). 회수 풀에 같은 클래스가 있으면 다시 쓰고, 없으면 이
    // 위젯의 WidgetTree에 "Entry{n}" 이름으로 만든다. 다시 쓴 엔트리의 모델 값은 부르는 쪽이 다시
    // 넣는다. 오류: 만드는 중 다시 부르면 Busy, 클래스를 풀지 못하면 그 오류, outer가
    // WidgetTree가 아니면 그 Resolve 오류, 만들기·붙이기 오류.
    Result<ObjectHandle> CreateEntryInternal(ObjectRegistry& objects,
                                             ClassRef<UserWidget> type) noexcept;

private:
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "inactive") ObjectRefArray<UserWidget> inactive_;
    ROCKS_NATIVE() uint64 nextEntry_ = 0;
    ROCKS_NATIVE() bool changing_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "spacingPattern", Edit, Category = "Entry Layout",
                   EnableIf = "boxType == DynamicBoxType::Overlay")
    Array<Vec2> spacingPattern_;
    ROCKS_PROPERTY(ReadOnly, Name = "radialSettings", Edit, Category = "Entry Layout",
                   DisplayName = "Radial Box Settings",
                   EnableIf = "boxType == DynamicBoxType::Radial")
    RadialBoxSettings radialSettings_{};
    ROCKS_PROPERTY(ReadOnly, Name = "boxType", Edit, Category = "Dynamic Entry Box",
                   DisplayName = "Entry Box Type")
    DynamicBoxType boxType_ = DynamicBoxType::Vertical;
    ROCKS_PROPERTY(ReadOnly, Name = "entrySpacing", Edit, Category = "Entry Layout",
                   EnableIf = "boxType != DynamicBoxType::Radial")
    Vec2 entrySpacing_{};
};

} // namespace rocks::ui
