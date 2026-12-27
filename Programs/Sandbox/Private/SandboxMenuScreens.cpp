#include "SandboxMenuScreens.h"

#include "SandboxPadSettings.h"
#include "SandboxPadSettingsScreen.h"
#include "SandboxPauseScreen.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Core/ContentWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/SizeBoxWidget.generated.h>
#include <UiWidget/Layout/SizeBoxWidgetSlot.generated.h>
#include <UiWidget/Layout/StackWidgetSlot.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxMenu{"Sandbox.Menu"};

// 판 너비·항목 높이·항목 사이·판 안쪽 여백(px)이다.
constexpr float MenuPanelWidth = 360;
constexpr float MenuItemHeight = 48;
constexpr float MenuItemGap = 12;
constexpr float MenuPanelPadding = 24;
// 화면 전체 막과 판 색이다(단색 — 그라데이션 없음).
constexpr LinearColor MenuBackdropTint{0, 0, 0, 0.45f};
constexpr LinearColor MenuPanelTint{0.06f, 0.065f, 0.08f, 0.92f};
// 공통 Widget 이름이다(51.10절 UG6a 1항).
constexpr StringView MenuRootName = "Root";
constexpr StringView MenuBackdropName = "Backdrop";
constexpr StringView MenuPanelName = "Panel";
constexpr StringView MenuItemsName = "Items";
// 항목 이름이다.
constexpr StringView PauseResumeName = "Resume";
constexpr StringView PauseSettingsName = "Settings";
constexpr StringView SettingsInvertLookName = "InvertLook";
// 항목 높이 상자 이름의 뒤붙이다(`<항목>Size`).
constexpr StringView MenuItemSizeSuffix = "Size";
// 항목 문구 이름의 뒤붙이다(`<항목>Caption`).
constexpr StringView MenuItemCaptionSuffix = "Caption";
// 항목 문구의 글자 크기와, 체크 상자와 문구 사이 여백(px)이다.
constexpr float MenuCaptionFontSize = 20;
constexpr float MenuCheckCaptionGap = 12;
// 밝은 단추 위 글자와 어두운 판 위 글자의 색이다.
constexpr LinearColor MenuButtonCaptionTint{0.01f, 0.01f, 0.012f, 1};
constexpr LinearColor MenuPanelCaptionTint{0.9f, 0.9f, 0.9f, 1};
// 메뉴 화면 항목 수의 상한이다(메뉴 둘 다 이보다 적다).
constexpr usize MenuMaxItems = 4;

// 메뉴 항목 하나다(type의 name Widget — 높이 상자와 그 안의 문구를 내용으로 둔다).
struct MenuItem {
    TypeId type;
    StringView name;
    TextLiteral caption;
};

// 캔버스 전체 칸이다.
ui::CanvasSlot MenuFillSlot() noexcept {
    return ui::CanvasSlot{
        .anchorMin = {0, 0}, .anchorMax = {1, 1}, .offset = {0, 0, 0, 0}, .alignment = {0, 0}};
}

// 화면 가운데 판 칸이다(항목 count개 높이).
ui::CanvasSlot MenuPanelSlot(usize count) noexcept {
    const float items = static_cast<float>(count);
    const float height = MenuPanelPadding * 2 + items * MenuItemHeight + (items - 1) * MenuItemGap;
    return ui::CanvasSlot{.anchorMin = {0.5f, 0.5f},
                          .anchorMax = {0.5f, 0.5f},
                          .offset = {0, 0, MenuPanelWidth, height},
                          .alignment = {0.5f, 0.5f}};
}

// tree에 border(tint, padding)를 만든다.
Result<RootRef<ui::Widget>> MenuBorder(ObjectRegistry& objects, ui::WidgetTree& tree,
                                       StringView name, LinearColor tint, Vec4 padding) noexcept {
    auto made = tree.ConstructWidget(objects, GeneratedType<ui::BorderWidget>::Id(), name);
    if (!made) {
        return made;
    }

    auto border =
        objects.ResolveForWrite<ui::BorderWidget>(objects.OwnerAccess(), made.Value().Handle());
    if (!border) {
        return Result<RootRef<ui::Widget>>::Failure(border.Error());
    }

    if (auto tinted = border.Value().Get().Value()->SetTint(tint); !tinted) {
        return Result<RootRef<ui::Widget>>::Failure(tinted.Error());
    }

    if (auto padded = border.Value().Get().Value()->SetPadding(padding); !padded) {
        return Result<RootRef<ui::Widget>>::Failure(padded.Error());
    }

    return made;
}

// size 상자에 item의 문구를 넣는다. 단추는 가운데, 체크 상자는 상자 옆 왼쪽에 맞춘다. 글꼴 서비스가
// 없는 빌드(SandboxFonts::IsSupported가 거짓)는 비지 않은 글자를 그리지 못하므로 문구 없이 둔다.
Result<void> AddMenuCaption(ObjectRegistry& objects, ui::WidgetTree& tree, const MenuItem& item,
                            ObjectHandle size) noexcept {
    if (!tree.FindTextShaper(objects)) {
        return Result<void>::Success();
    }

    char captionName[64] = {};
    FixedStringBuilder nameText{Span<char>(captionName)};
    if (auto named = nameText.TryAppendFormat("{}{}", item.name, MenuItemCaptionSuffix); !named) {
        return named;
    }

    auto made =
        tree.ConstructWidget(objects, GeneratedType<ui::TextLabelWidget>::Id(), nameText.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ObjectAccessContext access = objects.OwnerAccess();
    const bool button = item.type == GeneratedType<ui::ButtonWidget>::Id();
    {
        auto label = objects.ResolveForWrite<ui::TextLabelWidget>(access, made.Value().Handle());
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        ui::TextLabelWidget& value = *label.Value().Get().Value();
        if (auto tinted = value.SetTint(button ? MenuButtonCaptionTint : MenuPanelCaptionTint);
            !tinted) {
            return tinted;
        }

        if (auto sized = value.SetFontSize(MenuCaptionFontSize); !sized) {
            return sized;
        }

        if (auto set = value.SetText(Text(item.caption)); !set) {
            return set;
        }
    }

    ObjectHandle slot;
    {
        auto box = objects.ResolveForWrite<ui::SizeBoxWidget>(access, size);
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        ui::SizeBoxWidget& value = *box.Value().Get().Value();
        if (auto set = value.SetContent(objects, made.Value().Handle()); !set) {
            return set;
        }

        slot = value.GetContentSlot();
    }

    auto placed = objects.ResolveForWrite<ui::SizeBoxWidgetSlot>(access, slot);
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    ui::SlotPlacement layout = placed.Value().Get().Value()->Layout();
    layout.horizontal = button ? ui::StackAlignment::Center : ui::StackAlignment::Start;
    layout.vertical = ui::StackAlignment::Center;
    layout.padding = button ? Vec4{} : Vec4{MenuCheckCaptionGap, 0, 0, 0};
    return placed.Value().Get().Value()->SetLayout(objects, layout);
}

// 메뉴 트리를 짓는다: 루트 캔버스에 화면 전체 막과 가운데 판, 판 안 세로 상자에 items(각각 높이
// 상자 내용). out은 items 순서의 항목 handle이다. root가 이미 있으면 InvalidArgument다(메뉴
// 화면은 에셋으로 만들지 않는다).
Result<void> BuildMenuTree(ObjectRegistry& objects, ObjectHandle treeHandle,
                           Span<const MenuItem> items, Span<ObjectHandle> out) noexcept {
    if (items.IsEmpty() || items.Size() > MenuMaxItems || out.Size() != items.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectAccessContext access = objects.OwnerAccess();
    auto tree = objects.ResolveForWrite<ui::WidgetTree>(access, treeHandle);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    ui::WidgetTree& widgets = *tree.Value().Get().Value();
    if (!widgets.RootWidget().IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto root =
        widgets.ConstructWidget(objects, GeneratedType<ui::AnchorCanvasWidget>::Id(), MenuRootName);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto backdrop = MenuBorder(objects, widgets, MenuBackdropName, MenuBackdropTint, Vec4{});
    const Vec4 padding{MenuPanelPadding, MenuPanelPadding, MenuPanelPadding, MenuPanelPadding};
    auto panel = MenuBorder(objects, widgets, MenuPanelName, MenuPanelTint, padding);
    auto box =
        widgets.ConstructWidget(objects, GeneratedType<ui::VerticalBoxWidget>::Id(), MenuItemsName);
    if (!backdrop || !panel || !box) {
        return Result<void>::Failure(!backdrop ? backdrop.Error()
                                     : !panel  ? panel.Error()
                                               : box.Error());
    }

    {
        auto canvas =
            objects.ResolveForWrite<ui::AnchorCanvasWidget>(access, root.Value().Handle());
        if (!canvas) {
            return Result<void>::Failure(canvas.Error());
        }

        ui::AnchorCanvasWidget& value = *canvas.Value().Get().Value();
        if (auto placed = value.AddAt(objects, backdrop.Value().Handle(), MenuFillSlot());
            !placed) {
            return Result<void>::Failure(placed.Error());
        }

        if (auto placed = value.AddAt(objects, panel.Value().Handle(), MenuPanelSlot(items.Size()));
            !placed) {
            return Result<void>::Failure(placed.Error());
        }
    }

    {
        auto frame = objects.ResolveForWrite<ui::BorderWidget>(access, panel.Value().Handle());
        if (!frame) {
            return Result<void>::Failure(frame.Error());
        }

        if (auto set = frame.Value().Get().Value()->SetContent(objects, box.Value().Handle());
            !set) {
            return set;
        }
    }

    for (usize index = 0; index < items.Size(); ++index) {
        char sizeName[64] = {};
        FixedStringBuilder sizeText{Span<char>(sizeName)};
        if (auto named = sizeText.TryAppendFormat("{}{}", items[index].name, MenuItemSizeSuffix);
            !named) {
            return named;
        }

        auto item = widgets.ConstructWidget(objects, items[index].type, items[index].name);
        auto size = widgets.ConstructWidget(objects, GeneratedType<ui::SizeBoxWidget>::Id(),
                                            sizeText.View());
        if (!item || !size) {
            return Result<void>::Failure(!item ? item.Error() : size.Error());
        }

        {
            auto sized = objects.ResolveForWrite<ui::SizeBoxWidget>(access, size.Value().Handle());
            if (!sized) {
                return Result<void>::Failure(sized.Error());
            }

            if (auto high = sized.Value().Get().Value()->SetHeightOverride(MenuItemHeight); !high) {
                return high;
            }
        }

        if (auto captioned = AddMenuCaption(objects, widgets, items[index], size.Value().Handle());
            !captioned) {
            return captioned;
        }

        {
            auto content =
                objects.ResolveForWrite<ui::ContentWidget>(access, item.Value().Handle());
            if (!content) {
                return Result<void>::Failure(content.Error());
            }

            // 단추는 높이를 정한 상자로 꽉 채운다. 기본 배치면 여백만큼 커져 판 높이
            // (MenuPanelSlot)와 어긋난다.
            ui::ContentWidget& host = *content.Value().Get().Value();
            if (items[index].type == GeneratedType<ui::ButtonWidget>::Id()) {
                auto filled = host.AddAlignedChild(objects, size.Value().Handle(), {});
                if (!filled) {
                    return Result<void>::Failure(filled.Error());
                }
            } else if (auto set = host.SetContent(objects, size.Value().Handle()); !set) {
                return set;
            }
        }

        // 세로 상자 칸은 StackWidgetSlot이다(정렬 슬롯이 아니다) — 사이 간격은 칸의 주축 앞 여백.
        ObjectHandle slot;
        {
            auto stack =
                objects.ResolveForWrite<ui::VerticalBoxWidget>(access, box.Value().Handle());
            if (!stack) {
                return Result<void>::Failure(stack.Error());
            }

            auto added = stack.Value().Get().Value()->AddChild(objects, item.Value().Handle());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            slot = added.Value();
        }

        if (index != 0) {
            auto spaced = objects.ResolveForWrite<ui::StackWidgetSlot>(access, slot);
            if (!spaced) {
                return Result<void>::Failure(spaced.Error());
            }

            ui::StackSlot layout = spaced.Value().Get().Value()->Layout();
            layout.before = MenuItemGap;
            if (auto set = spaced.Value().Get().Value()->SetLayout(objects, layout); !set) {
                return set;
            }
        }

        out[index] = item.Value().Handle();
    }

    return widgets.SetRoot(objects, root.Value().Handle());
}

// 메뉴 화면 공통 설정이다: 입력 Menu, 표시줄 뒤로 항목, 처음 초점 focus.
Result<void> ConfigureMenuScreen(ObjectRegistry& objects, ui::Screen& screen,
                                 ObjectHandle focus) noexcept {
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::Menu;
    screen.SetInputConfig(config);
    screen.SetDisplayBackInActionBar(true);
    return screen.SetFocusTarget(objects, focus);
}

} // namespace

SandboxPadSettings& PadSettings() noexcept {
    static SandboxPadSettings settings;
    return settings;
}

SandboxPauseScreen::SandboxPauseScreen(Allocator& allocator) noexcept : ui::Screen(allocator) {
}

void SandboxPauseScreen::SetStack(ObjectHandle stack) noexcept {
    stack_ = stack;
}

void SandboxPauseScreen::OnActivated() noexcept {
    Log::Info(LogSandboxMenu, "The pause menu is active");
}

void SandboxPauseScreen::OnDestruct() noexcept {
    Log::Info(LogSandboxMenu, "The pause menu is closed");
}

Result<void> SandboxPauseScreen::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    const MenuItem items[] = {{GeneratedType<ui::ButtonWidget>::Id(), PauseResumeName,
                               Loc("Sandbox.Menu.Resume", "Resume")},
                              {GeneratedType<ui::ButtonWidget>::Id(), PauseSettingsName,
                               Loc("Sandbox.Menu.Settings", "Settings")}};
    ObjectHandle handles[2] = {};
    if (auto built = BuildMenuTree(objects, Tree(), items, handles); !built) {
        return built;
    }

    const ObjectAccessContext access = objects.OwnerAccess();
    {
        auto resume = objects.ResolveForWrite<ui::ButtonWidget>(access, handles[0]);
        if (!resume) {
            return Result<void>::Failure(resume.Error());
        }

        auto added = resume.Value().Get().Value()->OnClicked().TryAddLambda([this]() noexcept {
            Log::Info(LogSandboxMenu, "Resume is clicked");
            if (auto dismissed = Dismiss(); !dismissed) {
                Log::Error(LogSandboxMenu, "The pause menu could not be dismissed: {Error}",
                           ErrorCodeName(dismissed.Error()));
            }
        });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    {
        auto settings = objects.ResolveForWrite<ui::ButtonWidget>(access, handles[1]);
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        auto added = settings.Value().Get().Value()->OnClicked().TryAddLambda(
            [this]() noexcept { OpenSettings(); });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return ConfigureMenuScreen(objects, *this, handles[0]);
}

void SandboxPauseScreen::OpenSettings() noexcept {
    if (objects_ == nullptr || stack_.IsNull()) {
        Log::Error(LogSandboxMenu, "The pause menu has no screen stack for the pad settings");
        return;
    }

    ObjectRegistry& objects = *objects_;
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto stack = objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack_);
    auto pushed = stack ? stack.Value().Get().Value()->PushScreen(
                              ClassRef<ui::Screen>(ObjectTypeIdOf<SandboxPadSettingsScreen>()))
                        : Result<ObjectHandle>::Failure(stack.Error());
    if (!pushed) {
        Log::Error(LogSandboxMenu, "The pad settings could not be shown: {Error}",
                   ErrorCodeName(pushed.Error()));
    }
}

SandboxPadSettingsScreen::SandboxPadSettingsScreen(Allocator& allocator) noexcept
    : ui::Screen(allocator) {
}

void SandboxPadSettingsScreen::OnActivated() noexcept {
    const bool invert = PadSettings().invertLook;
    if (objects_ != nullptr) {
        auto check =
            objects_->ResolveForWrite<ui::CheckBoxWidget>(objects_->OwnerAccess(), invertLook_);
        if (check) {
            check.Value().Get().Value()->SetChecked(invert);
        } else {
            Log::Error(LogSandboxMenu, "The invert look check box could not be read: {Error}",
                       ErrorCodeName(check.Error()));
        }
    }

    Log::Info(LogSandboxMenu, "The pad settings are active (invert look {Value})", invert);
}

Result<void> SandboxPadSettingsScreen::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    const MenuItem items[] = {{GeneratedType<ui::CheckBoxWidget>::Id(), SettingsInvertLookName,
                               Loc("Sandbox.Menu.InvertLook", "Invert look")}};
    ObjectHandle handles[1] = {};
    if (auto built = BuildMenuTree(objects, Tree(), items, handles); !built) {
        return built;
    }

    invertLook_ = handles[0];
    auto check = objects.ResolveForWrite<ui::CheckBoxWidget>(objects.OwnerAccess(), invertLook_);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    auto added = check.Value().Get().Value()->OnChanged().TryAddLambda([](bool checked) noexcept {
        PadSettings().invertLook = checked;
        Log::Info(LogSandboxMenu, "Invert look is {Value}", checked);
    });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return ConfigureMenuScreen(objects, *this, invertLook_);
}

Result<void> RegisterSandboxMenuScreens(TypeRegistry& types) noexcept {
    // 등록 토큰은 버린다(Engine은 종료 때 Unregister하지 않는다 — EngineConfig::registerTypes).
    auto pause = RegisterNativeClass<SandboxPauseScreen>(types);
    if (!pause) {
        return Result<void>::Failure(pause.Error());
    }

    auto settings = RegisterNativeClass<SandboxPadSettingsScreen>(types);
    return settings ? Result<void>::Success() : Result<void>::Failure(settings.Error());
}

} // namespace sandbox
