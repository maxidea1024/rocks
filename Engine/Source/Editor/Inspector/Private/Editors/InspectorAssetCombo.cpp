#include "InspectorAssetCombo.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/ColorRef.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 에셋 칸 메뉴 콤보다(Docs/Design/RocksStrata 33.13절 5 — UE SPropertyMenuAssetPicker::Construct의
// 메뉴 묶음·문구).
namespace rocks::editor {

namespace {

constexpr TextLiteral AssetComboCurrentHeading =
    Loc("Inspector.Asset.CurrentAsset", "Current Asset");
constexpr TextLiteral AssetComboEditText = Loc("Inspector.Asset.Edit", "Edit");
constexpr TextLiteral AssetComboEditToolTip = Loc("Inspector.Asset.EditToolTip", "Edit this asset");
constexpr TextLiteral AssetComboCopyToolTip =
    Loc("Inspector.Asset.CopyToolTip", "Copies the asset to the clipboard");
constexpr TextLiteral AssetComboPasteToolTip =
    Loc("Inspector.Asset.PasteToolTip", "Pastes an asset from the clipboard to this field");
constexpr TextLiteral AssetComboClearText = Loc("Inspector.Asset.Clear", "Clear");
constexpr TextLiteral AssetComboClearToolTip =
    Loc("Inspector.Asset.ClearToolTip", "Clears the asset set on this field");
constexpr TextLiteral AssetComboBrowseHeading = Loc("Inspector.Asset.Browse", "Browse");

// UE 아이콘(Icons.Edit·GenericCommands.Copy·Paste·Delete)이다.
constexpr ui::VectorImageKey AssetComboEditIcon = ui::VectorImageKey::FromPath("Common/Edit");
constexpr ui::VectorImageKey AssetComboPasteIcon = ui::VectorImageKey::FromPath("Common/Paste");

} // namespace

InspectorAssetCombo::InspectorAssetCombo(Allocator& allocator, SharedPtr<InspectorAssetMenu> menu,
                                         SharedPtr<ui::TextShaper> shaper, float fontSize) noexcept
    : ComboButton(allocator), allocator_(allocator), menu_(Move(menu)), shaper_(Move(shaper)),
      fontSize_(fontSize) {
}

InspectorAssetCombo::~InspectorAssetCombo() noexcept {
    // 열린 메뉴(선택기)가 이 콤보보다 오래 남지 않게 끊는다.
    DisconnectMenu();
}

Result<void> InspectorAssetCombo::Initialize() noexcept {
    if (!menu_ || !shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, menu_->Label(), fontSize_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    // 칸보다 긴 이름은 가운데를 줄인다(UE bEnableMiddleEllipsis). 화살표와 옆 단추를 덮지 않는다.
    label_ = label.Value();
    if (auto ready =
            ui::EnableEllipsis(*label_, allocator_, shaper_, fontSize_, ui::TextOverflow::Middle);
        !ready) {
        return ready;
    }

    // 전체 이름 대신 콤보 전체의 경로 툴팁이 뜬다. 여는 순간의 값을 읽는다.
    if (auto cleared = label_->SetFullTextToolTip(false); !cleared) {
        return cleared;
    }

    if (auto tipped = SetToolTipFactory(ToolTipFactory::CreateLambda([this]() noexcept {
            return ui::MakeTextToolTip(*this, allocator_, shaper_, menu_->ToolTip());
        }));
        !tipped) {
        return tipped;
    }

    SyncColor();
    return Construct({.content = label_,
                      .makeMenu = MenuFactory::CreateRaw(this, &InspectorAssetCombo::MakeMenu),
                      // Browse 선택기의 검색 칸으로 초점을 옮긴다(UE bFocusSearchBoxWhenOpened).
                      .focusMenuOnOpen = true});
}

Result<void> InspectorAssetCombo::Refresh() noexcept {
    if (!label_ || !menu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SyncColor();
    return ui::BindPlainLabel(*label_, shaper_, menu_->Label(), fontSize_);
}

void InspectorAssetCombo::SyncColor() noexcept {
    label_->SetColor(ui::ColorRef{menu_->ShowsFallback() ? ui::ColorSource::SubduedForeground
                                                         : ui::ColorSource::Foreground});
}

Result<SharedPtr<ui::Element>> InspectorAssetCombo::MakeMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *this);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    const SharedPtr<InspectorAssetMenu> state = menu_;
    ui::MenuBuilder menu(context.Value(), this);
    menu.BeginSection(AssetComboCurrentHeading);
    // Edit는 값이 있을 때만 있다(UE CurrentObject.IsValid()).
    if (state->HasValue()) {
        menu.AddEntry(
            AssetComboEditText,
            {.execute = Delegate<void()>::CreateLambda([state]() noexcept { state->Edit(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([state]() noexcept { return state->CanEdit(); }),
             .icon = AssetComboEditIcon,
             .toolTip = Text(AssetComboEditToolTip)});
    }

    menu.AddEntry(ui::CommonText::Copy,
                  {.execute = Delegate<void()>::CreateLambda([state]() noexcept { state->Copy(); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [state]() noexcept { return state->CanCopy(); }),
                   .icon = ui::icons::Copy,
                   .toolTip = Text(AssetComboCopyToolTip)});
    menu.AddEntry(
        ui::CommonText::Paste,
        {.execute = Delegate<void()>::CreateLambda([state]() noexcept { state->Paste(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([state]() noexcept { return state->CanPaste(); }),
         .icon = AssetComboPasteIcon,
         .toolTip = Text(AssetComboPasteToolTip)});
    if (state->IsClearable()) {
        menu.AddEntry(
            AssetComboClearText,
            {.execute = Delegate<void()>::CreateLambda([state]() noexcept { state->Clear(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([state]() noexcept { return state->CanClear(); }),
             .icon = ui::icons::Delete,
             .toolTip = Text(AssetComboClearToolTip)});
    }

    menu.BeginSection(AssetComboBrowseHeading);
    // 고르면 메뉴를 닫는다(문맥은 메뉴가 쥔다 — 선택기는 약하게).
    const WeakPtr<ui::MenuContext> weak(context.Value());
    auto browser = InspectorAssetMenu::MakeBrowser(
        state, Delegate<void()>::CreateLambda([weak]() noexcept {
            if (const SharedPtr<ui::MenuContext> open = weak.Lock()) {
                open->CloseAll();
            }
        }));
    if (browser) {
        menu.AddWidget(Text(), browser.Value());
    } else if (!browseWarned_) {
        // 선택기 공장이 없으면(Asset Browser 모듈 없음) Browse 묶음이 빈다.
        browseWarned_ = true;
        Log::Warning(LogInspector, "The asset field menu has no asset picker ({Error})",
                     ErrorCodeName(browser.Error()));
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

} // namespace rocks::editor
