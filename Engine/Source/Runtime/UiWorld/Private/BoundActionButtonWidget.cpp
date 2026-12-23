#include <UiWorld/BoundActionButtonWidget.h>

#include "PlayerScreenContext.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ButtonWidget.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/HorizontalBoxWidget.generated.h>
#include <UiWidget/Layout/HorizontalBoxWidget.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.h>
#include <UiWorld/ActionIconWidget.generated.h>
#include <UiWorld/BoundActionButtonWidget.generated.h>
#include <UiWorld/ActionIconWidget.h>
#include <UiWorld/PlayerScreenInfo.h>

namespace rocks {

namespace {

constexpr LogCategory LogBoundActionButton{"UiWorld.ActionBar"};

// 이름 있는 하위 Widget의 이름이다(UE BindWidget 이름 — 51.7절 UG3c 2항).
constexpr StringView BoundActionButtonName = "button";
constexpr StringView BoundActionNameName = "actionName";
constexpr StringView BoundActionIconName = "actionIcon";
constexpr StringView BoundActionRowName = "row";

// 기본 트리의 아이콘과 이름 사이(UI 단위)다.
constexpr float BoundActionIconGap = 6;
// 기본 단추 바탕에 곱하는 색이다. 게임 기본 단추의 밝은 회색에는 흰 글자가 묻힌다(UiToolkit 53장
// 개정 37).
constexpr LinearColor BoundActionBackgroundColor{0.1f, 0.1f, 0.11f, 1};

constexpr TextLiteral BoundActionOtherPlayerText =
    Loc("UiScreens.OtherPlayerAction", "[P{PlayerNum}] {ActionName}");

// tree에서 이름의 Widget을 찾는다(없으면 빈 handle).
ObjectHandle BoundActionFind(ObjectRegistry& objects, const ui::WidgetTree& tree,
                             StringView name) noexcept {
    auto found = tree.FindWidget(objects, name);
    return found ? found.Value() : ObjectHandle{};
}

} // namespace

BoundActionButtonWidget::BoundActionButtonWidget(Allocator& allocator) noexcept
    : ui::UserWidget(allocator) {
}

Result<void> BoundActionButtonWidget::OnInitializeTree(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto tree = objects.ResolveForWrite<ui::WidgetTree>(access, Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    ui::WidgetTree& widgets = *tree.Value().Get().Value();
    if (!widgets.RootWidget().IsNull()) {
        return Result<void>::Success();
    }

    // 기본 트리: button 안 HorizontalBox에 actionIcon·actionName("UG3c 구현 세부" 6항).
    auto button = widgets.ConstructWidget(objects, GeneratedType<ui::ButtonWidget>::Id(),
                                          BoundActionButtonName);
    auto row = widgets.ConstructWidget(objects, GeneratedType<ui::HorizontalBoxWidget>::Id(),
                                       BoundActionRowName);
    auto icon = widgets.ConstructWidget(objects, GeneratedType<ActionIconWidget>::Id(),
                                        BoundActionIconName);
    auto name = widgets.ConstructWidget(objects, GeneratedType<ui::TextLabelWidget>::Id(),
                                        BoundActionNameName);
    if (!button || !row || !icon || !name) {
        const ErrorCode error = !button ? button.Error()
                                : !row  ? row.Error()
                                : !icon ? icon.Error()
                                        : name.Error();
        return Result<void>::Failure(error);
    }

    auto box = objects.ResolveForWrite<ui::HorizontalBoxWidget>(access, row.Value().Handle());
    auto press = objects.ResolveForWrite<ui::ButtonWidget>(access, button.Value().Handle());
    if (!box || !press) {
        return Result<void>::Failure(!box ? box.Error() : press.Error());
    }

    const ui::StackSlot iconSlot{.after = BoundActionIconGap,
                                 .alignment = ui::StackAlignment::Center};
    if (auto added = box.Value().Get().Value()->AddAt(objects, icon.Value().Handle(), iconSlot);
        !added) {
        return Result<void>::Failure(added.Error());
    }

    const ui::StackSlot nameSlot{.alignment = ui::StackAlignment::Center};
    if (auto added = box.Value().Get().Value()->AddAt(objects, name.Value().Handle(), nameSlot);
        !added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto colored = press.Value().Get().Value()->SetBackgroundColor(BoundActionBackgroundColor);
        !colored) {
        return colored;
    }

    if (auto set = press.Value().Get().Value()->SetContent(objects, row.Value().Handle()); !set) {
        return set;
    }

    return widgets.SetRoot(objects, button.Value().Handle());
}

Result<void> BoundActionButtonWidget::SetRepresentedAction(ObjectRegistry& objects,
                                                           const ui::BoundScreenAction& action,
                                                           ObjectHandle player) noexcept {
    if (auto initialized = Initialize(objects); !initialized) {
        return initialized;
    }

    represented_ = action.Clone();
    player_ = player;
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects.Resolve<ui::WidgetTree>(access, Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    const ui::WidgetTree& widgets = *tree.Value().Get().Value();
    const ObjectHandle buttonHandle = BoundActionFind(objects, widgets, BoundActionButtonName);
    const ObjectHandle nameHandle = BoundActionFind(objects, widgets, BoundActionNameName);
    const ObjectHandle iconHandle = BoundActionFind(objects, widgets, BoundActionIconName);
    auto button = objects.ResolveForWrite<ui::ButtonWidget>(access, buttonHandle);
    auto name = objects.ResolveForWrite<ui::TextLabelWidget>(access, nameHandle);
    if ((!button || !name) && !missingWarned_) {
        missingWarned_ = true;
        Log::Error(LogBoundActionButton,
                   "The action bar button needs a ButtonWidget named button and a "
                   "TextLabelWidget named actionName; the missing parts stay empty");
    }

    // entry는 Element를 만들 때 조상 소유 플레이어를 받는다 — 그 전(표시줄이 패널보다 먼저 entry를
    // 만들 때)이면 지금 바깥 사슬에서 받아 둔다(이름 접두와 아이콘의 소유 플레이어).
    if (OwningPlayer().IsNull()) {
        auto outer = objects.GetOuter(access, Handle());
        const ObjectHandle inherited =
            outer ? ui::UserWidget::NearestOwningPlayer(objects, outer.Value()) : ObjectHandle{};
        if (!inherited.IsNull()) {
            if (auto owned = SetOwningPlayer(objects, inherited); !owned) {
                return owned;
            }
        }
    }

    // 소유 플레이어가 아닌 동작은 "[P{n}] 이름"이다(UE CommonBoundActionButton — n은 사용자 번호 +
    // 1).
    const ObjectHandle owner = OwningPlayer();
    const bool other = !player.IsNull() && player != owner;
    // 글꼴 서비스가 없는 트리(Sandbox — FT3 전)는 비지 않은 글자를 그리지 못한다(TextLabelWidget
    // NotReady). 이름 칸을 비워 두고 아이콘·클릭은 그대로 쓴다(Warning 한 번).
    const bool canShape = static_cast<bool>(widgets.FindTextShaper(objects));
    if (name && !canShape && !shaperWarned_) {
        shaperWarned_ = true;
        Log::Warning(LogBoundActionButton,
                     "The action bar button tree has no text shaper; action names are not drawn "
                     "(set WidgetTree::SetTextShaper on the bar's tree)");
    }

    if (name && canShape) {
        Text shown = action.displayName.Clone();
        if (other && !shown.IsEmpty()) {
            // 그 플레이어 문맥을 못 찾으면 접두 없이 쓴다("[P0]"을 만들지 않는다 — 34c566519 리뷰
            // L7).
            if (auto context = FindPlayerScreenContext(objects, player)) {
                const int64 playerNum = static_cast<int64>(context.Value().info->UserIndex()) + 1;
                shown =
                    Text::Format(Text(BoundActionOtherPlayerText),
                                 {{"PlayerNum", playerNum}, {"ActionName", action.displayName}});
            } else if (!prefixWarned_) {
                prefixWarned_ = true;
                Log::Warning(LogBoundActionButton,
                             "The action bar button could not find the other player ({Error}); "
                             "its action name has no player prefix",
                             ErrorCodeName(context.Error()));
            }
        }

        if (auto set = name.Value().Get().Value()->SetText(shown); !set) {
            return set;
        }
    }

    if (auto icon = objects.ResolveForWrite<ActionIconWidget>(access, iconHandle)) {
        ActionIconWidget& widget = *icon.Value().Get().Value();
        widget.SetBackAction(action.back);
        widget.SetAction(action.back ? Guid{} : action.action);
        // pool에서 다시 쓴 entry에 앞 플레이어가 남지 않게 소유 플레이어면 빈 handle로 늘 넣는다.
        widget.SetRepresentedPlayer(objects, other ? player : ObjectHandle{});
    }

    if (button && clickSource_ != buttonHandle) {
        // 클릭 때 이 단추를 handle로 다시 빌린다(원시 포인터를 쥐지 않는다 — 34c566519 리뷰 L6).
        ObjectRegistry* registry = &objects;
        const ObjectHandle self = Handle();
        auto clicked =
            button.Value().Get().Value()->OnClicked().TryAddLambda([registry, self]() noexcept {
                ObjectAccessScope clickScope(registry->OwnerAccess());
                auto owner = registry->ResolveForWrite<BoundActionButtonWidget>(
                    registry->OwnerAccess(), self);
                if (owner) {
                    (void)owner.Value().Get().Value()->ExecuteRepresentedAction(*registry);
                }
            });
        if (!clicked) {
            return Result<void>::Failure(clicked.Error());
        }

        clickSource_ = buttonHandle;
    }

    return Result<void>::Success();
}

const ui::BoundScreenAction& BoundActionButtonWidget::RepresentedAction() const noexcept {
    return represented_;
}

ObjectHandle BoundActionButtonWidget::RepresentedPlayer() const noexcept {
    return player_;
}

bool BoundActionButtonWidget::IsButtonCaptured(ObjectRegistry& objects, const ui::Application& app,
                                               uint32 user, uint32 pointer) const noexcept {
    if (clickSource_.IsNull()) {
        return false;
    }

    auto button = objects.Resolve<ui::Widget>(objects.OwnerAccess(), clickSource_);
    const SharedPtr<ui::Element> element =
        button ? button.Value().Get().Value()->CachedElement() : SharedPtr<ui::Element>{};
    return element && app.HasMouseCapture(*element, user, pointer);
}

bool BoundActionButtonWidget::ExecuteRepresentedAction(ObjectRegistry& objects) noexcept {
    if (represented_.screen.IsNull()) {
        return false;
    }

    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    ui::ScreenContainer* container = nullptr;
    {
        auto screen = objects.ResolveForWrite<ui::Screen>(access, represented_.screen);
        if (!screen || !screen.Value().Get().Value()->IsActive() ||
            screen.Value().Get().Value()->BindingRevision() != represented_.screenRevision) {
            // 다시 만들기 전의 단추다(UE는 풀린 바인딩이면 아무것도 하지 않는다).
            Log::Debug(LogBoundActionButton,
                       "Ignored a click on an action bar button whose screen binding changed");
            return false;
        }

        ui::Screen& value = *screen.Value().Get().Value();
        if (!represented_.back) {
            (void)value.ExecuteBinding(represented_.action);
            return true;
        }

        container = value.Container();
    }

    // 뒤로는 화면 빌림을 놓은 뒤 컨테이너가 다시 빌린다.
    if (container == nullptr) {
        return false;
    }

    auto back = container->Back();
    if (!back) {
        Log::Warning(LogBoundActionButton, "The action bar back button could not go back: {Error}",
                     ErrorCodeName(back.Error()));
        return false;
    }

    return true;
}

} // namespace rocks
