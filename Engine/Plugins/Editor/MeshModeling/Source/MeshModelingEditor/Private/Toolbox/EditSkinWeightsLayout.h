#pragma once

#include "EditSelectedWeightsRows.h"
#include "SkinWeightPanelLink.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/Tools/EditSkinWeightsColor.h>
#include <MeshModelingTools/Tools/EditSkinWeightsEditingMode.h>
#include <MeshModelingTools/Tools/EditSkinWeightsMode.h>

namespace rocks::ui {

class Element;
class SegmentedControl;

} // namespace rocks::ui

namespace rocks::editor {

struct EditSkinWeightsToolSettings;
struct SkeletalMeshModelingLink;

// Toolbox에서 Edit Skin Weights의 설정을 보이는 배치다(Docs/Design/MeshModeling 6.1절 — UE
// FSkinWeightDetailCustomization). 고른 편집 방식의 묶음만 보이고, 붓은 지금 통하는 방식의 것만
// 보인다. MeshToolbox가 갖고, 그 보기보다 오래 산다. UI 스레드 전용이다.
class EditSkinWeightsLayout {
public:
    enum class Bar : uint8 {
        Editing,
        Mode,
        Falloff,
        Color
    };

    EditSkinWeightsLayout(Allocator& allocator, SharedPtr<SkeletalMeshModelingLink> link) noexcept;

    EditSkinWeightsLayout(const EditSkinWeightsLayout&) = delete;
    EditSkinWeightsLayout& operator=(const EditSkinWeightsLayout&) = delete;

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    // 도구나 되돌리기가 바꾼 것을 보이는 행과 막대에 맞춘다.
    void Follow() noexcept;

    // 시험용이다. 지금 보이는 막대다(없으면 null).
    SharedPtr<ui::SegmentedControl> BarOf(Bar bar) const noexcept {
        return bars_[static_cast<usize>(bar)].Lock();
    }
    // 시험과 self-check용이다.
    const SkinWeightPanelLink& PanelLink() const noexcept {
        return link_;
    }
    const EditSelectedWeightsRows& Selected() const noexcept {
        return selected_;
    }

private:
    static constexpr usize BarCount = 4;

    // 보이는 행을 정하는 값들이다.
    struct Shape {
        EditSkinWeightsEditingMode editing = EditSkinWeightsEditingMode::Brush;
        EditSkinWeightsMode mode = EditSkinWeightsMode::Add;
        bool linksRadius = true;
        EditSkinWeightsColor color = EditSkinWeightsColor::Greyscale;

        friend bool operator==(const Shape&, const Shape&) noexcept = default;
    };

    static Shape ShapeOf(const EditSkinWeightsToolSettings& settings) noexcept;
    static uint64 ValueOf(const EditSkinWeightsToolSettings& settings, Bar bar) noexcept;

    Result<void> AddBrushRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddBar(InspectorLayoutBuilder& layout, Bar bar) noexcept;
    Result<void> AddField(InspectorLayoutBuilder& layout, StringView category, StringView tag,
                          StringView field, InspectorRowFactory&& afterValue = {}) noexcept;
    Result<SharedPtr<ui::Element>> MakeBar(Allocator& allocator, Bar bar) noexcept;
    Result<SharedPtr<ui::Element>> MakeLink(Allocator& allocator) noexcept;

    void Choose(Bar bar, uint64 value) noexcept;
    void SetLinked(bool linked) noexcept;

    SkinWeightPanelLink link_;
    EditSelectedWeightsRows selected_;
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shape shown_{};
    WeakPtr<ui::SegmentedControl> bars_[BarCount];
};

} // namespace rocks::editor
