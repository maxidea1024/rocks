#include "../InspectorLog.h"
#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// 플랫폼별 값(PerPlatformFloat·Int32·Bool) 행의 값 칸이다(Docs/Design/RocksStrata 29장 ST6d 세부 10
// ST6d8 — UE SPerPlatformPropertiesWidget·FPerPlatformPropertyCustomNodeBuilder).
namespace rocks::editor {

namespace {

// UE와 같은 문구다(Rocks에는 플랫폼 그룹이 없어 "or platform group"을 뺐다).
constexpr TextLiteral DefaultValueToolTip =
    Loc("Inspector.Platform.DefaultToolTip",
        "This property can have per-platform overrides.\nThis is the default value used when no "
        "override has been set for a platform.");
constexpr TextLiteral AddOverrideToolTip =
    Loc("Inspector.Platform.AddToolTip", "Add an override for a specific platform");
constexpr TextLiteral PlatformsHeading = Loc("Inspector.Platform.Heading", "Platforms");
constexpr TextLiteral AddEntryToolTip =
    Loc("Inspector.Platform.AddEntryToolTip", "Add Override specifically for {Platform}");
constexpr TextLiteral OverrideToolTip =
    Loc("Inspector.Platform.OverrideToolTip", "Override for {Platform}");
constexpr TextLiteral RemoveOverrideToolTip =
    Loc("Inspector.Platform.RemoveToolTip", "Remove Override for {Platform}");

// 더하기 메뉴 생성기의 상태다. anchor는 이 상태를 쥔 생성기의 주인이라 생성기가 도는 동안 산다.
struct AddMenu {
    Allocator* allocator = nullptr;
    SharedPtr<ui::TextShaper> shaper;
    FieldHandle handle;
    ui::MenuAnchor* anchor = nullptr;
};

// 펼친 메뉴 하나의 이름이다(항목들이 함께 쥔다).
struct AddMenuNames {
    explicit AddMenuNames(Allocator& allocator, const FieldHandle& row) noexcept
        : handle(row), names(allocator) {
    }

    FieldHandle handle;
    Array<String> names;
};

void SubmitAddPlatform(const AddMenuNames& menu, usize index) noexcept {
    if (auto added = menu.handle.AddPlatform(menu.names[index].View()); !added) {
        WarnHandleError(menu.handle, "add a platform override to", added.Error());
    }
}

void SubmitRemovePlatform(const FieldHandle& handle) noexcept {
    if (auto removed = handle.RemovePlatform(); !removed) {
        WarnHandleError(handle, "remove the platform override of", removed.Error());
    }
}

// 펼칠 때마다 목록을 다시 읽어 메뉴를 만든다(읽지 못하면 빈 메뉴와 Warning).
Result<SharedPtr<ui::Element>> MakeAddMenu(const AddMenu& state) noexcept {
    auto shared =
        SharedPtr<AddMenuNames>::TryMake(*state.allocator, *state.allocator, state.handle);
    auto context =
        ui::MenuContext::ForElement(*state.allocator, *state.anchor, state.shaper, *state.anchor);
    if (!shared || !context) {
        return Result<SharedPtr<ui::Element>>::Failure(!shared ? shared.Error() : context.Error());
    }

    const SharedPtr<AddMenuNames> names = shared.Value();
    if (auto listed = state.handle.PlatformChoices(names->names); !listed) {
        WarnHandleError(state.handle, "list the platforms of", listed.Error());
        names->names.Clear();
    }

    ui::MenuBuilder menu(context.Value(), state.anchor);
    menu.BeginSection(Text(PlatformsHeading));
    for (usize index = 0; index < names->names.Size(); ++index) {
        const StringView platform = names->names[index].View();
        menu.AddEntry(Text::FromValue(platform),
                      {.execute = Delegate<void()>::CreateLambda(
                           [names, index]() noexcept { SubmitAddPlatform(*names, index); }),
                       .toolTip = Text::Format(Text(AddEntryToolTip),
                                               {{"Platform", Text::FromValue(platform)}})});
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

// 더하기 콤보 단추다(UE SimpleComboButton — 아래 화살표 없음).
Result<SharedPtr<ui::MenuAnchor>> MakeAddButton(const InspectorValueArgs& args) noexcept {
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(args.allocator, args.allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(args.allocator, args.allocator);
    if (!anchor || !image) {
        return Result<SharedPtr<ui::MenuAnchor>>::Failure(!anchor ? anchor.Error() : image.Error());
    }

    auto made =
        SharedPtr<AddMenu>::TryMake(args.allocator, AddMenu{.allocator = &args.allocator,
                                                            .shaper = args.ui.shaper,
                                                            .handle = args.handle,
                                                            .anchor = anchor.Value().Get()});
    if (!made) {
        return Result<SharedPtr<ui::MenuAnchor>>::Failure(made.Error());
    }

    const SharedPtr<AddMenu> state = made.Value();
    image.Value()->SetDesiredSize(InspectorValueIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(ui::StyleBrush::Svg(
        ui::icons::PlusCircle, InspectorValueIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built =
            anchor.Value()->Construct({.content = image.Value(),
                                       .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                           [state]() noexcept { return MakeAddMenu(*state); })});
    }

    if (built) {
        built = anchor.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*anchor.Value(), args.allocator, args.ui.shaper,
                                   Text(AddOverrideToolTip));
    }

    if (!built) {
        return Result<SharedPtr<ui::MenuAnchor>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::MenuAnchor>>::Success(anchor.Value());
}

// 단추 줄에 값 칸 툴팁을 단다.
Result<InspectorValueCell> WithToolTip(const InspectorValueArgs& args,
                                       Result<InspectorValueCell>&& row,
                                       const Text& toolTip) noexcept {
    if (!row) {
        return Move(row);
    }

    if (auto set =
            ui::SetTextToolTip(*row.Value().element, args.allocator, args.ui.shaper, toolTip);
        !set) {
        return Result<InspectorValueCell>::Failure(set.Error());
    }

    return Move(row);
}

} // namespace

Result<InspectorValueCell> MakePlatformHeaderValue(const InspectorValueArgs& args,
                                                   InspectorValueFactory inner) noexcept {
    auto inside = inner(args);
    if (!inside) {
        return inside;
    }

    auto add = MakeAddButton(args);
    if (!add) {
        return Result<InspectorValueCell>::Failure(add.Error());
    }

    constexpr InspectorButtonEnabled CanAdd = [](const FieldHandle& handle) noexcept {
        return handle.CanAddPlatform();
    };
    return WithToolTip(
        args,
        MakeButtonRow(args, Move(inside.Value()), add.Value(), ui::StackAlignment::Center, CanAdd),
        Text(DefaultValueToolTip));
}

Result<InspectorValueCell> MakePlatformOverrideValue(const InspectorValueArgs& args,
                                                     InspectorValueFactory inner, bool partial,
                                                     StringView platform) noexcept {
    auto inside = inner(args);
    if (!inside) {
        return inside;
    }

    // 일부 대상에만 있으면 쓸 값이 없다. 값이 모든 대상에 생기면 행을 다시 지으므로 켜는 일은 없다.
    if (partial) {
        inside.Value().element->SetEnabled(false);
    }

    const FieldHandle handle = args.handle;
    const Text toolTip =
        Text::Format(Text(OverrideToolTip), {{"Platform", Text::FromValue(platform)}});
    const Text removeToolTip =
        Text::Format(Text(RemoveOverrideToolTip), {{"Platform", Text::FromValue(platform)}});
    if (!toolTip.IsValid() || !removeToolTip.IsValid()) {
        return Result<InspectorValueCell>::Failure(ErrorCode::OutOfMemory);
    }

    auto remove = MakeValueIconButton(
        args, ui::icons::Delete, removeToolTip,
        Delegate<void()>::CreateLambda([handle]() noexcept { SubmitRemovePlatform(handle); }));
    if (!remove) {
        return Result<InspectorValueCell>::Failure(remove.Error());
    }

    constexpr InspectorButtonEnabled CanRemove = [](const FieldHandle& row) noexcept {
        return row.CanRemovePlatform();
    };
    return WithToolTip(args,
                       MakeButtonRow(args, Move(inside.Value()), remove.Value(),
                                     ui::StackAlignment::Center, CanRemove),
                       toolTip);
}

} // namespace rocks::editor
