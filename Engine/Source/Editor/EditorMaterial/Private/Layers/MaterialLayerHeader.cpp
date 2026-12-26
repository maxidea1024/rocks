#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerHeader.h"

#include "../EditorMaterialLog.h"
#include "../MaterialEditorIcons.h"
#include "../MaterialIconButton.h"
#include "MaterialLayerDragOperation.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral DragLayerToolTip =
    Loc("MaterialEditor.Layers.DragToolTip", "Drag to move this layer");
constexpr TextLiteral ToggleLayerToolTip =
    Loc("MaterialEditor.Layers.VisibilityToolTip",
        "Toggle the visibility of this layer. Hold Alt to show only this layer.");
constexpr TextLiteral RemoveLayerToolTip =
    Loc("MaterialEditor.Layers.RemoveToolTip", "Remove this layer and its blend");
constexpr TextLiteral UnlinkLayerText = Loc("MaterialEditor.Layers.Unlink", "Unlink");
constexpr TextLiteral UnlinkLayerToolTip =
    Loc("MaterialEditor.Layers.UnlinkToolTip",
        "Whether or not to unlink this layer/blend combination from the parent.");
constexpr TextLiteral LayerNameToolTip = Loc("MaterialEditor.Layers.NameToolTip", "Layer name");

constexpr Vec2 HandleSize{16.0f, 16.0f};
// UE의 레이어 줄에 있는 썸네일의 크기다.
constexpr Vec2 HeaderThumbnailSize{24.0f, 24.0f};
constexpr float HeaderGap = 4.0f;
constexpr float NameMinWidth = 40.0f;
constexpr float DropLineThickness = 2.0f;

ui::Brush LineBrush() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

ui::StackSlot HeaderSlot() noexcept {
    return {.after = HeaderGap, .alignment = ui::StackAlignment::Center};
}

} // namespace

MaterialLayerHeader::MaterialLayerHeader(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Horizontal), allocator_(allocator),
      name_(allocator) {
}

MaterialLayerHeader::~MaterialLayerHeader() noexcept = default;

Result<SharedPtr<MaterialLayerHeader>>
MaterialLayerHeader::Make(Allocator& allocator, const InspectorRowUi& ui,
                          MaterialLayerHeaderArgs&& args) noexcept {
    using HeaderResult = Result<SharedPtr<MaterialLayerHeader>>;
    if (!ui.shaper) {
        return HeaderResult::Failure(ErrorCode::InvalidArgument);
    }

    auto header = SharedPtr<MaterialLayerHeader>::TryMake(allocator, allocator);
    if (!header) {
        return header;
    }

    MaterialLayerHeader& made = *header.Value();
    made.shaper_ = ui.shaper;
    Result<void> built = made.name_.TryAssign(args.name);
    made.args_ = Move(args);
    // 부른 쪽의 글은 줄보다 먼저 사라질 수 있다.
    made.args_.name = made.name_.View();
    if (built) {
        built = made.Build(ui);
    }

    return built ? Move(header) : HeaderResult::Failure(built.Error());
}

Result<void> MaterialLayerHeader::Build(const InspectorRowUi& ui) noexcept {
    Result<void> built = Result<void>::Success();
    if (!args_.isBackground) {
        built = AddHandle();
        if (built) {
            auto eye = MakeMaterialIconButton(
                allocator_, shaper_,
                args_.isVisible ? MaterialLayerVisibleIcon : MaterialLayerHiddenIcon,
                Text(ToggleLayerToolTip), Delegate<void()>::CreateLambda([this]() noexcept {
                    const ui::Application* app = ui::Application::Find(*this);
                    args_.toggleVisible.ExecuteIfBound(app != nullptr &&
                                                       app->IsAltDown(eye_->ActivatingUser()));
                }));
            built =
                eye ? TryAddSlot(eye.Value(), HeaderSlot()) : Result<void>::Failure(eye.Error());
            if (built) {
                eye_ = Move(eye.Value());
                eye_->SetEnabled(!args_.isReadOnly);
            }
        }
    }

    if (built) {
        built = AddThumbnail(ui, args_.layer);
    }

    if (built && !args_.isBackground) {
        built = AddThumbnail(ui, args_.blend);
    }

    if (built) {
        built = AddName(ui);
    }

    if (built && !args_.isBackground) {
        built = AddButtons(ui);
    }

    return built;
}

Result<void> MaterialLayerHeader::AddHandle() noexcept {
    auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    handle_ = Move(handle.Value());
    handle_->SetDesiredSize(HandleSize);
    handle_->SetEnabled(!args_.isReadOnly);
    handle_->SetCursorOverride(input::MouseCursor::Move);
    Result<void> made = handle_->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::DragHandle, HandleSize, ui::ThemeSlot::Foreground));
    if (made) {
        made = ui::SetTextToolTip(*handle_, allocator_, shaper_, Text(DragLayerToolTip));
    }

    if (made) {
        made = TryAddSlot(handle_, HeaderSlot());
    }

    return made;
}

Result<void> MaterialLayerHeader::AddThumbnail(const InspectorRowUi& ui,
                                               AssetId function) noexcept {
    const InspectorAssetContext& context = ui.assets;
    if (context.thumbnails == nullptr) {
        return Result<void>::Success();
    }

    auto picture = SharedPtr<AssetThumbnail>::TryMake(allocator_, allocator_, context.thumbnails);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!picture || !frame) {
        return Result<void>::Failure(!picture ? picture.Error() : frame.Error());
    }

    AssetThumbnailContent content{.asset = function};
    if (!function.IsNull() && context.assets != nullptr && context.assets->IsOpen() &&
        context.kinds != nullptr) {
        const auto entry = context.assets->Service().Index().FindById(function);
        const AssetKindDesc* kind = entry ? context.kinds->Find(entry.Value()->type) : nullptr;
        if (kind != nullptr && !kind->icon.IsNull()) {
            content.icon = ui::StyleBrush::Svg(kind->icon, HeaderThumbnailSize, kind->tint);
            content.tint = kind->tint;
        }
    }

    if (auto shown = picture.Value()->Show(content); !shown) {
        // 종류 그림은 보인다.
        Log::Warning(LogEditorMaterial, "The thumbnail of a layer function is missing ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    frame.Value()->SetDesiredSize(HeaderThumbnailSize);
    Result<void> made =
        frame.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
    if (made) {
        made = frame.Value()->TryAddChild(SharedPtr<ui::Element>(picture.Value()));
    }

    if (made) {
        made = TryAddSlot(frame.Value(), HeaderSlot());
    }

    return made;
}

Result<void> MaterialLayerHeader::AddName(const InspectorRowUi& ui) noexcept {
    const ui::StackSlot slot{.rule = ui::StackSizeRule::Fill,
                             .minSize = NameMinWidth,
                             .after = HeaderGap,
                             .alignment = ui::StackAlignment::Center};
    if (args_.isBackground) {
        auto label =
            ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(name_.View()), ui.fontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        if (auto cut = ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui.fontSize); !cut) {
            return cut;
        }

        return TryAddSlot(label.Value(), slot);
    }

    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, ui.platform,
                                                       false);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    nameBox_ = Move(box.Value());
    if (auto made = nameBox_->Initialize(name_.View(), ui.fontSize); !made) {
        return made;
    }

    nameBox_->Editor().SetReadOnly(args_.isReadOnly);
    nameBox_->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [this](StringView text, ui::TextCommitReason reason) noexcept {
                // Esc는 쓰지 않는다. 비우거나 그대로 두거나 쓰지 못하면 앞 이름을 다시 보인다.
                if (reason == ui::TextCommitReason::Cleared || text == name_.View()) {
                    return;
                }

                const StringView name = text.TrimAscii();
                if (name.IsEmpty() || name == name_.View() || !args_.rename.IsBound() ||
                    !args_.rename.Execute(name)) {
                    if (auto shown = nameBox_->Editor().SetText(name_.View()); !shown) {
                        Log::Warning(LogEditorMaterial,
                                     "The name of a layer could not be shown again ({Error})",
                                     ErrorCodeName(shown.Error()));
                    }
                }
            }));
    if (auto named =
            nameBox_->SetAccessibility(Text(LayerNameToolTip), {}, ui::AccessibleBehavior::Custom,
                                       ui::AccessibleBehavior::Auto, false);
        !named) {
        return named;
    }

    return TryAddSlot(nameBox_, slot);
}

Result<void> MaterialLayerHeader::AddButtons(const InspectorRowUi& ui) noexcept {
    if (args_.isLinked) {
        auto unlink = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
        if (!unlink) {
            return Result<void>::Failure(unlink.Error());
        }

        Result<void> made =
            unlink.Value()->Initialize({.text = Text(UnlinkLayerText),
                                        .onClicked = Delegate<void()>::CreateLambda(
                                            [this]() noexcept { args_.unlink.ExecuteIfBound(); }),
                                        .fontSize = ui.fontSize});
        if (made) {
            made =
                ui::SetTextToolTip(*unlink.Value(), allocator_, shaper_, Text(UnlinkLayerToolTip));
        }

        if (made) {
            made = TryAddSlot(unlink.Value(), HeaderSlot());
        }

        if (!made) {
            return made;
        }

        unlink.Value()->SetEnabled(!args_.isReadOnly);
    }

    auto remove = MakeMaterialIconButton(
        allocator_, shaper_, ui::icons::Delete, Text(RemoveLayerToolTip),
        Delegate<void()>::CreateLambda([this]() noexcept { args_.remove.ExecuteIfBound(); }));
    if (!remove) {
        return Result<void>::Failure(remove.Error());
    }

    remove_ = Move(remove.Value());
    remove_->SetEnabled(!args_.isReadOnly);
    return TryAddSlot(remove_, HeaderSlot());
}

ui::PointerReply MaterialLayerHeader::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left &&
        handle_ && !args_.isReadOnly && handle_->GetGeometry().Contains(event.position)) {
        return {.handled = true, .detectDrag = true};
    }

    return StackPanel::OnPointerEvent(event);
}

ui::PointerReply MaterialLayerHeader::OnDragDetected(const ui::PointerEvent&) noexcept {
    auto drag = SharedPtr<MaterialLayerDragOperation>::TryMake(allocator_, shaper_, args_.stack,
                                                               args_.layerId);
    if (!drag) {
        Log::Warning(LogEditorMaterial, "The layer could not be dragged ({Error})",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(Text::FromValue(name_.View()));
    return {.handled = true, .beginDrag = drag.Value()};
}

MaterialLayerHeader::DropSide
MaterialLayerHeader::SideAt(const ui::DragEvent& event) const noexcept {
    const auto* drag = ui::DragOperationCast<MaterialLayerDragOperation>(event.operation.Get());
    ui::AffineTransform2D inverse;
    if (drag == nullptr || drag->Stack() != args_.stack || drag->Layer() == args_.layerId ||
        args_.isReadOnly || !GetGeometry().render.TryInverse(inverse)) {
        return DropSide::None;
    }

    // 배경의 아래에는 자리가 없다.
    const bool isLower = inverse.Apply(event.pointer.position).y >= GetGeometry().size.y * 0.5f;
    return isLower && !args_.isBackground ? DropSide::Below : DropSide::Above;
}

void MaterialLayerHeader::SetSide(DropSide side) noexcept {
    if (side_ != side) {
        side_ = side;
        InvalidatePaint();
    }
}

ui::DragOverReply MaterialLayerHeader::OnDragOver(const ui::DragEvent& event) noexcept {
    SetSide(SideAt(event));
    auto* drag = ui::DragOperationCast<MaterialLayerDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply reply =
        side_ == DropSide::None ? ui::DragOverReply::Unhandled : ui::DragOverReply::Accept;
    drag->SetVerdict(reply);
    return reply;
}

void MaterialLayerHeader::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetSide(DropSide::None);
    if (auto* drag = ui::DragOperationCast<MaterialLayerDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool MaterialLayerHeader::OnDrop(const ui::DragEvent& event) noexcept {
    const DropSide side = SideAt(event);
    SetSide(DropSide::None);
    const auto* drag = ui::DragOperationCast<MaterialLayerDragOperation>(event.operation.Get());
    if (side == DropSide::None || drag == nullptr) {
        return false;
    }

    args_.drop.ExecuteIfBound(drag->Layer(), side == DropSide::Above);
    return true;
}

Result<void> MaterialLayerHeader::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    if (side_ == DropSide::None) {
        return StackPanel::OnPaintOverlay(list, layer);
    }

    const ui::Geometry& geometry = GetGeometry();
    const float y = side_ == DropSide::Above ? 0.0f : geometry.size.y - DropLineThickness;
    return list.TryAddBrush(
        geometry.MakeChild({geometry.size.x, DropLineThickness}, {1, 0, 0, 1, 0, y}, {}, {}),
        LineBrush(), list.Theme().Get(ui::ThemeSlot::Primary), layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
