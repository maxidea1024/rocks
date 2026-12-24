#include <UiSampleContent/SandboxHud.h>

#include <Object/ObjectRegistry.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Effects/CachePanelWidget.generated.h>
#include <UiWidget/Layout/AnchorCanvasWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWorld/BoundActionBarWidget.generated.h>
#include <UiWorld/BoundActionButtonWidget.generated.h>
#include <UiScreens/ScreenStackWidget.generated.h>

namespace rocks::ui {

namespace {

// 화면 가장자리에서 막대 틀까지의 여백(px)이다.
constexpr float SandboxHudMargin = 32;
// 막대 틀 하나의 크기(px)다.
constexpr float SandboxHudBarWidth = 320;
constexpr float SandboxHudBarHeight = 28;
// 두 막대 틀 사이(px)다.
constexpr float SandboxHudBarGap = 12;
// 틀 안쪽 여백(px)이다(막대가 틀 배경 위에 뜬다).
constexpr float SandboxHudFramePadding = 4;
// 조준선 선 하나의 길이·두께(px)다.
constexpr float SandboxHudCrosshairLength = 20;
constexpr float SandboxHudCrosshairThickness = 2;
// 동작 표시줄 단추 사이(px)다.
constexpr float SandboxHudActionBarSpacing = 12;
// 막대 고정 값이다(견본 — 게임 값 연결은 UG3 binding).
constexpr float SandboxHudHealthValue = 0.72f;
constexpr float SandboxHudEnergyValue = 0.45f;
// 색이다(단색 — 그라데이션 없음).
constexpr LinearColor SandboxHudFrameTint{0.02f, 0.02f, 0.03f, 0.6f};
constexpr LinearColor SandboxHudHealthColor{0.85f, 0.16f, 0.14f, 1};
constexpr LinearColor SandboxHudEnergyColor{0.18f, 0.45f, 0.95f, 1};
constexpr LinearColor SandboxHudCrosshairTint{0.95f, 0.95f, 0.95f, 0.85f};
// 막대 바탕이다(채움이 닿지 않은 칸).
constexpr LinearColor SandboxHudBarBackgroundTint{0.005f, 0.005f, 0.006f, 1};

// 막대 모양이다(Docs/Design/UiToolkit 51.5절 "Widget 스타일 저장"). 채움을 흰 단색으로 두어
// fillColor가 그대로 나온다(UE HUD가 FillImage tint를 흰색으로 두는 것과 같다).
WidgetProgressBarStyle SandboxHudBarStyle() noexcept {
    WidgetProgressBarStyle style;
    style.backgroundImage.tint = SandboxHudBarBackgroundTint;
    return style;
}

// 화면 아래 왼쪽 기준 막대 틀의 배치다(row 0이 가장 아래).
CanvasSlot SandboxHudBarSlot(uint32 row) noexcept {
    const float bottom =
        -SandboxHudMargin - static_cast<float>(row) * (SandboxHudBarHeight + SandboxHudBarGap);
    return CanvasSlot{.anchorMin = {0, 1},
                      .anchorMax = {0, 1},
                      .offset = {SandboxHudMargin, bottom, SandboxHudBarWidth, SandboxHudBarHeight},
                      .alignment = {0, 1}};
}

// 캔버스 전체 칸이다(고정 부분·화면 스택 — 여백 0).
CanvasSlot SandboxHudFillSlot() noexcept {
    return CanvasSlot{
        .anchorMin = {0, 0}, .anchorMax = {1, 1}, .offset = {0, 0, 0, 0}, .alignment = {0, 0}};
}

// 오른쪽 아래 기준으로 내용 크기대로 놓는 칸이다(동작 표시줄).
CanvasSlot SandboxHudActionBarSlot() noexcept {
    return CanvasSlot{.anchorMin = {1, 1},
                      .anchorMax = {1, 1},
                      .offset = {-SandboxHudMargin, -SandboxHudMargin, 0, 0},
                      .alignment = {1, 1},
                      .autoSize = true};
}

// 화면 가운데에 놓는 size 크기 칸이다.
CanvasSlot SandboxHudCenterSlot(Vec2 size) noexcept {
    return CanvasSlot{.anchorMin = {0.5f, 0.5f},
                      .anchorMax = {0.5f, 0.5f},
                      .offset = {0, 0, size.x, size.y},
                      .alignment = {0.5f, 0.5f}};
}

// HUD를 짓는 동안 쓰는 트리·root 묶음이다.
struct SandboxHudBuilder {
    ObjectRegistry& objects;
    ObjectAccessContext access;
    WidgetTree& tree;
    AnchorCanvasWidget& canvas;

    // type의 name Widget을 만들어 layout에 놓는다.
    Result<ObjectHandle> AddWidget(TypeId type, StringView name,
                                   const CanvasSlot& layout) noexcept {
        auto made = tree.ConstructWidget(objects, type, name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        const ObjectHandle handle = made.Value().Handle();
        if (auto placed = canvas.AddAt(objects, handle, layout); !placed) {
            return Result<ObjectHandle>::Failure(placed.Error());
        }

        return Result<ObjectHandle>::Success(handle);
    }

    // 오른쪽 아래 동작 표시줄(가로, 기본 단추 클래스)을 놓는다.
    Result<void> AddActionBar() noexcept {
        auto made = AddWidget(GeneratedType<BoundActionBarWidget>::Id(), SandboxHudActionBarName,
                              SandboxHudActionBarSlot());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto bar = objects.ResolveForWrite<BoundActionBarWidget>(access, made.Value());
        if (!bar) {
            return Result<void>::Failure(bar.Error());
        }

        BoundActionBarWidget* widget = bar.Value().Get().Value();
        widget->SetActionButtonClass(
            ClassRef<BoundActionButtonWidget>::Of<BoundActionButtonWidget>());
        if (auto boxed = widget->SetBoxType(DynamicBoxType::Horizontal); !boxed) {
            return boxed;
        }

        return widget->SetEntrySpacing(Vec2{SandboxHudActionBarSpacing, 0});
    }

    // name의 BorderWidget을 tint로 만들어 layout에 놓는다.
    Result<ObjectHandle> AddBorder(StringView name, LinearColor tint, Vec4 padding,
                                   const CanvasSlot& layout) noexcept {
        auto made = tree.ConstructWidget(objects, GeneratedType<BorderWidget>::Id(), name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        const ObjectHandle handle = made.Value().Handle();
        auto border = objects.ResolveForWrite<BorderWidget>(access, handle);
        if (!border) {
            return Result<ObjectHandle>::Failure(border.Error());
        }

        BorderWidget* widget = border.Value().Get().Value();
        if (auto tinted = widget->SetTint(tint); !tinted) {
            return Result<ObjectHandle>::Failure(tinted.Error());
        }

        if (auto padded = widget->SetPadding(padding); !padded) {
            return Result<ObjectHandle>::Failure(padded.Error());
        }

        if (auto placed = canvas.AddAt(objects, handle, layout); !placed) {
            return Result<ObjectHandle>::Failure(placed.Error());
        }

        return Result<ObjectHandle>::Success(handle);
    }

    // row 줄에 틀(frameName)과 그 안 진행 막대(barName — value, color)를 놓는다.
    Result<void> AddBar(StringView frameName, StringView barName, uint32 row, float value,
                        LinearColor color) noexcept {
        const Vec4 padding{SandboxHudFramePadding, SandboxHudFramePadding, SandboxHudFramePadding,
                           SandboxHudFramePadding};
        auto frame = AddBorder(frameName, SandboxHudFrameTint, padding, SandboxHudBarSlot(row));
        if (!frame) {
            return Result<void>::Failure(frame.Error());
        }

        auto made = tree.ConstructWidget(objects, GeneratedType<ProgressBarWidget>::Id(), barName);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const ObjectHandle handle = made.Value().Handle();
        {
            auto bar = objects.ResolveForWrite<ProgressBarWidget>(access, handle);
            if (!bar) {
                return Result<void>::Failure(bar.Error());
            }

            ProgressBarWidget* widget = bar.Value().Get().Value();
            if (auto valued = widget->SetValue(value); !valued) {
                return valued;
            }

            if (auto colored = widget->SetFillColor(color); !colored) {
                return colored;
            }

            if (auto styled = widget->SetWidgetStyle(SandboxHudBarStyle()); !styled) {
                return styled;
            }
        }

        auto border = objects.ResolveForWrite<BorderWidget>(access, frame.Value());
        if (!border) {
            return Result<void>::Failure(border.Error());
        }

        return border.Value().Get().Value()->SetContent(objects, handle);
    }
};

} // namespace

Result<void> BuildSandboxHud(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto assetBorrow = objects.ResolveForWrite<WidgetAsset>(access, asset);
    if (!assetBorrow) {
        return Result<void>::Failure(assetBorrow.Error());
    }

    WidgetAsset* widgetAsset = assetBorrow.Value().Get().Value();
    if (auto initialized = widgetAsset->Initialize(objects); !initialized) {
        return initialized;
    }

    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, widgetAsset->Tree());
    if (!treeBorrow) {
        return Result<void>::Failure(treeBorrow.Error());
    }

    WidgetTree* tree = treeBorrow.Value().Get().Value();
    if (!tree->RootWidget().IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto root = tree->ConstructWidget(objects, GeneratedType<AnchorCanvasWidget>::Id(), "Hud");
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (auto rooted = tree->SetRoot(objects, root.Value().Handle()); !rooted) {
        return rooted;
    }

    auto canvasBorrow = objects.ResolveForWrite<AnchorCanvasWidget>(access, root.Value().Handle());
    if (!canvasBorrow) {
        return Result<void>::Failure(canvasBorrow.Error());
    }

    SandboxHudBuilder builder{objects, access, *tree, *canvasBorrow.Value().Get().Value()};
    // 바뀌지 않는 막대·조준선은 캐시 판 아래에 둔다(Docs/Design/UiToolkit 53.10.5절 1항 — 화면을
    // 열고 닫거나 동작 표시줄이 바뀌어도 다시 기록하지 않는다).
    auto fixed = builder.AddWidget(GeneratedType<CachePanelWidget>::Id(), SandboxHudFixedName,
                                   SandboxHudFillSlot());
    if (!fixed) {
        return Result<void>::Failure(fixed.Error());
    }

    auto fixedCanvas =
        tree->ConstructWidget(objects, GeneratedType<AnchorCanvasWidget>::Id(), "HudFixedCanvas");
    if (!fixedCanvas) {
        return Result<void>::Failure(fixedCanvas.Error());
    }

    {
        auto panel = objects.ResolveForWrite<CachePanelWidget>(access, fixed.Value());
        if (!panel) {
            return Result<void>::Failure(panel.Error());
        }

        if (auto held =
                panel.Value().Get().Value()->SetContent(objects, fixedCanvas.Value().Handle());
            !held) {
            return held;
        }
    }

    auto fixedBorrow =
        objects.ResolveForWrite<AnchorCanvasWidget>(access, fixedCanvas.Value().Handle());
    if (!fixedBorrow) {
        return Result<void>::Failure(fixedBorrow.Error());
    }

    SandboxHudBuilder fixedBuilder{objects, access, *tree, *fixedBorrow.Value().Get().Value()};
    if (auto health = fixedBuilder.AddBar("HealthFrame", "HealthBar", 1, SandboxHudHealthValue,
                                          SandboxHudHealthColor);
        !health) {
        return health;
    }

    if (auto energy = fixedBuilder.AddBar("EnergyFrame", "EnergyBar", 0, SandboxHudEnergyValue,
                                          SandboxHudEnergyColor);
        !energy) {
        return energy;
    }

    const Vec4 noPadding{};
    const Vec2 horizontal{SandboxHudCrosshairLength, SandboxHudCrosshairThickness};
    const Vec2 vertical{SandboxHudCrosshairThickness, SandboxHudCrosshairLength};
    if (auto line = fixedBuilder.AddBorder("CrosshairHorizontal", SandboxHudCrosshairTint,
                                           noPadding, SandboxHudCenterSlot(horizontal));
        !line) {
        return Result<void>::Failure(line.Error());
    }

    if (auto line = fixedBuilder.AddBorder("CrosshairVertical", SandboxHudCrosshairTint, noPadding,
                                           SandboxHudCenterSlot(vertical));
        !line) {
        return Result<void>::Failure(line.Error());
    }

    // 화면 스택은 고정 부분 다음이다(같은 zOrder는 추가 순서로 그려진다 — 연 화면이 HUD를
    // 덮는다). 동작 표시줄은 활성 화면의 동작을 보이므로 화면 위에 남는다.
    if (auto screens = builder.AddWidget(GeneratedType<ScreenStackWidget>::Id(),
                                         SandboxHudScreensName, SandboxHudFillSlot());
        !screens) {
        return Result<void>::Failure(screens.Error());
    }

    return builder.AddActionBar();
}

} // namespace rocks::ui
