#include "WarningCapture.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/UiClockSource.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Animation/WidgetAnimationStats.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>

// UI 애니메이션 묶음 스케줄러·시계·사건 결합 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.1절 7항).
namespace rocks::ui {

namespace {

// UI 프레임 간격 상한(MaxFrameDeltaSeconds = 1/8초) 안의 프레임 간격이다.
constexpr double SchedulerFrame = 0.125;
constexpr float SchedulerTolerance = 1e-4f;

bool SchedulerNear(float value, float expected) noexcept {
    return math::Abs(value - expected) < SchedulerTolerance;
}

// 시험이 값을 정하는 UI 시계 소스다.
class SchedulerTestClock final : public UiClockSource {
public:
    double Seconds() const noexcept override {
        return seconds;
    }

    double seconds = 0;
};

// 시험용 사용자 tag다(Name 토큰 구조만 쓴다 — 비교는 pool을 보지 않는다).
Name SchedulerTag(uint64 id) noexcept {
    Name tag;
    tag.domain = 1;
    tag.id = id;
    tag.displayId = id;
    tag.kind = NameKind::Normal;
    return tag;
}

// 화면 하나(뿌리 UserWidget + Spacer 자식)를 Application에 붙인 장면이다. 프레임은 ManualClock으로
// 넘긴다.
struct SchedulerScene {
    explicit SchedulerScene(Allocator& allocator, uint32 registry) noexcept
        : allocator(allocator), types(allocator), modules(types, allocator),
          objects(allocator, types, {0x554953, registry}), access(objects.OwnerAccess()),
          scope(access), app(allocator) {
        app.SetClock(clock.Function());
    }

    ~SchedulerScene() noexcept {
        // 앱이 살아 있을 때 놓아야 해체 통지가 전달된다.
        screenElement.Reset();
        app.Shutdown();
    }

    // 화면을 만들어 붙이고 첫 프레임을 연다(그 뒤 건 타이머는 다음 프레임부터 시간이 흐른다).
    bool Build() noexcept {
        if (!RegisterWidgetTypes(modules)) {
            return false;
        }

        auto made = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        if (!made) {
            return false;
        }

        screenRef = Move(made.Value());
        auto owner = objects.ResolveForWrite<UserWidget>(access, screenRef.Handle());
        if (!owner || !owner.Value().Get().Value()->Initialize(objects)) {
            return false;
        }

        auto* screen = owner.Value().Get().Value();
        auto tree = objects.ResolveForWrite<WidgetTree>(access, screen->Tree());
        if (!tree) {
            return false;
        }

        auto* widgets = tree.Value().Get().Value();
        auto id = widgets->ConstructWidget(objects, GeneratedType<SpacerWidget>::Id(), "Moving");
        if (!id || !widgets->SetRoot(objects, id.Value().Handle())) {
            return false;
        }

        child = id.Value().Handle();
        auto element = screen->TakeElement(objects);
        if (!element) {
            return false;
        }

        screenElement = Move(element.Value());
        app.SetRoot(screenElement);
        return Step(0);
    }

    // 화면 요소를 새 Overlay 아래로 옮겨 앱 루트로 둔다(이전 부모에서는 뗀다).
    bool Wrap(const SharedPtr<Overlay>& wrapper, const SharedPtr<Overlay>& previous = {}) noexcept {
        if (previous && !previous->RemoveChild(*screenElement)) {
            return false;
        }

        if (!wrapper->TryAddChild(screenElement)) {
            return false;
        }

        app.SetRoot(wrapper);
        return true;
    }

    // 시계를 seconds 올리고 프레임 하나(시작·배치)를 돈다.
    bool Step(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return app.UpdatePaintCache(Geometry::Root({100, 80}, {}), 1).IsOk();
    }

    UserWidget* Screen() noexcept {
        auto owner = objects.ResolveForWrite<UserWidget>(access, screenRef.Handle());
        return owner ? owner.Value().Get().Value() : nullptr;
    }

    SpacerWidget* Child() noexcept {
        auto spacer = objects.ResolveForWrite<SpacerWidget>(access, child);
        return spacer ? spacer.Value().Get().Value() : nullptr;
    }

    // 한 채널을 0초 0에서 duration초 end까지 움직이는 클립을 만든다. target이 비면 뿌리다. 사건
    // 결합이 stable ID로 찾으므로 클립은 에셋(CreateAnimation)에서 만든다.
    WidgetAnimation*
    MakeClip(Guid target, WidgetAnimationChannel channel, float duration, float end,
             WidgetAnimationClock clipClock = WidgetAnimationClock::Real) noexcept {
        if (assetRef.Handle().IsNull()) {
            auto asset = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
            if (!asset) {
                return nullptr;
            }

            assetRef = Move(asset.Value());
        }

        auto asset = objects.ResolveForWrite<WidgetAsset>(access, assetRef.Handle());
        const char* const names[] = {"Clip0", "Clip1", "Clip2", "Clip3"};
        if (!asset || clips.Size() >= sizeof(names) / sizeof(names[0])) {
            return nullptr;
        }

        auto made = asset.Value().Get().Value()->CreateAnimation(objects, names[clips.Size()]);
        if (!made) {
            return nullptr;
        }

        auto clip = objects.ResolveForWrite<WidgetAnimation>(access, made.Value().Handle());
        if (!clip) {
            return nullptr;
        }

        auto* definition = clip.Value().Get().Value();
        TangentCurve curve(allocator);
        if (!curve.TryAddKey(0, 0) || !curve.TryAddKey(duration, end) ||
            !definition->SetTrack(target, channel, curve) || !definition->SetDuration(duration) ||
            !definition->SetClock(clipClock) || !clips.TryPushBack(Move(made.Value()))) {
            return nullptr;
        }

        return definition;
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    ObjectRegistry objects;
    ObjectAccessContext access;
    ObjectAccessScope scope;
    ManualClock clock;
    Application app;
    RootRef<UserWidget> screenRef;
    SharedPtr<Element> screenElement;
    ObjectHandle child{};
    RootRef<WidgetAsset> assetRef;
    Array<RootRef<WidgetAnimation>> clips{allocator};
};

} // namespace

// 재생 셋은 Application 하나의 프레임 타이머 하나로 한 묶음에 진행한다(1항). 먼저 끝난 재생의
// 끝 콜백은 같은 프레임의 다른 재생 값을 본다. 다 끝나면 타이머를 놓는다.
TEST(UiWidget_AnimationSchedulerBatchesPlayersInOneFrameTimer) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1601);
    REQUIRE(scene.Build());
    auto* child = scene.Child();
    REQUIRE(child);
    const Guid moving = child->StableId();
    auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 0.25f, 1);
    auto* slide = scene.MakeClip(moving, WidgetAnimationChannel::TranslationX, 0.5f, 40);
    auto* drop = scene.MakeClip(moving, WidgetAnimationChannel::TranslationY, 0.5f, 80);
    REQUIRE(fade && slide && drop);
    auto* screen = scene.Screen();
    REQUIRE(screen);
    CHECK(AnimationStats(scene.app).frameTimers == 0);

    float slideSeenAtFadeEnd = -1;
    WidgetAnimationPlayback fadeOptions;
    fadeOptions.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
        [&scene, &slideSeenAtFadeEnd](WidgetAnimationEnd) noexcept {
            auto* spacer = scene.Child();
            slideSeenAtFadeEnd = spacer ? spacer->GetRenderTransform().translation.x : -2;
        });
    auto fading = screen->PlayAnimation(scene.objects, *fade, Move(fadeOptions));
    auto sliding = screen->PlayAnimation(scene.objects, *slide, {});
    auto dropping = screen->PlayAnimation(scene.objects, *drop, {});
    REQUIRE(fading && sliding && dropping);
    const auto started = AnimationStats(scene.app);
    CHECK(started.frameTimers == 1);

    REQUIRE(scene.Step(SchedulerFrame));
    auto stats = AnimationStats(scene.app);
    CHECK(stats.batches == started.batches + 1);
    CHECK(stats.evaluations == started.evaluations + 3);
    CHECK(SchedulerNear(sliding.Value()->CurrentTime(), 0.125f));
    CHECK(SchedulerNear(child->GetRenderTransform().translation.y, 20));

    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(fading.Value()->Status() == WidgetAnimationStatus::Ended);
    // 0.25초 프레임의 slide 값(20)이 fade 끝 콜백 전에 이미 적용됐다.
    CHECK(SchedulerNear(slideSeenAtFadeEnd, 20));
    CHECK(AnimationStats(scene.app).frameTimers == 1);

    REQUIRE(scene.Step(SchedulerFrame));
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(sliding.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(dropping.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(AnimationStats(scene.app).frameTimers == 0);
}

// 안 보이는(Collapsed·Hidden) 재생 위젯은 진행하지 않고, 다시 보이면 그 자리에서 잇는다(1항).
TEST(UiWidget_AnimationSchedulerHoldsInvisibleWidgets) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1602);
    REQUIRE(scene.Build());
    auto* slide = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
    REQUIRE(slide);
    auto* screen = scene.Screen();
    REQUIRE(screen);
    auto playing = screen->PlayAnimation(scene.objects, *slide, {});
    REQUIRE(playing);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));

    REQUIRE(screen->SetVisibility(Visibility::Collapsed));
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));
    REQUIRE(screen->SetVisibility(Visibility::Hidden));
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));

    REQUIRE(screen->SetVisibility(Visibility::Visible));
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.25f));
    CHECK(playing.Value()->Status() == WidgetAnimationStatus::Playing);
}

// Game·GameUndilated 시계는 호스트가 단 소스의 증가분으로 진행한다(4항). 소스가 없으면 시작하지
// 못하고(NotReady·Warning), 재생 중 빠지면 Failed로 끝난다. Real은 프레임 간격 그대로다.
TEST(UiWidget_AnimationClocksFollowHostSources) {
    SystemAllocator allocator;
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    SchedulerScene scene(allocator, 1603);
    REQUIRE(scene.Build());
    auto* gameClip =
        scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1, WidgetAnimationClock::Game);
    auto* undilatedClip = scene.MakeClip({}, WidgetAnimationChannel::TranslationX, 1, 40,
                                         WidgetAnimationClock::GameUndilated);
    auto* realClip = scene.MakeClip({}, WidgetAnimationChannel::TranslationY, 1, 40);
    REQUIRE(gameClip && undilatedClip && realClip);
    auto* screen = scene.Screen();
    REQUIRE(screen);

    auto missing = screen->PlayAnimation(scene.objects, *gameClip, {});
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotReady);
    CHECK(warnings.UiWarnings() == 1);

    auto game = SharedPtr<SchedulerTestClock>::TryMake(allocator);
    auto undilated = SharedPtr<SchedulerTestClock>::TryMake(allocator);
    REQUIRE(game && undilated);
    REQUIRE(scene.app.SetClockSource(UiClock::Game, game.Value()));
    REQUIRE(scene.app.SetClockSource(UiClock::GameUndilated, undilated.Value()));
    CHECK(!scene.app.SetClockSource(UiClock::Real, game.Value()));

    WidgetAnimationEnd gameEnd = WidgetAnimationEnd::Finished;
    WidgetAnimationPlayback gameOptions;
    gameOptions.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
        [&gameEnd](WidgetAnimationEnd why) noexcept { gameEnd = why; });
    auto gamePlaying = screen->PlayAnimation(scene.objects, *gameClip, Move(gameOptions));
    auto undilatedPlaying = screen->PlayAnimation(scene.objects, *undilatedClip, {});
    auto realPlaying = screen->PlayAnimation(scene.objects, *realClip, {});
    REQUIRE(gamePlaying && undilatedPlaying && realPlaying);

    // 정상 속도: 소스가 프레임만큼 흐른다.
    game.Value()->seconds += 0.1;
    undilated.Value()->seconds += 0.1;
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(gamePlaying.Value()->CurrentTime(), 0.1f));
    CHECK(SchedulerNear(undilatedPlaying.Value()->CurrentTime(), 0.1f));
    CHECK(SchedulerNear(realPlaying.Value()->CurrentTime(), 0.125f));

    // 게임 pause: Game 소스는 멈추고 Real은 흐른다.
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(gamePlaying.Value()->CurrentTime(), 0.1f));
    CHECK(SchedulerNear(realPlaying.Value()->CurrentTime(), 0.25f));

    // time scale 0.5: Game은 절반, GameUndilated는 그대로 흐른다.
    game.Value()->seconds += 0.05;
    undilated.Value()->seconds += 0.1;
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(gamePlaying.Value()->CurrentTime(), 0.15f));
    CHECK(SchedulerNear(undilatedPlaying.Value()->CurrentTime(), 0.2f));

    // 거꾸로 가는 소스는 그 프레임을 진행하지 않고 Warning 한 번이다.
    game.Value()->seconds -= 1;
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(gamePlaying.Value()->CurrentTime(), 0.15f));
    CHECK(warnings.UiWarnings() == 2);

    // 재생 중 소스가 빠지면 Failed로 끝난다.
    REQUIRE(scene.app.SetClockSource(UiClock::Game, {}));
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(gamePlaying.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(gameEnd == WidgetAnimationEnd::Failed);
    CHECK(undilatedPlaying.Value()->Status() == WidgetAnimationStatus::Playing);
}

// 사건 결합은 Started·Finished를 사용자 tag로 가려 부른다(5항). Stop은 Finished를 한 번 부르고,
// tag가 다른 결합은 부르지 않으며, 푼 결합은 다시 불리지 않는다.
TEST(UiWidget_AnimationEventBindingsMatchUserTags) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1604);
    REQUIRE(scene.Build());
    auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
    REQUIRE(fade);
    auto* screen = scene.Screen();
    REQUIRE(screen);
    const Guid clip = fade->StableId();
    const Name intro = SchedulerTag(1);
    const Name outro = SchedulerTag(2);
    uint32 anyFinished = 0, introStarted = 0, outroFinished = 0;
    auto counting = [](uint32& counter) noexcept {
        return Delegate<void()>::CreateLambda([&counter]() noexcept { ++counter; });
    };
    auto any = screen->BindToAnimationEvent(scene.objects, clip, WidgetAnimationEvent::Finished,
                                            counting(anyFinished));
    auto started = screen->BindToAnimationEvent(scene.objects, clip, WidgetAnimationEvent::Started,
                                                counting(introStarted), intro);
    auto other = screen->BindToAnimationEvent(scene.objects, clip, WidgetAnimationEvent::Finished,
                                              counting(outroFinished), outro);
    REQUIRE(any && started && other);
    CHECK(any.Value() != started.Value());
    auto invalid = screen->BindToAnimationEvent(scene.objects, {}, WidgetAnimationEvent::Started,
                                                counting(introStarted));
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);

    WidgetAnimationPlayback options;
    options.userTag = intro;
    auto playing = screen->PlayAnimation(scene.objects, *fade, Move(options));
    REQUIRE(playing);
    CHECK(playing.Value()->UserTag() == intro);
    CHECK(introStarted == 1 && anyFinished == 0);
    playing.Value()->Stop();
    CHECK(anyFinished == 1 && outroFinished == 0);
    playing.Value()->Stop();
    CHECK(anyFinished == 1);

    // 끝까지 간 재생도 Finished를 한 번 부른다. tag를 바꾸면 그 tag 결합이 불린다.
    auto again = screen->PlayAnimation(scene.objects, *fade, {});
    REQUIRE(again);
    again.Value()->SetUserTag(outro);
    for (uint32 frame = 0; frame < 9; ++frame) {
        REQUIRE(scene.Step(SchedulerFrame));
    }

    CHECK(again.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(anyFinished == 2 && outroFinished == 1 && introStarted == 1);

    REQUIRE(screen->UnbindFromAnimationEvent(any.Value()));
    CHECK(screen->UnbindFromAnimationEvent(any.Value()).Error() == ErrorCode::NotFound);
    screen->UnbindAllFromAnimation(clip);
    auto last = screen->PlayAnimation(scene.objects, *fade, {.userTag = intro});
    REQUIRE(last);
    last.Value()->Stop();
    CHECK(anyFinished == 2 && outroFinished == 1 && introStarted == 1);
}

// 앱 루트가 옛 루트를 담지 않는 새 루트로 바뀌어도 평가기 타이머가 새 루트로 옮겨 재생이 계속
// 간다(2항 — OnRootChanged). 루트가 비면 타이머를 놓고 다시 붙으면 건다.
TEST(UiWidget_AnimationSchedulerFollowsRootChange) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1606);
    REQUIRE(scene.Build());
    auto first = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto second = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(first && second);
    REQUIRE(scene.Wrap(first.Value()));
    REQUIRE(scene.Step(0));
    auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
    auto* screen = scene.Screen();
    REQUIRE(fade && screen);
    auto playing = screen->PlayAnimation(scene.objects, *fade, {});
    REQUIRE(playing);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));

    REQUIRE(scene.Wrap(second.Value(), first.Value()));
    CHECK(AnimationStats(scene.app).frameTimers == 1);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.25f));

    scene.app.SetRoot({});
    CHECK(AnimationStats(scene.app).frameTimers == 0);
    scene.app.SetRoot(second.Value());
    CHECK(AnimationStats(scene.app).frameTimers == 1);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.375f));
}

// 재생 위젯이 다른 창의 트리로 옮겨 가면 재생도 그 창의 평가기로 넘어가 그 자리에서 잇는다(1항 —
// 재생 중인 탭을 떼었을 때). 옛 창이 다음 프레임 전에 닫혀도 끊기지 않는다.
TEST(UiWidget_AnimationSchedulerFollowsWidgetToAnotherApplication) {
    SystemAllocator allocator;
    ManualClock otherClock(50);
    for (const bool closed : {false, true}) {
        SchedulerScene scene(allocator, closed ? 1609 : 1608);
        // 옮겨 온 위젯의 해체 통지를 이 앱이 가지므로 scene의 Registry보다 먼저 사라져야 한다.
        Application other(allocator);
        other.SetClock(otherClock.Function());
        REQUIRE(scene.Build());
        auto from = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto to = SharedPtr<Overlay>::TryMake(allocator, allocator);
        REQUIRE(from && to);
        REQUIRE(scene.Wrap(from.Value()));
        other.SetRoot(to.Value());
        REQUIRE(scene.Step(0));
        auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
        auto* screen = scene.Screen();
        REQUIRE(fade && screen);
        auto playing = screen->PlayAnimation(scene.objects, *fade, {});
        REQUIRE(playing);
        REQUIRE(scene.Step(SchedulerFrame));
        CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));

        REQUIRE(from.Value()->RemoveChild(*scene.screenElement));
        REQUIRE(to.Value()->TryAddChild(scene.screenElement));
        if (closed) {
            scene.app.Shutdown();
        } else {
            REQUIRE(scene.Step(SchedulerFrame));
        }

        CHECK(playing.Value()->Status() == WidgetAnimationStatus::Playing);
        CHECK(AnimationStats(scene.app).frameTimers == 0);
        CHECK(AnimationStats(other).frameTimers == 1);
        CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));
        const auto step = [&other, &otherClock](double seconds) noexcept {
            otherClock.Advance(seconds);
            other.BeginFrame();
            return other.UpdatePaintCache(Geometry::Root({100, 80}, {}), 1).IsOk();
        };
        REQUIRE(step(0));
        CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));
        REQUIRE(step(SchedulerFrame));
        CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.25f));
        other.Shutdown();
        CHECK(playing.Value()->Status() == WidgetAnimationStatus::Ended);
    }
}

// 숨은(Collapsed·Hidden) 조상 아래 재생 위젯도 진행하지 않는다(1항 — UE는 숨은 조상 아래를 tick하지
// 않는다).
TEST(UiWidget_AnimationSchedulerHoldsUnderHiddenAncestor) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1607);
    REQUIRE(scene.Build());
    auto wrapper = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(wrapper);
    REQUIRE(scene.Wrap(wrapper.Value()));
    REQUIRE(scene.Step(0));
    auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
    auto* screen = scene.Screen();
    REQUIRE(fade && screen);
    auto playing = screen->PlayAnimation(scene.objects, *fade, {});
    REQUIRE(playing);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));

    wrapper.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));
    wrapper.Value()->SetVisibility(Visibility::Hidden);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.125f));
    wrapper.Value()->SetVisibility(Visibility::Visible);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(playing.Value()->CurrentTime(), 0.25f));
}

// onStarted 안에서 멈춰도 Started 결합이 Finished 결합보다 먼저 한 번씩 불린다(5항).
TEST(UiWidget_AnimationStartedBindingPrecedesStopInOnStarted) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1608);
    REQUIRE(scene.Build());
    auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
    auto* screen = scene.Screen();
    REQUIRE(fade && screen);
    // 알림 순서 기록이다(1 = Started, 2 = Finished).
    uint32 order[4]{};
    uint32 count = 0;
    const auto record = [&order, &count](uint32 event) noexcept {
        return Delegate<void()>::CreateLambda([&order, &count, event]() noexcept {
            if (count < 4) {
                order[count] = event;
            }

            ++count;
        });
    };
    REQUIRE(screen->BindToAnimationEvent(scene.objects, fade->StableId(),
                                         WidgetAnimationEvent::Started, record(1)));
    REQUIRE(screen->BindToAnimationEvent(scene.objects, fade->StableId(),
                                         WidgetAnimationEvent::Finished, record(2)));
    WidgetAnimationPlayback options;
    options.onStarted =
        Delegate<void()>::CreateLambda([screen]() noexcept { screen->StopAllAnimations(); });
    auto playing = screen->PlayAnimation(scene.objects, *fade, Move(options));
    REQUIRE(playing);
    CHECK(playing.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(count == 2 && order[0] == 1 && order[1] == 2);
}

// 위젯 해체(Destruct)와 Application 종료는 콜백 없이 재생을 끊는다(3항·2항). restoreState면 값을
// 되돌린다.
TEST(UiWidget_AnimationCancelOnDestructAndShutdownSkipsCallbacks) {
    SystemAllocator allocator;
    SchedulerScene scene(allocator, 1605);
    REQUIRE(scene.Build());
    auto* fade = scene.MakeClip({}, WidgetAnimationChannel::Opacity, 1, 1);
    REQUIRE(fade);
    auto* screen = scene.Screen();
    REQUIRE(screen);
    uint32 callbacks = 0;
    REQUIRE(screen->BindToAnimationEvent(
        scene.objects, fade->StableId(), WidgetAnimationEvent::Finished,
        Delegate<void()>::CreateLambda([&callbacks]() noexcept { ++callbacks; })));
    auto playback = [&callbacks]() noexcept {
        WidgetAnimationPlayback options;
        options.restoreState = true;
        options.onEnded = Delegate<void(WidgetAnimationEnd)>::CreateLambda(
            [&callbacks](WidgetAnimationEnd) noexcept { ++callbacks; });
        return options;
    };

    REQUIRE(screen->SetRenderOpacity(0.75f));
    auto playing = screen->PlayAnimation(scene.objects, *fade, playback());
    REQUIRE(playing);
    REQUIRE(scene.Step(SchedulerFrame));
    CHECK(SchedulerNear(screen->GetRenderOpacity(), 0.125f));
    screen->ReleaseElements();
    CHECK(playing.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(callbacks == 0);
    CHECK(screen->GetRenderOpacity() == 0.75f);

    auto element = screen->TakeElement(scene.objects);
    REQUIRE(element);
    scene.app.SetRoot(element.Value());
    auto again = screen->PlayAnimation(scene.objects, *fade, playback());
    REQUIRE(again);
    CHECK(AnimationStats(scene.app).frameTimers == 1);
    scene.app.Shutdown();
    CHECK(again.Value()->Status() == WidgetAnimationStatus::Ended);
    CHECK(callbacks == 0);
    CHECK(AnimationStats(scene.app).frameTimers == 0);
    // 종료 뒤 재생은 붙일 곳이 없어 시작하지 못한다.
    auto late = screen->PlayAnimation(scene.objects, *fade, {});
    CHECK(!late);
}

} // namespace rocks::ui
