#include "GameUiMoreRows.h"

#include "GameUiParts.h"

#include <Curves/CurveTypes.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <SubtitleUi/SubtitleWidget.generated.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiScreens/HardwareVisibilityWidget.generated.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui::gallery {

namespace {

// 장치 단추 글자와 장치별 안내 글이다(ScreenInputDevice 순서 — mask bit 1·2·4).
constexpr StringView DeviceNames[ScreenInputDeviceCount] = {"Keyboard & Mouse", "Gamepad", "Touch"};
constexpr TextLiteral DeviceHints[ScreenInputDeviceCount] = {
    Loc("Gallery.GameUi.MouseHint", "Click to continue"),
    Loc("Gallery.GameUi.GamepadHint", "Press A to continue"),
    Loc("Gallery.GameUi.TouchHint", "Tap to continue")};
constexpr StringView DeviceHintNames[ScreenInputDeviceCount] = {"MouseHint", "GamepadHint",
                                                                "TouchHint"};
// 객체 목록 칸·행 높이와 처음 항목 수다.
constexpr Vec2 ObjectListSize{200, 110};
constexpr float ObjectListRowHeight = 22.0f;
constexpr uint32 ObjectListInitialItems = 8;
// 값 바인딩 진행 막대·슬라이더 칸이다.
constexpr Vec2 BoundBarSize{200, 16};
constexpr Vec2 ModelSliderSize{160, 20};
// 애니메이션 칸이다(값은 GameUiMoreRows.h).
constexpr Vec2 AnimationPanelSize{200, 40};
// 자막 견본 칸이다(기본 화면 여백 48이 들어가고, 자막의 최대 줄 폭 960보다 좁다 — 좁은 화면의 자동
// 줄바꿈이 보인다).
constexpr Vec2 SubtitlePanelSize{880, 280};

// 목록 항목 객체(글자 위젯) 하나를 더한다. reveal이면 고르고 보이게 한다(목록 Element가 있을 때 —
// 만들기 전 고르기·스크롤은 NotReady다).
Result<void> AddListItem(GalleryContext& context, GameUiSample& sample, bool reveal) noexcept {
    GalleryWidgetHost& host = sample.host;
    StringBuilder<> name(context.allocator);
    StringBuilder<> text(context.allocator);
    const uint32 serial = ++sample.itemSerial;
    auto made = name.TryAppendFormat("Item{}", serial);
    if (made) {
        made = text.TryAppendFormat("Item {}", serial);
    }

    // 항목은 목록이 강하게 참조한다 — 만든 루트는 이 함수가 끝나면 놓는다(지운 항목은 회수된다).
    auto item = made ? MakeGameUiLabelRoot(host, name.View(), Text::FromValue(text.View()))
                     : Result<RootRef<Widget>>::Failure(made.Error());
    if (!item) {
        return Result<void>::Failure(item.Error());
    }

    const ObjectHandle handle = item.Value().Handle();
    return host.Edit<ListViewWidget>(sample.objectList, [&](ListViewWidget& list) noexcept {
        auto added = list.AddItem(host.Objects(), handle);
        if (!reveal) {
            return added;
        }

        if (added) {
            added = list.SetSelectedItem(handle);
        }

        if (added) {
            added = list.ScrollObjectIntoView(handle);
        }

        return added;
    });
}

// 입력 장치별 보이기(HardwareVisibilityWidget — UE CommonUI UCommonHardwareVisibilityBorder).
void AddDeviceRow(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                  BuildStatus& status) noexcept {
    GalleryWidgetHost& host = sample.host;
    ObjectRegistry& objects = host.Objects();
    auto state = SharedPtr<ScreenDeviceState>::TryMake(context.allocator, context.allocator,
                                                       ScreenInputDevice::KeyboardMouse);
    if (!status.Take(state, "Game UI device state")) {
        return;
    }

    sample.deviceState = state.Value();
    GameUiSample* self = &sample;
    SharedPtr<Element> parts[ScreenInputDeviceCount * 2];
    for (uint8 device = 0; device < ScreenInputDeviceCount; ++device) {
        auto hint =
            host.Construct(GeneratedType<HardwareVisibilityWidget>::Id(), DeviceHintNames[device]);
        StringBuilder<> labelName(context.allocator);
        auto named = labelName.TryAppendFormat("{}Text", DeviceHintNames[device]);
        auto label = hint && named
                         ? MakeGameUiLabel(host, labelName.View(), DeviceHints[device])
                         : Result<ObjectHandle>::Failure(!hint ? hint.Error() : named.Error());
        if (!status.Take(label, "Game UI device hint")) {
            return;
        }

        auto built = host.Edit<HardwareVisibilityWidget>(
            hint.Value(), [&](HardwareVisibilityWidget& visible) noexcept {
                auto set = visible.SetContent(objects, label.Value());
                if (set) {
                    set = visible.SetDeviceMask(static_cast<uint8>(1u << device));
                }

                if (set) {
                    set = visible.SetDeviceState(sample.deviceState);
                }

                return set;
            });
        auto element =
            built ? host.Take(hint.Value()) : Result<SharedPtr<Element>>::Failure(built.Error());
        auto button = MakeTextButton(context, DeviceNames[device]);
        if (!status.Take(element, "Game UI device hint element") || !status.Take(button)) {
            return;
        }

        sample.deviceHints[device] = element.Value();
        sample.deviceButtons[device] = button.Value();
        const auto chosen = static_cast<ScreenInputDevice>(device);
        sample.deviceButtons[device]->SetOnClicked(Delegate<void()>::CreateLambda(
            [self, chosen]() noexcept { self->deviceState->SetDevice(chosen); }));
        parts[device] = sample.deviceButtons[device];
        parts[ScreenInputDeviceCount + device] = sample.deviceHints[device];
    }

    rows.AddRow("Hardware Visibility", "HardwareVisibilityWidget + ScreenDeviceState::SetDevice",
                parts);
}

// 객체 목록(ListViewWidget + Object 항목 — UE UListView).
void AddObjectListRow(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                      BuildStatus& status) noexcept {
    GalleryWidgetHost& host = sample.host;
    ObjectRegistry& objects = host.Objects();
    GameUiSample* self = &sample;
    GalleryContext* ctx = &context;
    auto list = host.Construct(GeneratedType<ListViewWidget>::Id(), "ObjectList");
    if (!status.Take(list, "Game UI object list")) {
        return;
    }

    sample.objectList = list.Value();
    auto built = host.Edit<ListViewWidget>(sample.objectList, [&](ListViewWidget& view) noexcept {
        auto ready = view.SetRowHeight(ObjectListRowHeight);
        if (!ready) {
            return ready;
        }

        // 행은 글자 레이블이고, 묶을 때 항목 객체(글자 위젯)의 글자를 보인다.
        return view.UseObjectItems(
            objects,
            ListViewWidget::CreateEntry::CreateLambda(
                [ctx](Allocator&) noexcept -> Result<SharedPtr<Element>> {
                    auto label = MakeText(*ctx, {});
                    if (!label) {
                        return Result<SharedPtr<Element>>::Failure(label.Error());
                    }

                    return Result<SharedPtr<Element>>::Success(label.Value());
                }),
            ListViewWidget::BindEntry::CreateLambda(
                [self](Element& row, ObjectHandle item) noexcept {
                    // 항목 Text를 묶는다(번역·서식 Text도 — 창 언어가 바뀌면 행이 다시 푼다).
                    return self->host.Edit<TextLabelWidget>(
                        item, [&](TextLabelWidget& widget) noexcept {
                            return BindPlainLabel(StaticElementCast<TextLabel>(row),
                                                  self->host.Shaper(), widget.GetText(),
                                                  NormalFontSize);
                        });
                }));
    });
    for (uint32 i = 0; built && i < ObjectListInitialItems; ++i) {
        built = AddListItem(context, sample, false);
    }

    auto element =
        built ? host.Take(sample.objectList) : Result<SharedPtr<Element>>::Failure(built.Error());
    auto panel = element ? MakeGameUiPanel(context, element.Value(), ObjectListSize)
                         : Result<SharedPtr<Element>>::Failure(element.Error());
    auto add = MakeTextButton(context, "Add Item");
    auto remove = MakeTextButton(context, "Remove Last");
    auto bar = SharedPtr<CheckBox>::TryMake(context.allocator, context.allocator);
    auto barLabel = MakeText(context, "Show Scroll Bar");
    if (!status.Take(panel, "Game UI object list panel") || !status.Take(add) ||
        !status.Take(remove) || !status.Take(bar) || !status.Take(barLabel)) {
        return;
    }

    auto checked = bar.Value()->SetState(CheckState::Checked);
    if (checked) {
        checked = bar.Value()->TryAddChild(barLabel.Value());
    }

    if (!status.Take(checked, "Game UI object list scroll bar")) {
        return;
    }

    sample.addItem = add.Value();
    sample.removeItem = remove.Value();
    sample.listBar = bar.Value();
    sample.addItem->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
        WarnGameUiFailure(AddListItem(*ctx, *self, true), "add a list item");
    }));
    sample.removeItem->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        WarnGameUiFailure(
            self->host.Edit<ListViewWidget>(self->objectList,
                                            [self](ListViewWidget& list) noexcept {
                                                const Span<const ObjectHandle> items = list.Items();
                                                if (items.IsEmpty()) {
                                                    return Result<void>::Success();
                                                }

                                                return list.RemoveItem(self->host.Objects(),
                                                                       items[items.Size() - 1]);
                                            }),
            "remove a list item");
    }));
    // 목록 막대 보이기(38.6 11번 위젯 속성)다.
    sample.listBar->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([self](CheckState state) noexcept {
            WarnGameUiFailure(self->host.Edit<ListViewWidget>(
                                  self->objectList,
                                  [state](ListViewWidget& list) noexcept {
                                      list.SetShowScrollbar(state == CheckState::Checked);
                                      return Result<void>::Success();
                                  }),
                              "change the list scroll bar");
        }));
    const SharedPtr<Element> parts[] = {panel.Value(), sample.addItem, sample.removeItem,
                                        sample.listBar};
    rows.AddRow("Object List", "ListViewWidget::UseObjectItems", parts);
}

// 값 바인딩(WidgetFieldBindings — UE UMG MVVM): 모델(슬라이더 위젯의 "value")이 바뀌면 묶인
// 진행 막대가 따라온다.
void AddBindingRow(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                   BuildStatus& status) noexcept {
    GalleryWidgetHost& host = sample.host;
    GameUiSample* self = &sample;
    auto model = host.Construct(GeneratedType<SliderWidget>::Id(), "Model");
    auto progress = host.Construct(GeneratedType<ProgressBarWidget>::Id(), "BoundProgress");
    auto bindings = UniquePtr<WidgetFieldBindings>::TryMake(context.allocator, host.Objects());
    auto slider = SharedPtr<Slider>::TryMake(context.allocator, context.allocator);
    if (!status.Take(model, "Game UI model") || !status.Take(progress) || !status.Take(bindings) ||
        !status.Take(slider)) {
        return;
    }

    sample.model = model.Value();
    sample.boundProgress = progress.Value();
    sample.bindings = Move(bindings.Value());
    sample.modelSlider = slider.Value();
    auto bound = sample.bindings->Bind(sample.model, "value", sample.boundProgress,
                                       WidgetSetter(&ProgressBarWidget::SetValue));
    auto element = bound ? host.Take(sample.boundProgress)
                         : Result<SharedPtr<Element>>::Failure(bound.Error());
    auto bar = element ? Sized(context, element.Value(), BoundBarSize)
                       : Result<SharedPtr<Element>>::Failure(element.Error());
    auto sized = Sized(context, sample.modelSlider, ModelSliderSize);
    if (!status.Take(bar, "Game UI bound progress") || !status.Take(sized)) {
        return;
    }

    // 모델의 setter가 Notify 필드 통지를 낸다(40.1절) — 묶인 진행 막대가 따라온다.
    sample.modelSlider->SetOnChanged(
        Delegate<void(float)>::CreateLambda([self](float value) noexcept {
            WarnGameUiFailure(self->host.Edit<SliderWidget>(self->model,
                                                            [value](SliderWidget& slider) noexcept {
                                                                return slider.SetValue(value);
                                                            }),
                              "update the bound model");
        }));
    const SharedPtr<Element> parts[] = {sized.Value(), bar.Value()};
    rows.AddRow("Value Binding", "WidgetFieldBindings::Bind (Notify field)", parts);
}

// 애니메이션을 mode로 재생한다. 이전 재생은 StopAllAnimations로 끝낸다(핸들을 놓아도 UserWidget이
// 끝까지 소유한다 — UserWidgetAnimation.h). 새 재생 핸들은 self-test가 상태를 본다. 왕복은 다른
// 버튼을 누를 때까지 계속 오간다(loops 0 — 1회면 한 번 왕복하고 멈춰 왕복으로 보이지 않는다).
Result<void> PlayAnimation(GameUiSample& sample, WidgetAnimationMode mode) noexcept {
    GalleryWidgetHost& host = sample.host;
    return host.Edit<UserWidget>(sample.animated, [&](UserWidget& owner) noexcept {
        return host.Edit<WidgetAnimation>(
            sample.animation.Handle(), [&](WidgetAnimation& clip) noexcept {
                owner.StopAllAnimations();
                const uint32 loops = mode == WidgetAnimationMode::PingPong ? 0u : 1u;
                auto played =
                    owner.PlayAnimation(host.Objects(), clip, {.mode = mode, .loops = loops});
                if (!played) {
                    return Result<void>::Failure(played.Error());
                }

                sample.player = played.Value();
                return Result<void>::Success();
            });
    });
}

// UserWidget 애니메이션(UE UWidgetAnimation): 자기 불투명도와 글자 이동 트랙.
void AddAnimationRow(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                     BuildStatus& status) noexcept {
    GalleryWidgetHost& host = sample.host;
    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    GameUiSample* self = &sample;
    auto user = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    auto clip = objects.NewObject<WidgetAnimation>(access, GeneratedType<WidgetAnimation>::Id());
    if (!status.Take(user, "Game UI animated widget") || !status.Take(clip)) {
        return;
    }

    sample.animated = user.Value().Handle();
    sample.animation = Move(clip.Value());
    auto kept = host.Keep(Move(user.Value()));
    ObjectHandle tree{};
    if (kept) {
        kept = host.Edit<UserWidget>(sample.animated, [&](UserWidget& widget) noexcept {
            auto ready = widget.Initialize(objects);
            tree = widget.Tree();
            return ready;
        });
    }

    if (kept) {
        kept = host.ShareShaper(sample.animated);
    }

    Guid labelId{};
    if (kept) {
        kept = host.Edit<WidgetTree>(tree, [&](WidgetTree& widgets) noexcept {
            auto label =
                widgets.ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), "Animated");
            if (!label) {
                return Result<void>::Failure(label.Error());
            }

            sample.animatedLabel = label.Value().Handle();
            auto set = host.Edit<TextLabelWidget>(
                sample.animatedLabel, [&](TextLabelWidget& widget) noexcept {
                    labelId = widget.StableId();
                    return widget.SetText(Loc("Gallery.GameUi.Animated", "Animated"));
                });
            if (!set) {
                return set;
            }

            return widgets.SetRoot(objects, sample.animatedLabel);
        });
    }

    TangentCurve opacity(context.allocator);
    TangentCurve travel(context.allocator);
    // 키마다 실제 오류를 넘긴다.
    const auto key = [&kept](TangentCurve& curve, float time, float value) noexcept {
        if (!kept) {
            return;
        }

        auto added = curve.TryAddKey(time, value);
        if (!added) {
            kept = Result<void>::Failure(added.Error());
        }
    };
    key(opacity, 0, GameUiAnimationStartOpacity);
    key(opacity, GameUiAnimationSeconds, GameUiAnimationEndOpacity);
    key(travel, 0, 0);
    key(travel, GameUiAnimationSeconds, GameUiAnimationTravel);

    if (kept) {
        kept = host.Edit<WidgetAnimation>(
            sample.animation.Handle(), [&](WidgetAnimation& animation) noexcept {
                auto set = animation.SetDuration(GameUiAnimationSeconds);
                if (set) {
                    set = animation.SetTrack({}, WidgetAnimationChannel::Opacity, opacity);
                }

                if (set) {
                    set = animation.SetTrack(labelId, WidgetAnimationChannel::TranslationX, travel);
                }

                return set;
            });
    }

    auto element =
        kept ? host.Take(sample.animated) : Result<SharedPtr<Element>>::Failure(kept.Error());
    auto panel = element ? MakeGameUiPanel(context, element.Value(), AnimationPanelSize)
                         : Result<SharedPtr<Element>>::Failure(element.Error());
    auto forward = MakeTextButton(context, "Play");
    auto reverse = MakeTextButton(context, "Reverse");
    auto pingPong = MakeTextButton(context, "Ping Pong");
    if (!status.Take(panel, "Game UI animation panel") || !status.Take(forward) ||
        !status.Take(reverse) || !status.Take(pingPong)) {
        return;
    }

    sample.playForward = forward.Value();
    sample.playReverse = reverse.Value();
    sample.playPingPong = pingPong.Value();
    sample.playForward->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        WarnGameUiFailure(PlayAnimation(*self, WidgetAnimationMode::Forward), "play forward");
    }));
    sample.playReverse->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        WarnGameUiFailure(PlayAnimation(*self, WidgetAnimationMode::Reverse), "play in reverse");
    }));
    sample.playPingPong->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        WarnGameUiFailure(PlayAnimation(*self, WidgetAnimationMode::PingPong), "play ping pong");
    }));
    const SharedPtr<Element> parts[] = {panel.Value(), sample.playForward, sample.playReverse,
                                        sample.playPingPong};
    rows.AddRow("Widget Animation", "UserWidget::PlayAnimation", parts);
}

// 자막 화면(SubtitleWidget 기본 트리 — Docs/Design/AudioSystem 3.59.4절) 하나를 만들어 줄을 넣는다.
// 빈 글자는 그 종류를 접는다.
Result<SharedPtr<Element>> MakeSubtitlePanel(GalleryContext& context, GalleryWidgetHost& host,
                                             StringView name,
                                             const Text (&lines)[SubtitleTypeCount]) noexcept {
    using Output = Result<SharedPtr<Element>>;
    ObjectRegistry& objects = host.Objects();
    auto screen = host.Construct(GeneratedType<SubtitleWidget>::Id(), name);
    if (!screen) {
        return Output::Failure(screen.Error());
    }

    // 트리는 Initialize가 만든다. 글자를 넣기 전에 글꼴을 준다.
    auto ready = host.Edit<SubtitleWidget>(screen.Value(), [&](SubtitleWidget& widget) noexcept {
        return widget.Initialize(objects);
    });
    if (ready) {
        ready = host.ShareShaper(screen.Value());
    }

    if (!ready) {
        return Output::Failure(ready.Error());
    }

    auto filled = host.Edit<SubtitleWidget>(screen.Value(), [&](SubtitleWidget& widget) noexcept {
        auto set = Result<void>::Success();
        for (usize type = 0; type < SubtitleTypeCount && set; ++type) {
            set = widget.SetLine(objects, static_cast<SubtitleType>(type), lines[type]);
        }

        return set;
    });
    auto element = filled ? host.Take(screen.Value()) : Output::Failure(filled.Error());
    if (!element) {
        return element;
    }

    // 게임 화면처럼 크기가 정해진 칸에 넣는다(판의 크기는 최솟값이라 긴 줄이 판을 넓힌다).
    auto box = SharedPtr<SizeBox>::TryMake(context.allocator, context.allocator);
    if (!box) {
        return Output::Failure(box.Error());
    }

    auto sized = box.Value()->SetWidthOverride(SubtitlePanelSize.x);
    if (sized) {
        sized = box.Value()->SetHeightOverride(SubtitlePanelSize.y);
    }

    if (sized) {
        sized = box.Value()->TryAddChild(element.Value());
    }

    return sized ? MakeGameUiPanel(context, box.Value(), SubtitlePanelSize)
                 : Output::Failure(sized.Error());
}

// 자막 견본 셋이다: 세 종류를 함께 띄운 것, 칸보다 긴 대사가 줄바꿈하는 것, 한국어 대사.
void AddSubtitleRow(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                    BuildStatus& status) noexcept {
    const Text together[SubtitleTypeCount] = {
        Loc("Gallery.GameUi.SubtitleDialogue", "Mira: Did you hear that?"),
        Loc("Gallery.GameUi.SubtitleCaption", "[door creaks]"),
        Loc("Gallery.GameUi.SubtitleDescription", "Mira lifts her lantern.")};
    const Text wrapped[SubtitleTypeCount] = {
        Loc("Gallery.GameUi.SubtitleLong",
            "Mira: The bridge is out, so we take the river path and reach the mill before the "
            "storm does. Stay close and keep the lantern low."),
        Text(), Text()};
    const Text korean[SubtitleTypeCount] = {Text::FromValue(context.strings.Get("subtitle.hangul")),
                                            Text(), Text()};
    auto all = MakeSubtitlePanel(context, sample.host, "SubtitleTogether", together);
    auto wide = MakeSubtitlePanel(context, sample.host, "SubtitleWrapped", wrapped);
    auto hangul = MakeSubtitlePanel(context, sample.host, "SubtitleKorean", korean);
    if (!status.Take(all, "Game UI subtitles") || !status.Take(wide, "Game UI long subtitle") ||
        !status.Take(hangul, "Game UI Korean subtitle")) {
        return;
    }

    const SharedPtr<Element> allPart[] = {all.Value()};
    rows.AddRow("Subtitles", "SubtitleWidget::SetLine", allPart);
    const SharedPtr<Element> widePart[] = {wide.Value()};
    rows.AddRow("Long Subtitle", "SubtitleWidget::SetLine", widePart);
    const SharedPtr<Element> koreanPart[] = {hangul.Value()};
    rows.AddRow("Subtitle in Korean", "SubtitleWidget::SetLine", koreanPart);
}

} // namespace

void AddGameUiMoreRows(GalleryContext& context, GameUiSample& sample, GalleryGrid& rows,
                       BuildStatus& status) noexcept {
    AddDeviceRow(context, sample, rows, status);
    if (status.Ok()) {
        AddObjectListRow(context, sample, rows, status);
    }

    if (status.Ok()) {
        AddBindingRow(context, sample, rows, status);
    }

    if (status.Ok()) {
        AddAnimationRow(context, sample, rows, status);
    }

    if (status.Ok()) {
        AddSubtitleRow(context, sample, rows, status);
    }
}

} // namespace rocks::ui::gallery
