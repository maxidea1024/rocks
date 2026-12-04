#include "GameUiPage.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Layout/Frame.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenTabListWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Layout/SafeZoneWidget.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>
#include <UiWidget/Lists/CarouselNavBarWidget.generated.h>
#include <UiWidget/Lists/CarouselWidget.generated.h>
#include <UiWidget/Lists/DynamicEntryBoxWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui::gallery {

namespace {

// 견본 칸 크기다(화면 칸·페이지 칸·원형 상자·safe zone).
constexpr Vec2 GameUiScreenSize{240, 72};
constexpr Vec2 GameUiPageSize{200, 48};
constexpr Vec2 GameUiEntryBoxSize{200, 200};
constexpr Vec2 GameUiSafeZoneSize{240, 110};
constexpr Vec2 GameUiSliderSize{160, 20};
// 캐러셀 페이지 수와 자동 넘김 간격(초)이다.
constexpr uint32 GameUiCarouselPages = 4;
constexpr float GameUiAutoScrollSeconds = 2.0f;
// 처음 원형 상자 항목 수다.
constexpr uint32 GameUiInitialEntries = 6;
// safe zone 흉내 inset 최대(논리 픽셀)다.
constexpr float GameUiMaxInset = 48.0f;
// 견본 줄 묶음 수(넓은 행 — 한 묶음)와 화면 견본의 플레이어 번호다.
constexpr uint32 GameUiGridBands = 1;
constexpr uint32 GameUiPlayer = 0;
// 원형 상자 배치 콤보다(UE EDynamicBoxType 넷).
constexpr const char* EntryBoxTypeNames[] = {"Vertical", "Horizontal", "Wrap", "Radial"};
constexpr DynamicBoxType EntryBoxTypes[] = {DynamicBoxType::Vertical, DynamicBoxType::Horizontal,
                                            DynamicBoxType::Wrap, DynamicBoxType::Radial};
constexpr int32 EntryBoxRadialIndex = 3;
// 탭 목록 견본 탭 이름이다.
constexpr StringView GameUiTabNames[] = {"Options", "Controls", "Audio"};

void WarnGameUiFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogUiDemo, "The Game UI tab could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

// 레이블 위젯을 만들고 글자를 준다.
Result<ObjectHandle> MakeLabelWidget(GalleryWidgetHost& host, StringView name,
                                     StringView text) noexcept {
    auto label = host.Construct(GeneratedType<TextLabelWidget>::Id(), name);
    if (!label) {
        return label;
    }

    auto set = host.Edit<TextLabelWidget>(label.Value(), [text](TextLabelWidget& widget) noexcept {
        return widget.SetText(Text::FromValue(text));
    });
    if (!set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    return label;
}

// 화면 견본 템플릿(controller Screen, 루트 제목 레이블)을 만든다.
Result<void> BuildScreenTemplate(GameUiSample& sample) noexcept {
    GalleryWidgetHost& host = sample.host;
    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto asset = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return host.Edit<WidgetAsset>(asset.Value().Handle(), [&](WidgetAsset& design) noexcept {
        design.SetController(ClassRef<UserWidget>::Of<Screen>());
        auto ready = design.Initialize(objects);
        if (!ready) {
            return ready;
        }

        ready = host.Edit<WidgetTree>(design.Tree(), [&](WidgetTree& tree) noexcept {
            auto title =
                tree.ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), "Title");
            if (!title) {
                return Result<void>::Failure(title.Error());
            }

            auto rooted = tree.SetRoot(objects, title.Value().Handle());
            if (!rooted) {
                return rooted;
            }

            return host.Edit<Widget>(title.Value().Handle(), [&](Widget& widget) noexcept {
                sample.screenTitleId = widget.StableId();
                return Result<void>::Success();
            });
        });
        if (!ready) {
            return ready;
        }

        auto compiled = design.Compile(objects, host.GetAllocator());
        if (!compiled) {
            return Result<void>::Failure(compiled.Error());
        }

        sample.screenTemplate = Move(compiled.Value());
        return Result<void>::Success();
    });
}

// 템플릿 화면 하나를 만들어 제목을 주고 container에 넣는다.
Result<void> AddScreen(GameUiSample& sample, ScreenContainer& container,
                       StringView title) noexcept {
    GalleryWidgetHost& host = sample.host;
    ObjectRegistry& objects = host.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    auto instance = sample.screenTemplate.Instantiate(objects);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    const ObjectHandle screen = instance.Value().Handle();
    auto ready = host.ShareShaper(screen);
    ObjectHandle tree{};
    if (ready) {
        ready = host.Edit<UserWidget>(screen, [&tree](UserWidget& widget) noexcept {
            tree = widget.Tree();
            return Result<void>::Success();
        });
    }

    ObjectHandle label{};
    if (ready) {
        ready = host.Edit<WidgetTree>(tree, [&](WidgetTree& widgets) noexcept {
            auto found = widgets.FindWidget(objects, sample.screenTitleId);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            label = found.Value();
            return Result<void>::Success();
        });
    }

    if (ready) {
        ready = host.Edit<TextLabelWidget>(label, [title](TextLabelWidget& widget) noexcept {
            return widget.SetText(Text::FromValue(title));
        });
    }

    // 컨테이너는 핸들만 쥐므로 먼저 붙잡고 넣는다(넣기에 실패하면 놓는다).
    if (ready) {
        ready = host.Keep(Move(instance.Value()));
    }

    if (ready) {
        ready = container.AddScreen(screen);
        if (!ready) {
            host.Release(screen);
        }
    }

    return ready;
}

// container에서 빠진 화면(Back·Dismiss)의 붙잡음을 놓는다.
void ReleaseRemovedScreen(GameUiSample& sample, const ScreenContainer& container,
                          ObjectHandle screen) noexcept {
    if (screen == ObjectHandle{}) {
        return;
    }

    for (usize i = 0; i < container.ScreenCount(); ++i) {
        if (container.ScreenAt(i) == screen) {
            return;
        }
    }

    sample.host.Release(screen);
}

// 화면 수 상태 글자다.
void UpdateScreenStatus(GalleryContext& context, TextLabel& label,
                        const ScreenContainer& container) noexcept {
    StringBuilder<> text(context.allocator);
    auto formatted = text.TryAppendFormat("Screens: {}", container.ScreenCount());
    if (formatted) {
        formatted = context.text.SetText(label, text.View(), SmallFont);
    }

    WarnGameUiFailure(formatted, "update the screen count");
}

// 원형 상자에 항목 하나("#N" 레이블)를 더한다.
Result<void> AddEntry(GameUiSample& sample) noexcept {
    GalleryWidgetHost& host = sample.host;
    ObjectRegistry& objects = host.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    ObjectHandle entry{};
    auto made =
        host.Edit<DynamicEntryBoxWidget>(sample.entryBox, [&](DynamicEntryBoxWidget& box) noexcept {
            auto created = box.CreateEntry(objects, ClassRef<UserWidget>::Of<UserWidget>());
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            entry = created.Value();
            return Result<void>::Success();
        });
    ObjectHandle tree{};
    // 클래스로 만든 항목은 트리가 없다(템플릿 인스턴스가 아니다) — 처음이면 만든다.
    if (made) {
        made = host.Edit<UserWidget>(entry, [&](UserWidget& widget) noexcept {
            Result<void> ready = Result<void>::Success();
            if (widget.Tree() == ObjectHandle{}) {
                ready = widget.Initialize(objects);
            }

            tree = widget.Tree();
            return ready;
        });
    }

    if (made) {
        made = host.ShareShaper(entry);
    }

    // 이름 번호는 Clear 뒤에도 늘기만 한다(회수된 항목 트리에 예전 레이블 이름이 남는다).
    ++sample.entrySerial;
    StringBuilder<> text(host.GetAllocator());
    StringBuilder<> name(host.GetAllocator());
    if (made) {
        made = text.TryAppendFormat("#{}", sample.entries + 1);
    }

    if (made) {
        made = name.TryAppendFormat("Entry{}", sample.entrySerial);
    }

    // 다시 빌린 항목도 새 레이블로 루트를 바꾼다(앞 레이블은 트리에서 떨어진다).
    if (made) {
        made = host.Edit<WidgetTree>(tree, [&](WidgetTree& widgets) noexcept {
            // 다시 빌린 항목 트리에도 이름이 겹치지 않게 번호를 붙인 식별자("EntryN")다.
            auto label =
                widgets.ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), name.View());
            if (!label) {
                return Result<void>::Failure(label.Error());
            }

            auto set = host.Edit<TextLabelWidget>(
                label.Value().Handle(), [&text](TextLabelWidget& widget) noexcept {
                    return widget.SetText(Text::FromValue(text.View()));
                });
            if (!set) {
                return set;
            }

            auto rooted = widgets.SetRoot(objects, label.Value().Handle());
            if (!rooted) {
                return rooted;
            }

            // 레이블은 트리 루트 간선이 살린다(RootRef를 쌓지 않는다).
            return Result<void>::Success();
        });
    }

    if (made) {
        ++sample.entries;
    }

    return made;
}

// 오목 바탕 고정 크기 칸이다(위젯 견본 경계가 보이게).
Result<SharedPtr<Element>> Panel(GalleryContext& context, const SharedPtr<Element>& content,
                                 Vec2 size) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    auto built = frame.Value()->Construct({.content = content, .desiredSize = size});
    if (built) {
        built = frame.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(frame.Value());
}

} // namespace

Result<GameUiPage> BuildGameUiPage(GalleryContext& context, GalleryWidgetHost& host) noexcept {
    Allocator& allocator = context.allocator;
    auto made = SharedPtr<GameUiSample>::TryMake(allocator, host);
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, GameUiGridBands);
    if (!made || !grid) {
        return Result<GameUiPage>::Failure(!made ? made.Error() : grid.Error());
    }

    GameUiSample& sample = *made.Value();
    GameUiSample* self = made.Value().Get();
    GalleryContext* ctx = &context;
    GalleryGrid& rows = *grid.Value();
    BuildStatus status;
    ObjectRegistry& objects = host.Objects();
    ObjectAccessScope scope(objects.OwnerAccess());

    // 화면 스택·대기열(UiScreens ScreenStack·ScreenQueue — UE CommonUI
    // ActivatableWidgetStack·Queue).
    auto templated = BuildScreenTemplate(sample);
    if (status.Take(templated, "Game UI screen template")) {
        auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, GameUiPlayer);
        auto queue = SharedPtr<ScreenQueue>::TryMake(allocator, objects, GameUiPlayer);
        auto push = MakeTextButton(context, "Push", DefaultButtonStyle());
        auto back = MakeTextButton(context, "Back", DefaultButtonStyle());
        auto enqueue = MakeTextButton(context, "Enqueue", DefaultButtonStyle());
        auto dismiss = MakeTextButton(context, "Dismiss", DefaultButtonStyle());
        auto stackStatus = MakeText(context, {}, SmallFont, ColorRef::Specified(LabelColor));
        auto queueStatus = MakeText(context, {}, SmallFont, ColorRef::Specified(LabelColor));
        if (status.Take(stack, "Game UI stack") && status.Take(queue, "Game UI queue") &&
            status.Take(push) && status.Take(back) && status.Take(enqueue) &&
            status.Take(dismiss) && status.Take(stackStatus) && status.Take(queueStatus)) {
            sample.stack = stack.Value();
            sample.queue = queue.Value();
            sample.push = push.Value();
            sample.back = back.Value();
            sample.enqueue = enqueue.Value();
            sample.dismiss = dismiss.Value();
            sample.stackStatus = stackStatus.Value();
            sample.queueStatus = queueStatus.Value();
            sample.push->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
                StringBuilder<> title(ctx->allocator);
                auto added = title.TryAppendFormat("Screen {}", ++self->pushed);
                if (added) {
                    added = AddScreen(*self, *self->stack, title.View());
                }

                WarnGameUiFailure(added, "push a screen");
                UpdateScreenStatus(*ctx, *self->stackStatus, *self->stack);
            }));
            sample.back->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
                ObjectAccessScope access(self->host.Objects().OwnerAccess());
                const ObjectHandle top = self->stack->ActiveScreen();
                auto backed = self->stack->Back();
                WarnGameUiFailure(backed ? Result<void>::Success()
                                         : Result<void>::Failure(backed.Error()),
                                  "go back");
                ReleaseRemovedScreen(*self, *self->stack, top);
                UpdateScreenStatus(*ctx, *self->stackStatus, *self->stack);
            }));
            sample.enqueue->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
                StringBuilder<> title(ctx->allocator);
                auto added = title.TryAppendFormat("Notice {}", ++self->enqueued);
                if (added) {
                    added = AddScreen(*self, *self->queue, title.View());
                }

                WarnGameUiFailure(added, "enqueue a screen");
                UpdateScreenStatus(*ctx, *self->queueStatus, *self->queue);
            }));
            sample.dismiss->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
                ObjectAccessScope access(self->host.Objects().OwnerAccess());
                const ObjectHandle shown = self->queue->ActiveScreen();
                auto dismissed = self->queue->Back();
                WarnGameUiFailure(dismissed ? Result<void>::Success()
                                            : Result<void>::Failure(dismissed.Error()),
                                  "dismiss a screen");
                ReleaseRemovedScreen(*self, *self->queue, shown);
                UpdateScreenStatus(*ctx, *self->queueStatus, *self->queue);
            }));
            UpdateScreenStatus(context, *sample.stackStatus, *sample.stack);
            UpdateScreenStatus(context, *sample.queueStatus, *sample.queue);
            auto stackPanel = Panel(context, sample.stack, GameUiScreenSize);
            auto queuePanel = Panel(context, sample.queue, GameUiScreenSize);
            if (status.Take(stackPanel) && status.Take(queuePanel)) {
                const SharedPtr<Element> stackParts[] = {stackPanel.Value(), sample.push,
                                                         sample.back, sample.stackStatus};
                rows.AddRow("Screen Stack", "ScreenStack (Push / Back)", stackParts);
                const SharedPtr<Element> queueParts[] = {queuePanel.Value(), sample.enqueue,
                                                         sample.dismiss, sample.queueStatus};
                rows.AddRow("Screen Queue", "ScreenQueue (Enqueue / Dismiss)", queueParts);
            }
        }
    }

    // 탭 목록 + 페이지 전환(ScreenTabListWidget + WidgetSwitcherWidget — UE
    // CommonTabListWidgetBase).
    if (status.Ok()) {
        auto tabs = host.Construct(GeneratedType<ScreenTabListWidget>::Id(), "Tabs");
        auto pages = host.Construct(GeneratedType<WidgetSwitcherWidget>::Id(), "TabPages");
        if (status.Take(tabs, "Game UI tabs widget") &&
            status.Take(pages, "Game UI pages widget")) {
            sample.tabList = tabs.Value();
            sample.tabPages = pages.Value();
            Result<void> built = host.Edit<ScreenTabListWidget>(
                sample.tabList, [&](ScreenTabListWidget& list) noexcept {
                    auto linked = list.SetLinkedSwitcher(objects, sample.tabPages);
                    for (StringView name : GameUiTabNames) {
                        if (!linked) {
                            break;
                        }

                        StringBuilder<> body(allocator);
                        linked = body.TryAppendFormat("{} page", name);
                        auto page = linked ? MakeLabelWidget(host, name, body.View())
                                           : Result<ObjectHandle>::Failure(linked.Error());
                        auto id = host.Names().TryIntern(name);
                        if (!page || !id) {
                            linked = Result<void>::Failure(!page ? page.Error() : id.Error());
                            break;
                        }

                        linked = list.RegisterTab(objects, id.Value(), page.Value());
                    }

                    if (linked) {
                        linked = list.SetButtonFactory(
                            objects,
                            ScreenTabListWidget::ButtonFactory::CreateLambda(
                                [ctx, self](Name id) noexcept -> Result<SharedPtr<Button>> {
                                    // 이름 풀에서 같은 이름을 찾아 글자를 정한다.
                                    for (StringView name : GameUiTabNames) {
                                        auto known = self->host.Names().TryFind(name);
                                        if (known && known.Value() == id) {
                                            return MakeTextButton(*ctx, name, DefaultButtonStyle());
                                        }
                                    }

                                    return Result<SharedPtr<Button>>::Failure(ErrorCode::NotFound);
                                }));
                    }

                    return linked;
                });
            auto tabElement = built ? host.Take(sample.tabList)
                                    : Result<SharedPtr<Element>>::Failure(built.Error());
            auto pageElement = tabElement ? host.Take(sample.tabPages)
                                          : Result<SharedPtr<Element>>::Failure(tabElement.Error());
            auto pagePanel = pageElement ? Panel(context, pageElement.Value(), GameUiPageSize)
                                         : Result<SharedPtr<Element>>::Failure(pageElement.Error());
            if (status.Take(tabElement, "Game UI tab list") &&
                status.Take(pagePanel, "Game UI tab pages")) {
                sample.tabElement = tabElement.Value();
                const SharedPtr<Element> parts[] = {tabElement.Value(), pagePanel.Value()};
                rows.AddRow("Tab List", "ScreenTabListWidget + WidgetSwitcherWidget", parts);
            }
        }
    }

    // 캐러셀 + 점 막대(CarouselWidget + CarouselNavBarWidget — UE CommonWidgetCarousel).
    if (status.Ok()) {
        auto carousel = host.Construct(GeneratedType<CarouselWidget>::Id(), "Carousel");
        auto nav = host.Construct(GeneratedType<CarouselNavBarWidget>::Id(), "CarouselNav");
        if (status.Take(carousel, "Game UI carousel widget") &&
            status.Take(nav, "Game UI carousel nav")) {
            sample.carousel = carousel.Value();
            Result<void> built =
                host.Edit<CarouselWidget>(sample.carousel, [&](CarouselWidget& pages) noexcept {
                    Result<void> added = Result<void>::Success();
                    for (uint32 i = 0; added && i < GameUiCarouselPages; ++i) {
                        StringBuilder<> body(allocator);
                        StringBuilder<> name(allocator);
                        added = body.TryAppendFormat("Page {}", i + 1);
                        if (added) {
                            // 트리 안 위젯 이름은 고유한 식별자여야 한다("Page1").
                            added = name.TryAppendFormat("Page{}", i + 1);
                        }

                        auto page = added ? MakeLabelWidget(host, name.View(), body.View())
                                          : Result<ObjectHandle>::Failure(added.Error());
                        if (!page) {
                            return Result<void>::Failure(page.Error());
                        }

                        auto slot = pages.AddChild(objects, page.Value());
                        added =
                            slot ? Result<void>::Success() : Result<void>::Failure(slot.Error());
                    }

                    return added;
                });
            if (built) {
                built = host.Edit<CarouselNavBarWidget>(
                    nav.Value(), [&](CarouselNavBarWidget& bar) noexcept {
                        return bar.SetLinkedCarousel(objects, sample.carousel);
                    });
            }

            auto pagesElement = built ? host.Take(sample.carousel)
                                      : Result<SharedPtr<Element>>::Failure(built.Error());
            auto navElement = pagesElement
                                  ? host.Take(nav.Value())
                                  : Result<SharedPtr<Element>>::Failure(pagesElement.Error());
            auto pagesPanel = navElement ? Panel(context, pagesElement.Value(), GameUiPageSize)
                                         : Result<SharedPtr<Element>>::Failure(navElement.Error());
            auto previous = MakeTextButton(context, "Previous", DefaultButtonStyle());
            auto next = MakeTextButton(context, "Next", DefaultButtonStyle());
            auto autoCheck = SharedPtr<CheckBox>::TryMake(allocator, allocator);
            auto autoLabel = MakeText(context, "Auto Scroll");
            if (autoCheck && autoLabel) {
                auto labeled = autoCheck.Value()->TryAddChild(autoLabel.Value());
                status.Take(labeled, "Game UI auto scroll label");
            }

            if (status.Take(pagesPanel, "Game UI carousel") && status.Take(previous) &&
                status.Take(next) && status.Take(autoCheck) && status.Take(autoLabel)) {
                sample.previousPage = previous.Value();
                sample.nextPage = next.Value();
                sample.autoScroll = autoCheck.Value();
                sample.previousPage->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
                    WarnGameUiFailure(
                        self->host.Edit<CarouselWidget>(
                            self->carousel,
                            [](CarouselWidget& pages) noexcept { return pages.PreviousPage(); }),
                        "show the previous page");
                }));
                sample.nextPage->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
                    WarnGameUiFailure(
                        self->host.Edit<CarouselWidget>(
                            self->carousel,
                            [](CarouselWidget& pages) noexcept { return pages.NextPage(); }),
                        "show the next page");
                }));
                sample.autoScroll->SetOnChanged(
                    Delegate<void(CheckState)>::CreateLambda([self](CheckState state) noexcept {
                        WarnGameUiFailure(self->host.Edit<CarouselWidget>(
                                              self->carousel,
                                              [state](CarouselWidget& pages) noexcept {
                                                  if (state != CheckState::Checked) {
                                                      pages.EndAutoScrolling();
                                                      return Result<void>::Success();
                                                  }

                                                  return pages.BeginAutoScrolling(
                                                      GameUiAutoScrollSeconds);
                                              }),
                                          "change auto scrolling");
                    }));
                const SharedPtr<Element> parts[] = {pagesPanel.Value(), navElement.Value(),
                                                    sample.previousPage, sample.nextPage,
                                                    sample.autoScroll};
                rows.AddRow("Carousel", "CarouselWidget + CarouselNavBarWidget", parts);
            }
        }
    }

    // 원형 항목 상자(DynamicEntryBoxWidget Radial — UE UDynamicEntryBox EDynamicBoxType::Radial).
    if (status.Ok()) {
        auto box = host.Construct(GeneratedType<DynamicEntryBoxWidget>::Id(), "EntryBox");
        if (status.Take(box, "Game UI entry box")) {
            sample.entryBox = box.Value();
            Result<void> built = host.Edit<DynamicEntryBoxWidget>(
                sample.entryBox, [](DynamicEntryBoxWidget& entries) noexcept {
                    return entries.SetBoxType(DynamicBoxType::Radial);
                });
            for (uint32 i = 0; built && i < GameUiInitialEntries; ++i) {
                built = AddEntry(sample);
            }

            auto element = built ? host.Take(sample.entryBox)
                                 : Result<SharedPtr<Element>>::Failure(built.Error());
            auto panel = element ? Panel(context, element.Value(), GameUiEntryBoxSize)
                                 : Result<SharedPtr<Element>>::Failure(element.Error());
            auto add = MakeTextButton(context, "Add", DefaultButtonStyle());
            auto clear = MakeTextButton(context, "Clear", DefaultButtonStyle());
            // 배치 콤보(세로·가로·줄바꿈·원형)다.
            auto layout = SharedPtr<ComboBox>::TryMake(allocator, allocator);
            Result<void> layoutBuilt =
                layout ? Result<void>::Success() : Result<void>::Failure(layout.Error());
            if (layoutBuilt) {
                layoutBuilt = layout.Value()->Construct(
                    {.count = sizeof(EntryBoxTypeNames) / sizeof(EntryBoxTypeNames[0]),
                     .selected = EntryBoxRadialIndex,
                     .makeOption = ComboBox::MakeOption::CreateLambda(
                         [ctx](usize index, bool) noexcept -> Result<SharedPtr<Element>> {
                             auto text = MakeText(*ctx, EntryBoxTypeNames[index]);
                             if (!text) {
                                 return Result<SharedPtr<Element>>::Failure(text.Error());
                             }

                             return Result<SharedPtr<Element>>::Success(text.Value());
                         }),
                     .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
                         [self](int32 index, SelectionCause) noexcept {
                             if (index < 0) {
                                 return;
                             }

                             WarnGameUiFailure(
                                 self->host.Edit<DynamicEntryBoxWidget>(
                                     self->entryBox,
                                     [index](DynamicEntryBoxWidget& entries) noexcept {
                                         return entries.SetBoxType(EntryBoxTypes[index]);
                                     }),
                                 "change the entry layout");
                         })});
            }

            if (status.Take(panel, "Game UI entry panel") && status.Take(add) &&
                status.Take(clear) && status.Take(layoutBuilt, "Game UI entry layout")) {
                sample.entryLayout = layout.Value();
                sample.addEntry = add.Value();
                sample.clearEntries = clear.Value();
                sample.addEntry->SetOnClicked(Delegate<void()>::CreateLambda(
                    [self]() noexcept { WarnGameUiFailure(AddEntry(*self), "add an entry"); }));
                sample.clearEntries->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
                    self->entries = 0;
                    // 이름 번호(entrySerial)는 되돌리지 않는다.
                    WarnGameUiFailure(self->host.Edit<DynamicEntryBoxWidget>(
                                          self->entryBox,
                                          [self](DynamicEntryBoxWidget& entries) noexcept {
                                              return entries.ResetEntries(self->host.Objects());
                                          }),
                                      "clear the entries");
                }));
                const SharedPtr<Element> parts[] = {panel.Value(), sample.addEntry,
                                                    sample.clearEntries, sample.entryLayout};
                rows.AddRow("Dynamic Entry Box", "DynamicEntryBoxWidget::SetBoxType", parts);
            }
        }
    }

    // Safe zone(SafeZoneWidget — UE USafeZone): 흉내 inset으로 안쪽 내용이 비켜난다.
    if (status.Ok()) {
        auto zone = host.Construct(GeneratedType<SafeZoneWidget>::Id(), "SafeZone");
        auto content = zone ? MakeLabelWidget(host, "SafeContent", "Safe content")
                            : Result<ObjectHandle>::Failure(zone.Error());
        if (status.Take(zone, "Game UI safe zone") &&
            status.Take(content, "Game UI safe content")) {
            sample.safeZone = zone.Value();
            Result<void> built =
                host.Edit<SafeZoneWidget>(sample.safeZone, [&](SafeZoneWidget& safe) noexcept {
                    auto slot = safe.AddChild(objects, content.Value());
                    return slot ? Result<void>::Success() : Result<void>::Failure(slot.Error());
                });
            auto element = built ? host.Take(sample.safeZone)
                                 : Result<SharedPtr<Element>>::Failure(built.Error());
            auto inner = element ? host.Take(content.Value())
                                 : Result<SharedPtr<Element>>::Failure(element.Error());
            auto panel = inner ? Panel(context, element.Value(), GameUiSafeZoneSize)
                               : Result<SharedPtr<Element>>::Failure(inner.Error());
            auto slider = SharedPtr<Slider>::TryMake(allocator, allocator);
            if (status.Take(panel, "Game UI panel") && status.Take(slider)) {
                sample.safeZoneElement = element.Value();
                sample.safeContent = inner.Value();
                auto ranged = slider.Value()->SetRange(0, GameUiMaxInset);
                slider.Value()->SetOnChanged(
                    Delegate<void(float)>::CreateLambda([self](float inset) noexcept {
                        WarnGameUiFailure(
                            self->host.Edit<SafeZoneWidget>(self->safeZone,
                                                            [inset](SafeZoneWidget& safe) noexcept {
                                                                return safe.SetSafeInsets(Vec4{
                                                                    inset, inset, inset, inset});
                                                            }),
                            "change the safe zone");
                    }));
                auto sized = ranged ? Sized(context, slider.Value(), GameUiSliderSize)
                                    : Result<SharedPtr<Element>>::Failure(ranged.Error());
                if (status.Take(sized)) {
                    const SharedPtr<Element> parts[] = {panel.Value(), sized.Value()};
                    rows.AddRow("Safe Zone", "SafeZoneWidget::SetSafeInsets", parts);
                }
            }
        }
    }

    // 월드 위젯은 3D 장면이 필요해 따로 시험한다(16.2절 — SurfaceSelfTest의
    // VerifyWorldWidgetPlane).
    if (status.Ok()) {
        auto note = MakeText(context, "Needs a 3D scene - checked by UiDemo --surface-test",
                             NormalFont, ColorRef::Specified(LabelColor));
        if (status.Take(note)) {
            rows.AddRow("World Widgets", "WorldWidgetComponent", note.Value());
        }
    }

    if (!status.Ok()) {
        return Result<GameUiPage>::Failure(status.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<GameUiPage>::Failure(root.Error());
    }

    return Result<GameUiPage>::Success({made.Value(), Move(grid.Value()), root.Value()});
}

} // namespace rocks::ui::gallery
