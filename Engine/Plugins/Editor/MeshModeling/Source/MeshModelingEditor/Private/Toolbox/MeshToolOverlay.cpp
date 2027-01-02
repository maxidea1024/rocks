#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshToolOverlay.h"

#include "../MeshModelingEditorLog.h"
#include "../SkeletalMeshModeling.h"
#include "MeshToolButton.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral NoNameText = Invariant(" ");
constexpr TextLiteral ApplyNowText = Loc("MeshTools.Overlay.Apply", "Apply to Asset");
constexpr TextLiteral ApplyNowToolTip =
    Loc("MeshTools.Overlay.Apply.ToolTip",
        "Accept the current tool change and apply all pending changes to the skeletal mesh asset");
constexpr TextLiteral ExitText = Loc("MeshTools.Overlay.Exit", "Exit Tool");
constexpr TextLiteral ExitToolTip =
    Loc("MeshTools.Overlay.Exit.ToolTip",
        "Accept changes and exit the tool without applying to the asset");
constexpr TextLiteral MoreToolTip =
    Loc("MeshTools.Overlay.More.ToolTip", "Choose how the tool ends");
constexpr TextLiteral LaterText = Loc("MeshTools.Overlay.Later", "Apply Later");
constexpr TextLiteral LaterToolTip =
    Loc("MeshTools.Overlay.Later.ToolTip",
        "Exit the tool without applying changes to the asset. Changes can be applied later.");
constexpr TextLiteral ApplyAllText =
    Loc("MeshTools.Overlay.ApplyAll",
        "Apply {Count, plural, one {# Change} other {# Changes}} to Asset");
constexpr TextLiteral ApplyAllToolTip =
    Loc("MeshTools.Overlay.ApplyAll.ToolTip",
        "Apply the current tool change and all pending changes to the skeletal mesh asset.");
constexpr TextLiteral CancelText = Loc("MeshTools.Overlay.Cancel", "Cancel");
constexpr TextLiteral CancelToolTip =
    Loc("MeshTools.Overlay.Cancel.ToolTip", "Cancel the active Tool [Esc]");

// UE MakeToolAcceptCancelWidget과 EditorViewport.OverlayBrush의 값이다.
constexpr float PanelBottom = 15.0f;
constexpr float PanelRadius = 8.0f;
constexpr float PanelOpacity = 0.75f;
constexpr Vec4 PanelPadding{8.0f, 8.0f, 8.0f, 8.0f};
constexpr float NameGap = 8.0f;
constexpr float CancelGap = 4.0f;
// 끄는 값의 글은 밝은 장면에서도 읽히게 그림자를 둔다(UE FCanvasTextItem::EnableShadow).
constexpr Vec2 PointerShadowOffset{1.0f, 1.0f};
constexpr LinearColor PointerShadowColor{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec2 ToolIconSize{20.0f, 20.0f};
constexpr Vec2 ArrowSize{10.0f, 10.0f};
constexpr Vec4 ArrowPadding{4.0f, 2.0f, 4.0f, 2.0f};

} // namespace

MeshToolOverlay::MeshToolOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 SharedPtr<SkeletalMeshModelingLink> link) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), link_(Move(link)),
      refresh_(*this, Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); })) {
}

MeshToolOverlay::~MeshToolOverlay() noexcept {
    Release();
}

Result<void> MeshToolOverlay::Initialize(ModuleLease lease) noexcept {
    if (panel_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    lease_ = Move(lease);
    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto name = ui::MakePlainLabel(allocator_, shaper_, Text(NoNameText), ui::NormalFontSize);
    if (!panel || !icon || !row || !name) {
        return Result<void>::Failure(!name ? name.Error() : ErrorCode::OutOfMemory);
    }

    icon_ = Move(icon.Value());
    icon_->SetDesiredSize(ToolIconSize);
    name_ = Move(name.Value());
    LinearColor fill = ui::DefaultThemeColors().Get(ui::ThemeSlot::Input);
    fill.a = PanelOpacity;
    auto built = panel.Value()->SetStyleBrush(ui::StyleBrush::RoundedBox(
        fill, PanelRadius, ui::DefaultThemeColors().Get(ui::ThemeSlot::Dropdown), 1.0f));
    if (built) {
        built = panel.Value()->SetPadding(PanelPadding);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            icon_, {.after = NameGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            name_, {.after = NameGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = BuildButtons(*row.Value());
    }

    if (built) {
        built = panel.Value()->TryAddChild(row.Value());
    }

    if (built) {
        built = TryAddChild(panel.Value());
    }

    auto pointerText =
        ui::MakePlainLabel(allocator_, shaper_, Text(NoNameText), ui::NormalFontSize);
    if (built) {
        built = pointerText ? pointerText.Value()->SetParagraphStyle({}, PointerShadowOffset,
                                                                     PointerShadowColor)
                            : Result<void>::Failure(pointerText.Error());
    }

    if (built) {
        pointerText.Value()->SetVisibility(ui::Visibility::Collapsed);
        built = TryAddChild(pointerText.Value());
    }

    if (!built) {
        return built;
    }

    pointerText_ = Move(pointerText.Value());
    panel_ = Move(panel.Value());
    panel_->SetVisibility(ui::Visibility::Collapsed);
    SetVisibility(ui::Visibility::SelfHitTestInvisible);
    return Result<void>::Success();
}

Result<void> MeshToolOverlay::BuildButtons(ui::HorizontalStack& row) noexcept {
    const auto accept = [this](bool applies) noexcept {
        return Delegate<void()>::CreateLambda([link = link_, applies]() noexcept {
            if (link->modeling != nullptr) {
                link->modeling->AcceptTool(applies);
            }
        });
    };
    auto apply = MakeMeshToolButton(allocator_, shaper_, MeshToolButtonLook::ApplySplit,
                                    Text(ApplyNowText), Text(ApplyNowToolTip), accept(true));
    auto exit = MakeMeshToolButton(allocator_, shaper_, MeshToolButtonLook::ExitSplit,
                                   Text(ExitText), Text(ExitToolTip), accept(false));
    auto cancel = MakeMeshToolButton(allocator_, shaper_, MeshToolButtonLook::Plain,
                                     Text(CancelText), Text(CancelToolTip),
                                     Delegate<void()>::CreateLambda([link = link_]() noexcept {
                                         if (link->modeling != nullptr) {
                                             link->modeling->CancelTool();
                                         }
                                     }));
    if (!apply || !exit || !cancel) {
        return Result<void>::Failure(!apply  ? apply.Error()
                                     : !exit ? exit.Error()
                                             : cancel.Error());
    }

    apply_ = Move(apply.Value());
    exit_ = Move(exit.Value());
    cancel_ = Move(cancel.Value());
    auto built = BuildMore();
    if (built) {
        built = row.TryAddSlot(apply_, {});
    }

    if (built) {
        built = row.TryAddSlot(exit_, {});
    }

    if (built) {
        built = row.TryAddSlot(more_, {});
    }

    return built ? row.TryAddSlot(cancel_, {.before = CancelGap}) : Move(built);
}

Result<void> MeshToolOverlay::BuildMore() noexcept {
    auto arrow = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto more = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!arrow || !more) {
        return Result<void>::Failure(!arrow ? arrow.Error() : more.Error());
    }

    arrow.Value()->SetDesiredSize(ArrowSize);
    arrow.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = arrow.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::ChevronDown, ArrowSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = more.Value()->Construct({.content = arrow.Value()});
    }

    if (built) {
        built = more.Value()->SetStyle(MeshToolButtonStyle(MeshToolButtonLook::MoreSplit));
    }

    if (built) {
        built = more.Value()->SetContentPadding(ArrowPadding);
    }

    if (built) {
        built =
            more.Value()->SetAccessibility(Text(MoreToolTip), {}, ui::AccessibleBehavior::Custom,
                                           ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(*more.Value(), allocator_, shaper_, Text(MoreToolTip));
    }

    if (built) {
        more.Value()->SetMenuFactory(
            ui::MenuAnchor::MenuFactory::CreateRaw(this, &MeshToolOverlay::MakeMoreMenu));
        more.Value()->SetPlacement(ui::MenuPlacement::BelowRight);
        more_ = Move(more.Value());
    }

    return built;
}

Result<SharedPtr<ui::Element>> MeshToolOverlay::MakeMoreMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (link_->modeling == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *more_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    // 단추에 보이지 않는 쪽을 고른다. 고르면 바로 도구가 끝나고 다음부터 그쪽이 단추가 된다.
    const SkeletalMeshEditing& editing = link_->modeling->Editing();
    const bool applies = !editing.Session().AppliesOnAccept();
    const uint32 count = editing.UnappliedCount() + (editing.Session().HasAccept() ? 1u : 0u);
    ui::MenuBuilder menu(context.Value(), more_.Get());
    menu.AddEntry(applies ? Text::Format(ApplyAllText, {{"Count", count}}) : Text(LaterText),
                  {.execute = Delegate<void()>::CreateLambda([link = link_, applies]() noexcept {
                       if (link->modeling != nullptr) {
                           link->modeling->AcceptTool(applies);
                       }
                   }),
                   .toolTip = Text(applies ? ApplyAllToolTip : LaterToolTip)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(Move(panel.Value())))
                 : Made::Failure(panel.Error());
}

void MeshToolOverlay::Release() noexcept {
    refresh_.Stop();
    if (more_) {
        more_->DisconnectMenu();
    }

    DropTool();
    SetEnabled(false);
}

void MeshToolOverlay::DropTool() noexcept {
    if (panel_) {
        panel_->SetVisibility(ui::Visibility::Collapsed);
        pointerText_->SetVisibility(ui::Visibility::Collapsed);
        (void)icon_->SetStyleBrush(ui::StyleBrush::None());
        (void)ui::BindPlainLabel(*name_, shaper_, Text(NoNameText), ui::NormalFontSize);
    }
}

bool MeshToolOverlay::IsShown() const noexcept {
    return panel_ && panel_->GetVisibility() != ui::Visibility::Collapsed;
}

void MeshToolOverlay::Refresh() noexcept {
    if (link_->modeling == nullptr) {
        return;
    }

    auto shown = ShowTool();
    if (shown) {
        shown = ShowPointerText();
    }

    if (!shown) {
        Log::Warning(LogMeshModelingEditor, "The mesh tool buttons could not be updated ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> MeshToolOverlay::ShowTool() noexcept {
    const MeshToolSession& session = link_->modeling->Editing().Session();
    if (!session.IsActive()) {
        panel_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    const MeshToolRegistry& registry = session.Registry();
    for (usize index = 0; index < registry.Count(); ++index) {
        const MeshToolItem tool = registry.At(index);
        if (tool.id != session.ActiveId()) {
            continue;
        }

        auto built = ui::BindPlainLabel(*name_, shaper_, *tool.displayName, ui::NormalFontSize);
        if (built) {
            built = icon_->SetStyleBrush(
                ui::StyleBrush::Svg(tool.icon, ToolIconSize, ui::ThemeSlot::Foreground));
        }

        if (!built) {
            return built;
        }
    }

    const auto show = [](ui::Element& element, bool shown) noexcept {
        element.SetVisibility(shown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    };
    const bool canEnd = session.AcceptsInput() && (!session.HasAccept() || session.CanAccept());
    show(*apply_, session.AppliesOnAccept());
    show(*exit_, !session.AppliesOnAccept());
    show(*cancel_, session.HasAccept());
    apply_->SetEnabled(canEnd);
    exit_->SetEnabled(canEnd);
    more_->SetEnabled(canEnd);
    cancel_->SetEnabled(session.AcceptsInput());
    show(*panel_, true);
    return Result<void>::Success();
}

Result<void> MeshToolOverlay::ShowPointerText() noexcept {
    const Text& text = link_->modeling->Editing().PointerText();
    if (text.IsEmpty()) {
        pointerText_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    pointerText_->SetVisibility(ui::Visibility::HitTestInvisible);
    InvalidateArrangement();
    return ui::BindPlainLabel(*pointerText_, shaper_, text, ui::NormalFontSize);
}

Vec2 MeshToolOverlay::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return {};
}

Result<void> MeshToolOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    refresh_.OnArranged();
    if (pointerText_ && pointerText_->GetVisibility() != ui::Visibility::Collapsed &&
        link_->modeling != nullptr) {
        const Vec2 at(link_->modeling->Editing().PointerTextPlace());
        auto placed = pointerText_->ArrangeInSlot(GetGeometry().MakeChild(
            pointerText_->SlotDesiredSize(), {1, 0, 0, 1, at.x, at.y}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    if (!IsShown()) {
        return Result<void>::Success();
    }

    const Vec2 wanted = panel_->SlotDesiredSize();
    const Vec2 size{math::Min(wanted.x, geometry.size.x), math::Min(wanted.y, geometry.size.y)};
    const Vec2 place{(geometry.size.x - size.x) * 0.5f,
                     math::Max(0.0f, geometry.size.y - size.y - PanelBottom)};
    return panel_->ArrangeInSlot(
        GetGeometry().MakeChild(size, {1, 0, 0, 1, place.x, place.y}, {}, {}));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
