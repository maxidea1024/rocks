#include <SubtitleUi/SubtitleWidget.h>

#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.h>
#include <UiWidget/Layout/SafeZoneWidget.generated.h>
#include <UiWidget/Layout/SafeZoneWidget.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.h>
#include <UiWidget/Layout/VerticalBoxWidgetSlot.generated.h>
#include <UiWidget/Layout/VerticalBoxWidgetSlot.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.h>

namespace rocks {

namespace {

// 종류 순서(SubtitleType 값)의 하위 Widget 이름이다.
constexpr StringView SubtitleTextNames[SubtitleTypeCount] = {"dialogueText", "captionText",
                                                             "descriptionText"};
constexpr StringView SubtitleBorderNames[SubtitleTypeCount] = {"dialogueBorder", "captionBorder",
                                                               "descriptionBorder"};

// 기본 트리의 위에서 아래 순서다: 화면 해설, 자막 방송, 대사.
constexpr SubtitleType SubtitleDefaultOrder[SubtitleTypeCount] = {
    SubtitleType::AudioDescription, SubtitleType::ClosedCaption, SubtitleType::Subtitle};

// 기본 트리 모양이다(논리 화소).
constexpr LinearColor SubtitleBackground{0.0f, 0.0f, 0.0f, 0.6f};
constexpr Vec4 SubtitleTextPadding{16.0f, 6.0f, 16.0f, 6.0f};
constexpr Vec4 SubtitleScreenPadding{48.0f, 48.0f, 48.0f, 48.0f};
constexpr float SubtitleFontSize = 24.0f;
constexpr float SubtitleLineGap = 6.0f;
// 긴 줄을 나누는 너비다. 화면이 더 좁으면 화면 너비를 따른다(FitToScreen).
constexpr float SubtitleWrapWidth = 960.0f;
// 아주 좁은 화면에서도 남기는 너비다(0은 나누지 않는다는 뜻이라 쓸 수 없다).
constexpr float SubtitleMinimumWrapWidth = 1.0f;

} // namespace

SubtitleWidget::SubtitleWidget(Allocator& allocator) noexcept : ui::UserWidget(allocator) {
    // 자막은 입력을 받지 않는다. 화면 전체를 덮어도 아래 UI와 게임이 포인터를 받는다.
    InitDefaultVisibility(ui::WidgetVisibility::HitTestInvisible);
}

Result<void> SubtitleWidget::OnInitializeTree(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto tree = objects.ResolveForWrite<ui::WidgetTree>(access, Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    ui::WidgetTree& widgets = *tree.Value().Get().Value();
    if (widgets.RootWidget().IsNull()) {
        if (auto built = BuildDefaultTree(objects, widgets); !built) {
            return built;
        }
    }

    return BindParts(objects, widgets);
}

Result<void> SubtitleWidget::BuildDefaultTree(ObjectRegistry& objects,
                                              ui::WidgetTree& widgets) noexcept {
    const auto access = objects.OwnerAccess();
    auto safe =
        widgets.ConstructWidget(objects, GeneratedType<ui::SafeZoneWidget>::Id(), "safeZone");
    auto lines =
        widgets.ConstructWidget(objects, GeneratedType<ui::VerticalBoxWidget>::Id(), "lines");
    if (!safe || !lines) {
        return Result<void>::Failure(!safe ? safe.Error() : lines.Error());
    }

    auto box = objects.ResolveForWrite<ui::VerticalBoxWidget>(access, lines.Value().Handle());
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    for (const SubtitleType type : SubtitleDefaultOrder) {
        const usize lane = static_cast<usize>(type);
        auto border = widgets.ConstructWidget(objects, GeneratedType<ui::BorderWidget>::Id(),
                                              SubtitleBorderNames[lane]);
        auto words = widgets.ConstructWidget(objects, GeneratedType<ui::TextLabelWidget>::Id(),
                                             SubtitleTextNames[lane]);
        if (!border || !words) {
            return Result<void>::Failure(!border ? border.Error() : words.Error());
        }

        auto background =
            objects.ResolveForWrite<ui::BorderWidget>(access, border.Value().Handle());
        auto label = objects.ResolveForWrite<ui::TextLabelWidget>(access, words.Value().Handle());
        if (!background || !label) {
            return Result<void>::Failure(!background ? background.Error() : label.Error());
        }

        ui::TextLabelWidget& line = *label.Value().Get().Value();
        ui::BorderWidget& frame = *background.Value().Get().Value();
        const Result<void> steps[] = {
            line.SetFontSize(SubtitleFontSize),
            // 자동 줄바꿈은 앞 배치에서 받은 너비를 쓴다. 이 칸은 글자에 맞춰 줄어들므로 짧은 줄
            // 다음의 긴 줄이 그 좁은 너비에 갇힌다. 그래서 너비를 직접 정한다.
            line.SetWrapWidth(SubtitleWrapWidth),
            line.SetJustification(text::TextAlignment::Center),
            frame.SetTint(SubtitleBackground),
            frame.SetPadding(SubtitleTextPadding),
            frame.SetContent(objects, words.Value().Handle()),
        };
        for (const Result<void>& step : steps) {
            if (!step) {
                return Result<void>::Failure(step.Error());
            }
        }

        auto slot = box.Value().Get().Value()->AddChild(objects, border.Value().Handle());
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        auto placed = objects.ResolveForWrite<ui::VerticalBoxWidgetSlot>(access, slot.Value());
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        ui::StackSlot layout;
        layout.before = SubtitleLineGap;
        layout.alignment = ui::StackAlignment::Center;
        if (auto set = placed.Value().Get().Value()->SetLayout(objects, layout); !set) {
            return set;
        }
    }

    auto zone = objects.ResolveForWrite<ui::SafeZoneWidget>(access, safe.Value().Handle());
    if (!zone) {
        return Result<void>::Failure(zone.Error());
    }

    ui::SlotPlacement bottom;
    bottom.padding = SubtitleScreenPadding;
    bottom.horizontal = ui::StackAlignment::Center;
    bottom.vertical = ui::StackAlignment::End;
    auto added =
        zone.Value().Get().Value()->AddAlignedChild(objects, lines.Value().Handle(), bottom);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto rooted = widgets.SetRoot(objects, safe.Value().Handle()); !rooted) {
        return rooted;
    }

    builtIn_ = true;
    return Result<void>::Success();
}

Result<void> SubtitleWidget::FitToScreen(ObjectRegistry& objects, float screenWidth) noexcept {
    if (!builtIn_) {
        return Result<void>::Success();
    }

    const float margins = SubtitleScreenPadding.x + SubtitleScreenPadding.z +
                          SubtitleTextPadding.x + SubtitleTextPadding.z;
    const float width =
        math::Clamp(screenWidth - margins, SubtitleMinimumWrapWidth, SubtitleWrapWidth);
    const auto access = objects.OwnerAccess();
    for (const ObjectHandle text : texts_) {
        if (text.IsNull()) {
            continue;
        }

        auto label = objects.ResolveForWrite<ui::TextLabelWidget>(access, text);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        if (auto set = label.Value().Get().Value()->SetWrapWidth(width); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> SubtitleWidget::BindParts(ObjectRegistry& objects,
                                       const ui::WidgetTree& widgets) noexcept {
    const auto access = objects.OwnerAccess();
    for (usize lane = 0; lane < SubtitleTypeCount; ++lane) {
        // 없는 이름과 다른 종류의 Widget은 그 자리가 없는 것으로 본다(모두 선택이다).
        auto text = widgets.FindWidget(objects, SubtitleTextNames[lane]);
        if (text) {
            if (auto label = objects.ResolveForWrite<ui::TextLabelWidget>(access, text.Value())) {
                texts_[lane] = text.Value();
                auto hidden =
                    label.Value().Get().Value()->SetVisibility(ui::WidgetVisibility::Collapsed);
                if (!hidden) {
                    return hidden;
                }
            }
        }

        auto border = widgets.FindWidget(objects, SubtitleBorderNames[lane]);
        if (border) {
            if (auto frame = objects.ResolveForWrite<ui::BorderWidget>(access, border.Value())) {
                borders_[lane] = border.Value();
                auto hidden =
                    frame.Value().Get().Value()->SetVisibility(ui::WidgetVisibility::Collapsed);
                if (!hidden) {
                    return hidden;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SubtitleWidget::SetLine(ObjectRegistry& objects, SubtitleType type,
                                     const Text& text) noexcept {
    const usize lane = static_cast<usize>(type);
    if (lane >= SubtitleTypeCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto initialized = Initialize(objects); !initialized) {
        return initialized;
    }

    const auto access = objects.OwnerAccess();
    bool show = !text.IsEmpty();
    if (texts_[lane].IsNull()) {
        // 글자 칸이 없으면 배경만 남지 않게 접어 둔다(UE와 같다).
        show = false;
    } else {
        auto label = objects.ResolveForWrite<ui::TextLabelWidget>(access, texts_[lane]);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        ui::TextLabelWidget& line = *label.Value().Get().Value();
        if (show) {
            if (auto set = line.SetText(text); !set) {
                return set;
            }
        }

        if (auto visible = line.SetVisibility(show ? ui::WidgetVisibility::HitTestInvisible
                                                   : ui::WidgetVisibility::Collapsed);
            !visible) {
            return visible;
        }
    }

    if (!borders_[lane].IsNull()) {
        auto frame = objects.ResolveForWrite<ui::BorderWidget>(access, borders_[lane]);
        if (!frame) {
            return Result<void>::Failure(frame.Error());
        }

        if (auto visible = frame.Value().Get().Value()->SetVisibility(
                show ? ui::WidgetVisibility::HitTestInvisible : ui::WidgetVisibility::Collapsed);
            !visible) {
            return visible;
        }
    }

    shown_[lane] = show;
    OnLineChanged(objects, type, text);
    return Result<void>::Success();
}

bool SubtitleWidget::IsLineShown(SubtitleType type) const noexcept {
    const usize lane = static_cast<usize>(type);
    return lane < SubtitleTypeCount && shown_[lane];
}

void SubtitleWidget::OnLineChanged(ObjectRegistry&, SubtitleType, const Text&) noexcept {
}

} // namespace rocks
