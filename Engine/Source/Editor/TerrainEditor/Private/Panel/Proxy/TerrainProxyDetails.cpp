// 지형 Actor의 Inspector 배치(Docs/Design/Terrain 9.8.5절).
#include "TerrainProxyDetails.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainInformationLabel.h"
#include "TerrainPolyteStatusText.h"
#include "TerrainProxySelection.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorFieldToggle.h>
#include <Localization/Loc.h>
#include <Meta/GeneratedType.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Element.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr StringView ProxyDetailsOwner("TerrainEditorProxy");
constexpr StringView ProxyDetailsCategory("Information");
// 속성의 범주다(TerrainProxy.h).
constexpr StringView ProxyDetailsPolyteCategory("Polyte");
constexpr StringView ProxyDetailsPolyteTag("PolyteStatus");
constexpr StringView ProxyDetailsLoadedField("newRegionsSpatiallyLoaded");
// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView ProxyDetailsChangeTitle("Change Property Override");
constexpr StringView ProxyDetailsResetTitle("Reset Property Override");

constexpr TextLiteral ProxyDetailsCategoryText =
    Loc("TerrainEditor.ProxyDetails.Information", "Information");
constexpr TextLiteral ProxyDetailsInheritedText = Loc(
    "TerrainEditor.ProxyDetails.Inherited", "This property is inherited from the parent terrain.");
constexpr TextLiteral ProxyDetailsOverrideText =
    Loc("TerrainEditor.ProxyDetails.Override",
        "Check this box to override the parent terrain's property.");
constexpr TextLiteral ProxyDetailsCountText = Loc("TerrainEditor.ProxyDetails.Count", "{Count}");
constexpr TextLiteral ProxyDetailsSizeText = Loc("TerrainEditor.ProxyDetails.Size", "{X} x {Y}");

constexpr TextLiteral ProxyDetailsPolyteText =
    Loc("TerrainEditor.ProxyDetails.PolyteStatus", "Status");

Text ProxyDetailsShow(const Optional<int32>& count) noexcept {
    return count ? ProxyDetailsCountText.Format({{"Count", *count}})
                 : Text(ui::PropertyGridMultipleValues);
}

Text ProxyDetailsShow(const Optional<IntVec2>& size) noexcept {
    return size ? ProxyDetailsSizeText.Format({{"X", size->x}, {"Y", size->y}})
                : Text(ui::PropertyGridMultipleValues);
}

// "Information"의 줄 하나다.
struct ProxyDetailsRow {
    StringView tag;
    TextLiteral name;
    Text (*show)(const TerrainProxyInformation& shown) noexcept;
};

// 차례는 UE와 같다.
constexpr ProxyDetailsRow ProxyDetailsRows[] = {
    {"ComponentResolution",
     Loc("TerrainEditor.ProxyDetails.ComponentResolution", "Component Resolution (Verts)"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(IntVec2(shown.componentVertices, shown.componentVertices));
     }},
    {"ComponentCount", Loc("TerrainEditor.ProxyDetails.ComponentCount", "Component Count"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(shown.componentCount);
     }},
    {"ComponentSubsections",
     Loc("TerrainEditor.ProxyDetails.ComponentSubsections", "Component Subsections"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(IntVec2(shown.numSubsections, shown.numSubsections));
     }},
    {"Resolution", Loc("TerrainEditor.ProxyDetails.Resolution", "Resolution (Verts)"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(shown.resolution);
     }},
    {"RegionCount", Loc("TerrainEditor.ProxyDetails.RegionCount", "Region Count"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(Optional<int32>(shown.regionCount));
     }},
    {"TotalComponentCount",
     Loc("TerrainEditor.ProxyDetails.TotalComponentCount", "Total Component Count"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(Optional<int32>(shown.totalComponentCount));
     }},
    {"OverallResolution",
     Loc("TerrainEditor.ProxyDetails.OverallResolution", "Overall Resolution (Verts)"),
     [](const TerrainProxyInformation& shown) noexcept {
         return ProxyDetailsShow(shown.overallResolution);
     }}};

// 보이는 동안 source의 글을 따르는 값 칸이다.
Result<SharedPtr<ui::Element>> MakeProxyDetailsLabel(Allocator& allocator,
                                                     const SharedPtr<ui::TextShaper>& shaper,
                                                     float fontSize,
                                                     Delegate<Text()>&& source) noexcept {
    auto label = SharedPtr<TerrainInformationLabel>::TryMake(allocator, allocator);
    auto made = label ? label.Value()->Initialize(shaper, fontSize, Move(source))
                      : Result<void>::Failure(label.Error());
    return made ? Result<SharedPtr<ui::Element>>::Success(label.Value())
                : Result<SharedPtr<ui::Element>>::Failure(made.Error());
}

} // namespace

// --- 등록

Result<void> TerrainProxyDetails::Register(editor::InspectorClassLayouts& layouts) noexcept {
    Unregister();
    auto added = layouts.Register(
        GeneratedType<TerrainProxy>::Id(), ProxyDetailsOwner,
        editor::InspectorClassLayoutCall::CreateRaw(this, &TerrainProxyDetails::Customize));
    if (added) {
        layouts_ = &layouts;
    }

    return added;
}

void TerrainProxyDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(ProxyDetailsOwner);
        layouts_ = nullptr;
    }
}

// --- 배치

Result<void> TerrainProxyDetails::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    if (!layout.Instance().IsEmpty()) {
        return Result<void>::Success();
    }

    auto made = Selection::TryMake(allocator_, WeakFromThis(), layout.Registry());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const Selection selection = made.Value();
    const auto isOurs = selection->Assign(layout.Targets());
    if (!isOurs || !isOurs.Value()) {
        return isOurs ? Result<void>::Success() : Result<void>::Failure(isOurs.Error());
    }

    auto added = selection->HasStreamingLevel() ? Result<void>::Success()
                                                : layout.HideField(ProxyDetailsLoadedField);
    if (added && selection->HasRegions()) {
        added = AddOverrides(layout, selection);
    }

    if (added) {
        added = AddPolyteStatus(layout, selection);
    }

    return added ? AddInformation(layout, selection) : Move(added);
}

Result<void> TerrainProxyDetails::AddOverrides(editor::InspectorLayoutBuilder& layout,
                                               const Selection& selection) noexcept {
    for (const TerrainSharedProperty& property : TerrainSharedProperties()) {
        Result<void> added = Result<void>::Success();
        if (property.kind == TerrainSharedPropertyKind::Inherited) {
            added = layout.SetFieldNote(property.name, Text(ProxyDetailsInheritedText));
        } else {
            // 테이블은 정적이다.
            const TerrainSharedProperty* const shared = &property;
            editor::InspectorFieldToggle toggle;
            toggle.state = Delegate<ui::CheckState()>::CreateLambda(
                [selection, shared]() noexcept { return selection->OverrideState(shared->name); });
            toggle.change =
                Delegate<void(bool)>::CreateLambda([selection, shared](bool isEnabled) noexcept {
                    selection->SetOverridden(shared->name, isEnabled, ProxyDetailsChangeTitle);
                });
            toggle.reset = Delegate<void()>::CreateLambda([selection, shared]() noexcept {
                selection->SetOverridden(shared->name, false, ProxyDetailsResetTitle);
            });
            toggle.toolTip = Text(ProxyDetailsOverrideText);
            added = layout.SetFieldToggle(property.name, Move(toggle));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainProxyDetails::AddInformation(editor::InspectorLayoutBuilder& layout,
                                                 const Selection& selection) noexcept {
    auto added =
        layout.EditCategory(ProxyDetailsCategory, editor::InspectorCategoryPriority::Important,
                            Text(ProxyDetailsCategoryText));
    const SharedPtr<ui::TextShaper> shaper = layout.RowUi().shaper;
    const float fontSize = layout.RowUi().fontSize;
    for (const ProxyDetailsRow& shown : ProxyDetailsRows) {
        if (!added) {
            return added;
        }

        const ProxyDetailsRow* const kind = &shown;
        editor::InspectorCustomRow row;
        row.tag = shown.tag;
        row.name = Text(shown.name);
        row.visible = Delegate<bool()>::CreateLambda(
            [selection]() noexcept { return selection->Information() != nullptr; });
        row.makeValue = editor::InspectorRowFactory::CreateLambda(
            [selection, shaper, fontSize,
             kind](Allocator& allocator) noexcept -> Result<SharedPtr<ui::Element>> {
                return MakeProxyDetailsLabel(
                    allocator, shaper, fontSize,
                    Delegate<Text()>::CreateLambda([selection, kind]() noexcept {
                        const auto* value = selection->Information();
                        return value != nullptr ? kind->show(*value) : Text();
                    }));
            });
        added = layout.AddCustomRow(ProxyDetailsCategory, Move(row));
    }

    return added;
}

Result<void> TerrainProxyDetails::AddPolyteStatus(editor::InspectorLayoutBuilder& layout,
                                                  const Selection& selection) noexcept {
    const SharedPtr<ui::TextShaper> shaper = layout.RowUi().shaper;
    const float fontSize = layout.RowUi().fontSize;
    editor::InspectorCustomRow row;
    row.tag = ProxyDetailsPolyteTag;
    row.name = Text(ProxyDetailsPolyteText);
    row.toolTip = TerrainPolyteStatusToolTip();
    row.visible = Delegate<bool()>::CreateLambda([selection]() noexcept {
        return !TerrainPolyteStatusText(selection->PolyteCounts()).IsEmpty();
    });
    row.makeValue = editor::InspectorRowFactory::CreateLambda(
        [selection, shaper,
         fontSize](Allocator& allocator) noexcept -> Result<SharedPtr<ui::Element>> {
            return MakeProxyDetailsLabel(
                allocator, shaper, fontSize, Delegate<Text()>::CreateLambda([selection]() noexcept {
                    return TerrainPolyteStatusText(selection->PolyteCounts());
                }));
        });
    return layout.AddCustomRow(ProxyDetailsPolyteCategory, Move(row));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
