#include "SandboxWorldPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/ContentWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxWorldPanel{"Sandbox.WorldPanel"};

// 그리기 크기(px)와, 그것을 놓는 자리(cm)·배율이다. 카메라는 원점에서 +X를 본다. 왼쪽 위라 HUD의
// 막대와 조준선, 장면 가운데의 cube를 가리지 않는다.
constexpr Vec2 PanelDrawSize{480, 320};
constexpr double PanelDistance = 300.0;
constexpr double PanelRight = -160.0;
constexpr double PanelHeight = 60.0;
constexpr double PanelScale = 0.4;
// 패널 앞면(+X)이 카메라를 본다.
constexpr double PanelYaw = 180.0;

// 패널 안 자리다(px — 왼쪽, 위, 너비, 높이).
constexpr Vec4 PanelTitleBox{24, 16, 432, 40};
constexpr Vec4 PanelLampBox{24, 72, 432, 88};
constexpr Vec4 PanelButtonBox{24, 176, 432, 72};
constexpr Vec4 PanelCountBox{24, 264, 432, 40};
constexpr float PanelTitleFontSize = 28;
constexpr float PanelTextFontSize = 22;

// 배경, 글자, 단추 글자, 램프의 색이다.
constexpr LinearColor PanelTint{0.03f, 0.035f, 0.045f, 1};
constexpr LinearColor PanelTextTint{0.9f, 0.9f, 0.9f, 1};
constexpr LinearColor PanelButtonTextTint{0.01f, 0.01f, 0.012f, 1};
constexpr LinearColor PanelLampOff{0.8f, 0.02f, 0.02f, 1};
constexpr LinearColor PanelLampOn{0.02f, 0.6f, 0.05f, 1};

// 트리의 Widget 이름이다.
constexpr StringView PanelRootName = "Root";
constexpr StringView PanelBackgroundName = "Background";
constexpr StringView PanelTitleName = "Title";
constexpr StringView PanelLampName = "Lamp";
constexpr StringView PanelButtonName = "Press";
constexpr StringView PanelButtonCaptionName = "PressCaption";
constexpr StringView PanelCountName = "Presses";

ui::CanvasSlot PanelSlot(const Vec4& box) noexcept {
    return ui::CanvasSlot{
        .anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = box, .alignment = {0, 0}};
}

Vec2 CenterOf(const Vec4& box) noexcept {
    return {box.x + box.z * 0.5f, box.y + box.w * 0.5f};
}

// 패널 트리를 짓는 도우미다. canvas의 자리에 자식을 하나씩 더한다.
class PanelBuilder {
public:
    PanelBuilder(ObjectRegistry& objects, ui::WidgetTree& tree) noexcept
        : objects_(objects), tree_(tree), canvas_(tree.RootWidget()) {
    }

    Result<void> MakeRoot() noexcept {
        auto made = tree_.ConstructWidget(objects_, GeneratedType<ui::AnchorCanvasWidget>::Id(),
                                          PanelRootName);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        canvas_ = made.Value().Handle();
        return tree_.SetRoot(objects_, canvas_);
    }

    Result<ObjectHandle> AddBorder(StringView name, const Vec4& box,
                                   const LinearColor& tint) noexcept {
        auto made = tree_.ConstructWidget(objects_, GeneratedType<ui::BorderWidget>::Id(), name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        auto tinted =
            With<ui::BorderWidget>(made.Value().Handle(), [&](ui::BorderWidget& border) noexcept {
                return border.SetTint(tint);
            });
        return tinted ? Place(made.Value().Handle(), box)
                      : Result<ObjectHandle>::Failure(tinted.Error());
    }

    Result<ObjectHandle> AddButton(StringView name, const Vec4& box) noexcept {
        auto made = tree_.ConstructWidget(objects_, GeneratedType<ui::ButtonWidget>::Id(), name);
        return made ? Place(made.Value().Handle(), box)
                    : Result<ObjectHandle>::Failure(made.Error());
    }

    Result<ObjectHandle> AddLabel(StringView name, const Vec4& box, const Text& text,
                                  float size) noexcept {
        auto made = MakeLabel(name, text, size, PanelTextTint);
        return made ? Place(made.Value(), box) : Move(made);
    }

    // button의 내용으로 글자를 넣는다.
    Result<void> SetCaption(ObjectHandle button, StringView name, const Text& text) noexcept {
        auto made = MakeLabel(name, text, PanelTextFontSize, PanelButtonTextTint);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        return With<ui::ContentWidget>(button, [&](ui::ContentWidget& content) noexcept {
            return content.SetContent(objects_, made.Value());
        });
    }

    template <typename WidgetType, typename Change>
    Result<void> With(ObjectHandle widget, Change&& change) noexcept {
        auto borrowed = objects_.ResolveForWrite<WidgetType>(objects_.OwnerAccess(), widget);
        return borrowed ? change(*borrowed.Value().Get().Value())
                        : Result<void>::Failure(borrowed.Error());
    }

private:
    Result<ObjectHandle> MakeLabel(StringView name, const Text& text, float size,
                                   const LinearColor& tint) noexcept {
        auto made = tree_.ConstructWidget(objects_, GeneratedType<ui::TextLabelWidget>::Id(), name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        auto set = With<ui::TextLabelWidget>(made.Value().Handle(),
                                             [&](ui::TextLabelWidget& label) noexcept {
                                                 if (auto tinted = label.SetTint(tint); !tinted) {
                                                     return tinted;
                                                 }

                                                 auto sized = label.SetFontSize(size);
                                                 return sized ? label.SetText(text) : Move(sized);
                                             });
        return set ? Result<ObjectHandle>::Success(made.Value().Handle())
                   : Result<ObjectHandle>::Failure(set.Error());
    }

    Result<ObjectHandle> Place(ObjectHandle widget, const Vec4& box) noexcept {
        auto placed =
            With<ui::AnchorCanvasWidget>(canvas_, [&](ui::AnchorCanvasWidget& canvas) noexcept {
                auto added = canvas.AddAt(objects_, widget, PanelSlot(box));
                return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            });
        return placed ? Result<ObjectHandle>::Success(widget)
                      : Result<ObjectHandle>::Failure(placed.Error());
    }

    ObjectRegistry& objects_;
    ui::WidgetTree& tree_;
    ObjectHandle canvas_{};
};

Text PressesText(uint32 presses) noexcept {
    return Text::Format(Loc("Sandbox.WorldPanel.Presses", "Pressed: {Count}"),
                        {{"Count", presses}});
}

// 패널 안 자리 at(px)이 view에서 보이는 화면 자리다(WorldWidgetComponent::RayToLocal의 반대 —
// 평면은 로컬 x = 0이고 UI 오른쪽이 -y, 아래가 -z다). 카메라 뒤면 거짓이다.
bool ProjectPanelPoint(const ui::WorldWidgetComponent& panel, const ui::WorldWidgetPlayerView& view,
                       Vec2 at, Vec2& pixel) noexcept {
    const Vec2 size = panel.CurrentDrawSize();
    const Vec2 pivot = panel.Pivot();
    const Vec3d world = panel.WorldMatrix().TransformPoint(
        Vec3d(0.0, double(pivot.x) * size.x - at.x, double(pivot.y) * size.y - at.y));
    const auto clip = view.viewProjection.TransformVector4({world.x, world.y, world.z, 1.0});
    if (!clip.IsFinite() || clip.w <= 0) {
        return false;
    }

    pixel = {view.rectMin.x + static_cast<float>((clip.x / clip.w + 1.0) * 0.5 * view.rectSize.x),
             view.rectMin.y + static_cast<float>((1.0 - clip.y / clip.w) * 0.5 * view.rectSize.y)};
    return pixel.IsFinite();
}

} // namespace

SandboxWorldPanel::SandboxWorldPanel(Allocator& allocator) noexcept : ui::UserWidget(allocator) {
}

Result<void> SandboxWorldPanel::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    auto tree = objects.ResolveForWrite<ui::WidgetTree>(objects.OwnerAccess(), Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    PanelBuilder builder(objects, *tree.Value().Get().Value());
    if (auto root = builder.MakeRoot(); !root) {
        return root;
    }

    const Vec4 whole{0, 0, PanelDrawSize.x, PanelDrawSize.y};
    auto background = builder.AddBorder(PanelBackgroundName, whole, PanelTint);
    if (!background) {
        return Result<void>::Failure(background.Error());
    }

    auto lamp = builder.AddBorder(PanelLampName, PanelLampBox, PanelLampOff);
    if (!lamp) {
        return Result<void>::Failure(lamp.Error());
    }

    auto button = builder.AddButton(PanelButtonName, PanelButtonBox);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    lamp_ = lamp.Value();
    button_ = button.Value();
    return builder.With<ui::ButtonWidget>(button.Value(), [this](ui::ButtonWidget& press) noexcept {
        auto added = press.OnClicked().TryAddLambda([this]() noexcept { Press(); });
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    });
}

void SandboxWorldPanel::OnPreConstruct() noexcept {
    if (auto added = AddTexts(); !added) {
        Log::Error(LogSandboxWorldPanel, "The world panel could not add its texts: {Error}",
                   ErrorCodeName(added.Error()));
    }
}

Result<void> SandboxWorldPanel::AddTexts() noexcept {
    ObjectRegistry& objects = *objects_;
    auto borrowed = objects.ResolveForWrite<ui::WidgetTree>(objects.OwnerAccess(), Tree());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    // 셰이퍼는 트리를 지은 뒤 첫 화면을 만들기 전에 온다. 없으면 비지 않은 글자를 그리지 못한다.
    ui::WidgetTree& tree = *borrowed.Value().Get().Value();
    if (!count_.IsNull() || !tree.FindTextShaper(objects)) {
        return Result<void>::Success();
    }

    PanelBuilder builder(objects, tree);
    auto title =
        builder.AddLabel(PanelTitleName, PanelTitleBox,
                         Text(Loc("Sandbox.WorldPanel.Title", "World panel")), PanelTitleFontSize);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    auto count =
        builder.AddLabel(PanelCountName, PanelCountBox, PressesText(presses_), PanelTextFontSize);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    count_ = count.Value();
    return builder.SetCaption(button_, PanelButtonCaptionName,
                              Text(Loc("Sandbox.WorldPanel.Press", "Switch the lamp")));
}

void SandboxWorldPanel::Press() noexcept {
    ++presses_;
    if (auto shown = ShowPresses(); !shown) {
        Log::Error(LogSandboxWorldPanel, "The world panel could not show the press: {Error}",
                   ErrorCodeName(shown.Error()));
        return;
    }

    Log::Info(LogSandboxWorldPanel, "The world panel button was pressed (count {Count})", presses_);
}

Result<void> SandboxWorldPanel::ShowPresses() noexcept {
    ObjectRegistry& objects = *objects_;
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto lamp = objects.ResolveForWrite<ui::BorderWidget>(access, lamp_);
    if (!lamp) {
        return Result<void>::Failure(lamp.Error());
    }

    const LinearColor& color = presses_ % 2 != 0 ? PanelLampOn : PanelLampOff;
    if (auto tinted = lamp.Value().Get().Value()->SetTint(color); !tinted) {
        return tinted;
    }

    if (count_.IsNull()) {
        return Result<void>::Success();
    }

    auto count = objects.ResolveForWrite<ui::TextLabelWidget>(access, count_);
    return count ? count.Value().Get().Value()->SetText(PressesText(presses_))
                 : Result<void>::Failure(count.Error());
}

Result<void> RegisterSandboxWorldPanel(TypeRegistry& types) noexcept {
    // 등록 토큰은 버린다(Engine은 종료 때 Unregister하지 않는다 — EngineConfig::registerTypes).
    auto panel = RegisterNativeClass<SandboxWorldPanel>(types);
    return panel ? Result<void>::Success() : Result<void>::Failure(panel.Error());
}

Result<ObjectHandle> SpawnSandboxWorldPanel(World& world) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return actor;
    }

    auto added = world.AddComponent<ui::WorldWidgetComponent>(actor.Value());
    auto ready = Result<void>::Failure(added ? ErrorCode::None : added.Error());
    if (added) {
        ready = world.With<ui::WorldWidgetComponent>(
            added.Value(), [](ui::WorldWidgetComponent& panel) noexcept {
                panel.SetReceiveHardwareInput(true);
                if (auto sized = panel.SetDrawSize(PanelDrawSize); !sized) {
                    return sized;
                }

                if (auto moved =
                        panel.SetRelativeLocation(Vec3d(PanelDistance, PanelRight, PanelHeight));
                    !moved) {
                    return moved;
                }

                if (auto turned = panel.SetRelativeRotation(
                        Rotator<double>(0.0, PanelYaw, 0.0).ToQuaternion());
                    !turned) {
                    return turned;
                }

                if (auto scaled = panel.SetRelativeScale(Vec3d(PanelScale, PanelScale, PanelScale));
                    !scaled) {
                    return scaled;
                }

                return panel.SetWidgetClass(
                    ClassRef<ui::UserWidget>(ObjectTypeIdOf<SandboxWorldPanel>()));
            });
    }

    if (!ready) {
        (void)world.DestroyActor(actor.Value());
        return Result<ObjectHandle>::Failure(ready.Error());
    }

    return added;
}

bool ReadSandboxWorldPanel(World& world, ObjectHandle panel,
                           SandboxWorldPanelState& state) noexcept {
    const auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>();
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    const ui::WorldWidgetPlayerView* view = widgets != nullptr ? widgets->PlayerView(0) : nullptr;
    if (scene == nullptr || view == nullptr || widgets->Resource(panel).IsNull() ||
        scene->PendingPrimitives() != 0) {
        return false;
    }

    ObjectHandle widget;
    bool shown = false;
    const auto read = [&](ui::WorldWidgetComponent& component) noexcept {
        widget = component.GetWidget();
        shown = component.IsSurfaceShown() &&
                ProjectPanelPoint(component, *view, CenterOf(PanelButtonBox), state.button) &&
                ProjectPanelPoint(component, *view, CenterOf(PanelLampBox), state.lamp);
        return Result<void>::Success();
    };
    if (!world.With<ui::WorldWidgetComponent>(panel, read) || !shown) {
        return false;
    }

    auto& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    ObjectAccessScope scope(access);
    auto borrowed = objects.Resolve<SandboxWorldPanel>(access, widget);
    if (!borrowed) {
        return false;
    }

    state.presses = borrowed.Value().Get().Value()->Presses();
    return true;
}

} // namespace sandbox
