#include "WarningCapture.h"
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiCore/Geometry.h>
#include <UiCore/ManualClock.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidgetTestFixtures/AnimationFixtureScreen.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>

// 애니메이션 이벤트 키와 에셋 사건 결합 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.3절 — UH2c). 컨트롤러 AnimationFixtureScreen의 함수는 trace 끝에 십진
// 자리를 붙인다(MarkA 1, MarkB 2, MarkC 3, Refuse 7, Halt 9). 시작·끝 콜백은 5·6을 붙인다.
namespace rocks::ui {

namespace {

using ui_widget_fixture::AnimationFixtureScreen;

constexpr int64 AnimationEventStartMark = 5;
constexpr int64 AnimationEventEndMark = 6;
constexpr int64 AnimationEventDigit = 10;
// UI 프레임 간격 상한(1/8초) 프레임으로 1.25초를 돈다.
constexpr double AnimationEventFrame = 0.125;
constexpr int32 AnimationEventFrames = 10;

// 컨트롤러 화면 하나(트리 root Spacer)를 Application에 붙인 재료다. asset이면 컨트롤러가
// AnimationFixtureScreen인 WidgetAsset(Compile 시험)이고, 아니면 바로 재생할 화면이다.
struct AnimationEventBench {
    explicit AnimationEventBench(bool asset = false) noexcept
        : names(allocator), types(allocator), registration(types, allocator), app(allocator),
          useAsset(asset) {
        app.SetClock(clock.Function());
    }

    ~AnimationEventBench() noexcept {
        // 화면의 해체 통지가 Registry가 살아 있을 때 전달되게 앱을 먼저 닫는다.
        if (objects) {
            const auto access = objects->OwnerAccess();
            ObjectAccessScope scope(access);
            app.Shutdown();
        }
    }

    bool Build() noexcept {
        if (!names.Initialize() || !RegisterWidgetTypes(registration) ||
            !generated::UiWidgetTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x554957, 4151}, options);
        if (!made) {
            return false;
        }

        objects = Move(made.Value());
        const auto access = objects->OwnerAccess();
        ObjectAccessScope scope(access);
        return useAsset ? BuildAsset() : BuildScreen();
    }

    bool BuildScreen() noexcept {
        const auto access = objects->OwnerAccess();
        auto created = objects->NewObject<AnimationFixtureScreen>(
            access, GeneratedType<AnimationFixtureScreen>::Id());
        if (!created) {
            return false;
        }

        auto borrowed =
            objects->ResolveForWrite<AnimationFixtureScreen>(access, created.Value().Handle());
        if (!borrowed || !borrowed.Value().Get().Value()->Initialize(*objects)) {
            return false;
        }

        screen = borrowed.Value().Get().Value();
        if (!AddRoot(screen->Tree())) {
            return false;
        }

        auto native = screen->TakeElement(*objects);
        if (!native) {
            return false;
        }

        app.SetRoot(native.Value());
        return true;
    }

    bool BuildAsset() noexcept {
        const auto access = objects->OwnerAccess();
        auto created = objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
        if (!created) {
            return false;
        }

        auto borrowed = objects->ResolveForWrite<WidgetAsset>(access, created.Value().Handle());
        if (!borrowed || !borrowed.Value().Get().Value()->Initialize(*objects)) {
            return false;
        }

        asset = borrowed.Value().Get().Value();
        asset->SetController(ClassRef<UserWidget>(GeneratedType<AnimationFixtureScreen>::Id()));
        return AddRoot(asset->Tree());
    }

    bool AddRoot(ObjectHandle treeHandle) noexcept {
        auto tree = objects->ResolveForWrite<WidgetTree>(objects->OwnerAccess(), treeHandle);
        if (!tree) {
            return false;
        }

        auto* design = tree.Value().Get().Value();
        auto box = design->ConstructWidget(*objects, GeneratedType<SpacerWidget>::Id(), "Box");
        return box && design->SetRoot(*objects, box.Value().Handle());
    }

    // 컨트롤러 함수 name의 id다(없으면 빈 값).
    Guid Function(StringView name) noexcept {
        auto found = types.FindFunctionByName(GeneratedType<AnimationFixtureScreen>::Id(), name);
        return found ? found.Value().Schema().id : Guid{};
    }

    Name Intern(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    WidgetAnimation* NewClip(float duration) noexcept {
        const auto access = objects->OwnerAccess();
        auto made =
            objects->NewObject<WidgetAnimation>(access, GeneratedType<WidgetAnimation>::Id());
        if (!made) {
            return nullptr;
        }

        auto clip = objects->ResolveForWrite<WidgetAnimation>(access, made.Value().Handle());
        if (!clip || !clip.Value().Get().Value()->SetDuration(duration)) {
            return nullptr;
        }

        return clip.Value().Get().Value();
    }

    WidgetAnimation* NewAssetClip(StringView name, float duration) noexcept {
        const auto access = objects->OwnerAccess();
        // CreateAnimation의 AddReference는 owner(에셋) Borrow를 쥔 호출자만 부를 수 있다.
        auto owner = objects->ResolveForWrite<WidgetAsset>(access, asset->Handle());
        if (!owner) {
            return nullptr;
        }

        auto made = asset->CreateAnimation(*objects, name);
        if (!made) {
            return nullptr;
        }

        auto clip = objects->ResolveForWrite<WidgetAnimation>(access, made.Value().Handle());
        if (!clip || !clip.Value().Get().Value()->SetDuration(duration)) {
            return nullptr;
        }

        return clip.Value().Get().Value();
    }

    // 시작·끝 콜백이 trace에 5·6을 붙이는 재생 설정이다.
    WidgetAnimationPlayback Marked() noexcept {
        WidgetAnimationPlayback options;
        AnimationFixtureScreen* target = screen;
        options.onStarted = Delegate<void()>::CreateLambda([target]() noexcept {
            target->trace = target->trace * AnimationEventDigit + AnimationEventStartMark;
        });
        options.onEnded =
            Delegate<void(WidgetAnimationEnd)>::CreateLambda([target](WidgetAnimationEnd) noexcept {
                target->trace = target->trace * AnimationEventDigit + AnimationEventEndMark;
            });
        return options;
    }

    Result<SharedPtr<UserWidgetAnimation>> Play(const WidgetAnimation& clip,
                                                WidgetAnimationPlayback options = {}) noexcept {
        return screen->PlayAnimation(*objects, clip, Move(options));
    }

    // 시계를 seconds 올리고 Application 프레임 하나(시작·배치 — 일괄 평가기)를 돈다.
    bool Step(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return app.UpdatePaintCache(Geometry::Root({100, 80}, {}), 1).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    TypeRegistry types;
    ModuleRegistration registration;
    UniquePtr<ObjectRegistry> objects;
    ManualClock clock;
    Application app;
    bool useAsset = false;
    WidgetAsset* asset = nullptr;
    AnimationFixtureScreen* screen = nullptr;
};

// 키 A@0·B@0.5·C@1(MarkA·MarkB·MarkC)인 1초 애니메이션이다.
WidgetAnimation* AnimationEventThreeKeys(AnimationEventBench& bench) noexcept {
    WidgetAnimation* clip = bench.NewClip(1);
    if (clip == nullptr || !clip->AddEventKey(0, bench.Function("MarkA")) ||
        !clip->AddEventKey(0.5f, bench.Function("MarkB")) ||
        !clip->AddEventKey(1, bench.Function("MarkC"))) {
        return nullptr;
    }

    return clip;
}

// 에셋 Compile이 RUI1019로 거절하는지다(사례마다 새 에셋). 키 사례는 clip "Probe"(1초)에 키를
// 넣고, 결합 사례는 binding을 넣는다. 대상 칸은 키면 애니메이션 stable ID, 결합이면
// binding.animation이다.
enum class AnimationEventProbe : uint8 {
    MissingKeyFunction,
    KeyFunctionWithParameter,
    KeyPastDuration,
    MissingBindingAnimation,
    BindingFunctionWithResult,
    ControllerWithoutFunction
};

bool AnimationEventCompileRejects(AnimationEventProbe probe, ErrorCode expected) noexcept {
    AnimationEventBench bench(true);
    if (!bench.Build()) {
        return false;
    }

    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewAssetClip("Probe", 1);
    if (clip == nullptr) {
        return false;
    }

    Guid expectedTarget = clip->StableId();
    WidgetAnimationEventBinding binding;
    binding.animation = clip->StableId();
    binding.event = WidgetAnimationEvent::Finished;
    binding.function = bench.Function("MarkA");
    bool added = true;
    switch (probe) {
    case AnimationEventProbe::MissingKeyFunction:
        added = static_cast<bool>(clip->AddEventKey(0.5f, Guid{7, 7}));
        break;
    case AnimationEventProbe::KeyFunctionWithParameter:
        added = static_cast<bool>(clip->AddEventKey(0.5f, bench.Function("Take")));
        break;
    case AnimationEventProbe::KeyPastDuration:
        added = clip->AddEventKey(1, bench.Function("MarkA")) && clip->SetDuration(0.5f);
        break;
    case AnimationEventProbe::MissingBindingAnimation:
        binding.animation = Guid{8, 8};
        expectedTarget = binding.animation;
        added = clip->AddEventKey(0.5f, bench.Function("MarkA")) &&
                bench.asset->AddAnimationEventBinding(binding);
        break;
    case AnimationEventProbe::BindingFunctionWithResult:
        binding.function = bench.Function("Count");
        added = clip->AddEventKey(0.5f, bench.Function("MarkA")) &&
                bench.asset->AddAnimationEventBinding(binding);
        break;
    case AnimationEventProbe::ControllerWithoutFunction:
        bench.asset->SetController(ClassRef<UserWidget>::Of<UserWidget>());
        added = static_cast<bool>(clip->AddEventKey(0.5f, bench.Function("MarkA")));
        break;
    }

    if (!added) {
        return false;
    }

    WidgetCompileDiagnostic diagnostic(bench.allocator);
    auto failed = bench.asset->Compile(*bench.objects, bench.allocator, nullptr, &diagnostic);
    return !failed && failed.Error() == expected &&
           diagnostic.code == WidgetCompileDiagnosticCode::AnimationEventInvalid &&
           diagnostic.widget == expectedTarget;
}

} // namespace

// 앞으로 재생: 시작 시각 키는 첫 평가에서 한 번, 뒤 키는 (이전, 지금]에서 한 번, 끝 시각 키는 끝에
// 닿을 때다. 프레임 순서는 Started → 키 → Finished다(53.6.3절 2항·5항).
TEST(UiWidget_AnimationEventKeysFireForwardInOrder) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    CHECK(clip->Tracks().IsEmpty());
    auto player = bench.Play(*clip, bench.Marked());
    REQUIRE(player);
    CHECK(bench.screen->trace == 51);
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(bench.screen->trace == 51);
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(bench.screen->trace == 512);
    REQUIRE(player.Value()->Advance(0.25));
    CHECK(bench.screen->trace == 512);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 51236);
    CHECK(player.Value()->Status() == WidgetAnimationStatus::Ended);
    bench.app.SetRoot({});
}

// 뒤로 재생은 [지금, 이전)이고 시간 내림차순이다.
TEST(UiWidget_AnimationEventKeysFireBackwardDescending) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    WidgetAnimationPlayback options = bench.Marked();
    options.mode = WidgetAnimationMode::Reverse;
    auto player = bench.Play(*clip, Move(options));
    REQUIRE(player);
    CHECK(bench.screen->trace == 53);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 532);
    REQUIRE(player.Value()->Advance(0.6));
    CHECK(bench.screen->trace == 53216);
    bench.app.SetRoot({});
}

// 왕복: 꺾임 시각(끝) 키는 꺾임 한 번에 한 번이고, 돌아오는 길의 키는 내림차순이다.
TEST(UiWidget_AnimationEventPingPongFiresTurnKeyOnce) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    WidgetAnimationPlayback options = bench.Marked();
    options.mode = WidgetAnimationMode::PingPong;
    auto player = bench.Play(*clip, Move(options));
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.75));
    CHECK(bench.screen->trace == 512);
    // 끝(1초)에서 꺾여 0.75초로 돌아온다: C 한 번.
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 5123);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 51232);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 5123216);
    bench.app.SetRoot({});
}

// 한 프레임에 반복을 건너면 처음 구간(끝까지)과 마지막 구간(시작부터)만 내고, 반복마다 시작 키를
// 다시 낸다.
TEST(UiWidget_AnimationEventLoopFiresFirstAndLastLegs) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    WidgetAnimationPlayback options = bench.Marked();
    options.loops = 3;
    auto player = bench.Play(*clip, Move(options));
    REQUIRE(player);
    // 0 → 2.6초: 첫 반복 (0, 1]의 B·C, 셋째 반복 [0, 0.6]의 A·B(둘째 반복은 건너뛴다).
    REQUIRE(player.Value()->Advance(2.6));
    CHECK(bench.screen->trace == 512312);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 51231236);
    bench.app.SetRoot({});
}

// seek는 키를 내지 않는다. 건너뛴 키는 나지 않고, seek 위치의 키는 다음 평가에서 한 번 난다.
TEST(UiWidget_AnimationEventSeekSkipsAndIncludesTarget) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    auto player = bench.Play(*clip);
    REQUIRE(player);
    CHECK(bench.screen->trace == 1);
    REQUIRE(player.Value()->Seek(0.75f));
    REQUIRE(player.Value()->Advance(0.1));
    CHECK(bench.screen->trace == 1);
    REQUIRE(player.Value()->Seek(0.5f));
    CHECK(bench.screen->trace == 1);
    REQUIRE(player.Value()->Advance(0.1));
    CHECK(bench.screen->trace == 12);
    REQUIRE(player.Value()->Advance(0.1));
    CHECK(bench.screen->trace == 12);
    bench.app.SetRoot({});
}

// 방향 플래그가 꺼진 방향의 키는 내지 않는다.
TEST(UiWidget_AnimationEventDirectionFlags) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    clip->SetEventDirections(false, true);
    CHECK(!clip->FiresEventsForward());
    CHECK(clip->FiresEventsBackward());
    auto forward = bench.Play(*clip);
    REQUIRE(forward);
    REQUIRE(forward.Value()->Advance(2));
    CHECK(bench.screen->trace == 0);
    WidgetAnimationPlayback options;
    options.mode = WidgetAnimationMode::Reverse;
    auto backward = bench.Play(*clip, Move(options));
    REQUIRE(backward);
    REQUIRE(backward.Value()->Advance(2));
    CHECK(bench.screen->trace == 321);
    bench.app.SetRoot({});
}

// 일시 정지·Stop·해체 취소 중에는 키가 나지 않는다.
TEST(UiWidget_AnimationEventSilentWhilePausedStoppedOrCancelled) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip(1);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->AddEventKey(0.25f, bench.Function("MarkA")));
    REQUIRE(clip->AddEventKey(0.5f, bench.Function("MarkB")));
    auto player = bench.Play(*clip);
    REQUIRE(player);
    REQUIRE(player.Value()->Pause());
    REQUIRE(player.Value()->Advance(0.3));
    CHECK(bench.screen->trace == 0);
    REQUIRE(player.Value()->Resume());
    REQUIRE(player.Value()->Advance(0.3));
    CHECK(bench.screen->trace == 1);
    player.Value()->Stop();
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 1);

    auto cancelled = bench.Play(*clip);
    REQUIRE(cancelled);
    bench.screen->CancelAllAnimations();
    REQUIRE(cancelled.Value()->Advance(1));
    CHECK(bench.screen->trace == 1);
    bench.app.SetRoot({});
}

// 키 함수가 자기 재생을 멈추면 그 재생의 남은 키는 버린다(같은 시각 키 포함).
TEST(UiWidget_AnimationEventKeyStoppingPlaybackDropsRemainingKeys) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip(1);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->AddEventKey(0.5f, bench.Function("Halt")));
    REQUIRE(clip->AddEventKey(0.5f, bench.Function("MarkB")));
    REQUIRE(clip->AddEventKey(0.75f, bench.Function("MarkC")));
    auto player = bench.Play(*clip, bench.Marked());
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.8));
    CHECK(bench.screen->trace == 596);
    CHECK(player.Value()->Status() == WidgetAnimationStatus::Ended);
    bench.app.SetRoot({});
}

// 함수 자신의 실패(Result)는 Warning이고 재생과 다음 키는 계속된다.
TEST(UiWidget_AnimationEventFunctionFailureWarnsAndContinues) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip(1);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->AddEventKey(0.25f, bench.Function("Refuse")));
    REQUIRE(clip->AddEventKey(0.5f, bench.Function("MarkA")));
    auto player = bench.Play(*clip);
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.6));
    CHECK(bench.screen->trace == 71);
    CHECK(player.Value()->Status() == WidgetAnimationStatus::Playing);
    CHECK(warnings.UiWarnings() == 1);
    player.Value()->Stop();
    bench.app.SetRoot({});
}

// 끝나는 프레임의 키가 재생 제어를 바꾸면(Seek·Pause) 그 프레임에 Finished를 내지 않는다 —
// Advance와 일괄 평가기 프레임 둘 다다.
TEST(UiWidget_AnimationEventKeyChangingControlSuppressesFinished) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* rewinding = bench.NewClip(1);
    REQUIRE(rewinding != nullptr);
    REQUIRE(rewinding->AddEventKey(1, bench.Function("Rewind")));
    auto player = bench.Play(*rewinding, bench.Marked());
    REQUIRE(player);
    bench.screen->held = player.Value().Get();
    REQUIRE(player.Value()->Advance(1.5));
    CHECK(bench.screen->trace == 58);
    CHECK(player.Value()->Status() == WidgetAnimationStatus::Playing);
    CHECK(player.Value()->CurrentTime() == 0);

    WidgetAnimation* holding = bench.NewClip(1);
    REQUIRE(holding != nullptr);
    REQUIRE(holding->AddEventKey(1, bench.Function("Hold")));
    bench.screen->trace = 0;
    auto paused = bench.Play(*holding, bench.Marked());
    REQUIRE(paused);
    bench.screen->held = paused.Value().Get();
    REQUIRE(paused.Value()->Advance(1.5));
    CHECK(bench.screen->trace == 54);
    CHECK(paused.Value()->Status() == WidgetAnimationStatus::Paused);
    REQUIRE(paused.Value()->Resume());
    // 이어 가면 끝 시각에 머물러 있으므로 다음 진행이 Finished를 낸다(키는 다시 나지 않는다).
    REQUIRE(paused.Value()->Advance(0.1));
    CHECK(bench.screen->trace == 546);
    CHECK(paused.Value()->Status() == WidgetAnimationStatus::Ended);

    // 일괄 평가기 프레임(간격 상한 1/8초): 키가 되감은 재생은 같은 프레임에 끝나지 않는다. 1.25초
    // 동안 키는 한 번(1초)이다.
    player.Value()->Stop();
    bench.screen->trace = 0;
    auto framed = bench.Play(*rewinding, bench.Marked());
    REQUIRE(framed);
    bench.screen->held = framed.Value().Get();
    REQUIRE(bench.Step(0));
    for (int32 frame = 0; frame < AnimationEventFrames; ++frame) {
        REQUIRE(bench.Step(AnimationEventFrame));
    }

    CHECK(bench.screen->trace == 58);
    CHECK(framed.Value()->Status() == WidgetAnimationStatus::Playing);
    bench.screen->held = nullptr;
    framed.Value()->Stop();
    bench.app.SetRoot({});
}

// 정방향 키가 꺼진 왕복은 돌아오는 구간에서 꺾임 시각 키를 낸다(앞 구간이 기록되지 않았으므로).
TEST(UiWidget_AnimationEventPingPongBackwardOnlyFiresTurnKey) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = AnimationEventThreeKeys(bench);
    REQUIRE(clip != nullptr);
    clip->SetEventDirections(false, true);
    WidgetAnimationPlayback options = bench.Marked();
    options.mode = WidgetAnimationMode::PingPong;
    auto player = bench.Play(*clip, Move(options));
    REQUIRE(player);
    REQUIRE(player.Value()->Advance(0.75));
    CHECK(bench.screen->trace == 5);
    // 끝(1초)에서 꺾여 0.75초로 돌아온다: 돌아오는 구간 [0.75, 1]의 C.
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 53);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 532);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(bench.screen->trace == 53216);
    bench.app.SetRoot({});
}

// 키 추가 규칙(시각 유한·0 이상, 함수 id 있음, 시간 순 정렬 — 같은 시각은 넣은 순서), 제거, 재생
// 시작 검사(없는 함수 NotFound, 매개변수·반환 값·Static InvalidArgument, 길이 밖 키
// InvalidArgument, 트랙도 키도 없음 InvalidArgument).
TEST(UiWidget_AnimationEventKeyRules) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewClip(1);
    REQUIRE(clip != nullptr);
    const Guid markA = bench.Function("MarkA");
    const Guid markB = bench.Function("MarkB");
    const Guid markC = bench.Function("MarkC");
    CHECK(clip->AddEventKey(-1, markA).Error() == ErrorCode::InvalidArgument);
    CHECK(clip->AddEventKey(platform::PlatformMath::QuietNaN<float>(), markA).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(clip->AddEventKey(0.5f, Guid{}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(clip->AddEventKey(1, markC));
    REQUIRE(clip->AddEventKey(0, markA));
    REQUIRE(clip->AddEventKey(0.5f, markB));
    REQUIRE(clip->AddEventKey(0.5f, markC));
    auto keys = clip->EventKeys();
    REQUIRE(keys.Size() == 4);
    CHECK(keys[0].time == 0 && keys[0].function == markA);
    CHECK(keys[1].time == 0.5f && keys[1].function == markB);
    CHECK(keys[2].time == 0.5f && keys[2].function == markC);
    CHECK(keys[3].time == 1 && keys[3].function == markC);
    CHECK(clip->RemoveEventKey(4).Error() == ErrorCode::InvalidArgument);
    REQUIRE(clip->RemoveEventKey(2));
    CHECK(clip->EventKeys().Size() == 3);

    struct Case {
        Guid function;
        ErrorCode error;
    };
    const Case cases[] = {
        {Guid{7, 7}, ErrorCode::NotFound},
        {bench.Function("Take"), ErrorCode::InvalidArgument},
        {bench.Function("Count"), ErrorCode::InvalidArgument},
        {bench.Function("Global"), ErrorCode::InvalidArgument},
    };
    for (const Case& entry : cases) {
        WidgetAnimation* probe = bench.NewClip(1);
        REQUIRE(probe != nullptr);
        REQUIRE(probe->AddEventKey(0.5f, entry.function));
        auto played = bench.Play(*probe);
        REQUIRE(!played);
        CHECK(played.Error() == entry.error);
    }

    WidgetAnimation* late = bench.NewClip(1);
    REQUIRE(late != nullptr);
    REQUIRE(late->AddEventKey(1, markA));
    REQUIRE(late->SetDuration(0.5f));
    auto lateResult = bench.Play(*late);
    REQUIRE(!lateResult);
    CHECK(lateResult.Error() == ErrorCode::InvalidArgument);

    WidgetAnimation* empty = bench.NewClip(1);
    REQUIRE(empty != nullptr);
    auto emptyResult = bench.Play(*empty);
    REQUIRE(!emptyResult);
    CHECK(emptyResult.Error() == ErrorCode::InvalidArgument);
    CHECK(bench.screen->trace == 0);
    bench.app.SetRoot({});
}

// 저장·복원 뒤 키와 방향 플래그가 남는다.
TEST(UiWidget_AnimationEventKeysSerialize) {
    AnimationEventBench bench;
    REQUIRE(bench.Build());
    Array<uint8> bytes(bench.allocator);
    const Guid markB = bench.Function("MarkB");
    {
        const auto access = bench.objects->OwnerAccess();
        ObjectAccessScope scope(access);
        WidgetAnimation* clip = bench.NewClip(2);
        REQUIRE(clip != nullptr);
        REQUIRE(clip->AddEventKey(1.5f, markB));
        clip->SetEventDirections(true, false);
        auto saved = SaveObjectGraph(bench.allocator, *bench.objects, access, clip->Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    {
        ObjectRegistry target(bench.allocator, bench.types, {0x554957, 4152});
        const auto access = target.OwnerAccess();
        ObjectAccessScope scope(access);
        auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
        REQUIRE(loaded);
        auto clip = target.Resolve<WidgetAnimation>(access, loaded.Value().Handle());
        REQUIRE(clip);
        const WidgetAnimation* restored = clip.Value().Get().Value();
        REQUIRE(restored->EventKeys().Size() == 1);
        CHECK(restored->EventKeys()[0].time == 1.5f);
        CHECK(restored->EventKeys()[0].function == markB);
        CHECK(restored->FiresEventsForward());
        CHECK(!restored->FiresEventsBackward());
    }

    const auto benchAccess = bench.objects->OwnerAccess();
    ObjectAccessScope benchScope(benchAccess);
    bench.app.SetRoot({});
}

// 에셋 사건 결합: 인스턴스의 Started·Finished가 controller 함수를 부르고 UserTag 규칙을 따른다.
// 키는 Started 뒤, Finished 결합 앞이다.
TEST(UiWidget_AnimationEventAssetBindingsCallController) {
    AnimationEventBench bench(true);
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewAssetClip("Intro", 1);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->AddEventKey(0.5f, bench.Function("MarkC")));
    const Guid intro = clip->StableId();
    const Name introTag = bench.Intern("Intro");
    const WidgetAnimationEventBinding bindings[] = {
        {intro, WidgetAnimationEvent::Started, bench.Function("MarkA"), Name{}},
        {intro, WidgetAnimationEvent::Finished, bench.Function("MarkB"), introTag},
        {intro, WidgetAnimationEvent::Finished, bench.Function("MarkC"), bench.Intern("Other")},
    };
    for (const auto& binding : bindings) {
        REQUIRE(bench.asset->AddAnimationEventBinding(binding));
    }

    WidgetAnimationEventBinding invalid = bindings[0];
    invalid.event = static_cast<WidgetAnimationEvent>(9);
    CHECK(bench.asset->AddAnimationEventBinding(invalid).Error() == ErrorCode::InvalidArgument);
    invalid = bindings[0];
    invalid.function = Guid{};
    CHECK(bench.asset->AddAnimationEventBinding(invalid).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.asset->AnimationEventBindings().Size() == 3);

    auto compiled = bench.asset->Compile(*bench.objects, bench.allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(*bench.objects);
    REQUIRE(instance);
    auto borrowed =
        bench.objects->ResolveForWrite<AnimationFixtureScreen>(access, instance.Value().Handle());
    REQUIRE(borrowed);
    AnimationFixtureScreen* screen = borrowed.Value().Get().Value();
    auto native = screen->TakeElement(*bench.objects);
    REQUIRE(native);
    bench.app.SetRoot(native.Value());
    WidgetAnimationPlayback options;
    options.userTag = introTag;
    auto player = screen->PlayAnimation(*bench.objects, intro, Move(options));
    REQUIRE(player);
    CHECK(screen->trace == 1);
    REQUIRE(player.Value()->Advance(0.6));
    CHECK(screen->trace == 13);
    REQUIRE(player.Value()->Advance(0.5));
    CHECK(screen->trace == 132);
    bench.app.SetRoot({});
}

// 파생 에셋은 부모 결합 뒤에 자기 결합을 더한다(같은 사건이면 부모 결합이 먼저 불린다).
TEST(UiWidget_AnimationEventDerivedAssetAppendsBindings) {
    AnimationEventBench bench(true);
    REQUIRE(bench.Build());
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetAnimation* clip = bench.NewAssetClip("Intro", 1);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->AddEventKey(1, bench.Function("MarkC")));
    const Guid intro = clip->StableId();
    REQUIRE(bench.asset->AddAnimationEventBinding(
        {intro, WidgetAnimationEvent::Started, bench.Function("MarkA"), Name{}}));

    auto created = bench.objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    REQUIRE(created);
    auto child = bench.objects->ResolveForWrite<WidgetAsset>(access, created.Value().Handle());
    REQUIRE(child);
    WidgetAsset* derived = child.Value().Get().Value();
    REQUIRE(derived->Initialize(*bench.objects));
    derived->SetController(ClassRef<UserWidget>(GeneratedType<AnimationFixtureScreen>::Id()));
    REQUIRE(derived->SetParentAsset(*bench.objects, bench.asset->Handle()));
    REQUIRE(derived->AddAnimationEventBinding(
        {intro, WidgetAnimationEvent::Started, bench.Function("MarkB"), Name{}}));
    auto compiled = derived->Compile(*bench.objects, bench.allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(*bench.objects);
    REQUIRE(instance);
    auto borrowed =
        bench.objects->ResolveForWrite<AnimationFixtureScreen>(access, instance.Value().Handle());
    REQUIRE(borrowed);
    AnimationFixtureScreen* screen = borrowed.Value().Get().Value();
    auto native = screen->TakeElement(*bench.objects);
    REQUIRE(native);
    bench.app.SetRoot(native.Value());
    auto player = screen->PlayAnimation(*bench.objects, intro);
    REQUIRE(player);
    CHECK(screen->trace == 12);
    REQUIRE(player.Value()->Advance(1));
    CHECK(screen->trace == 123);
    bench.app.SetRoot({});
}

// 에셋 저장·복원 뒤 사건 결합이 남는다.
TEST(UiWidget_AnimationEventAssetBindingsSerialize) {
    AnimationEventBench bench(true);
    REQUIRE(bench.Build());
    Array<uint8> bytes(bench.allocator);
    const Guid markB = bench.Function("MarkB");
    {
        const auto access = bench.objects->OwnerAccess();
        ObjectAccessScope scope(access);
        REQUIRE(bench.asset->AddAnimationEventBinding(
            {Guid{3, 4}, WidgetAnimationEvent::Finished, markB, bench.Intern("Outro")}));
        auto saved =
            SaveObjectGraph(bench.allocator, *bench.objects, access, bench.asset->Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    NamePool otherNames(bench.allocator);
    REQUIRE(otherNames.Initialize());
    {
        RegistryOptions options;
        options.names = &otherNames;
        ObjectRegistry target(bench.allocator, bench.types, {0x554957, 4153}, options);
        const auto access = target.OwnerAccess();
        ObjectAccessScope scope(access);
        auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
        REQUIRE(loaded);
        auto asset = target.Resolve<WidgetAsset>(access, loaded.Value().Handle());
        REQUIRE(asset);
        auto bindings = asset.Value().Get().Value()->AnimationEventBindings();
        REQUIRE(bindings.Size() == 1);
        CHECK(bindings[0].animation == (Guid{3, 4}));
        CHECK(bindings[0].event == WidgetAnimationEvent::Finished);
        CHECK(bindings[0].function == markB);
        auto tag = otherNames.Acquire(bindings[0].userTag);
        REQUIRE(tag);
        CHECK(tag.Value().View() == StringView("Outro"));
    }
}

// 에셋 Compile의 RUI1019(53.6.3절 1항·3항): 키 함수 없음, 키 함수 규칙 위반, 길이 밖 키, 결합의
// 애니메이션 없음, 결합 함수 규칙 위반, controller에 함수 없음.
TEST(UiWidget_AssetCompileRejectsInvalidAnimationEvent) {
    using Probe = AnimationEventProbe;
    CHECK(AnimationEventCompileRejects(Probe::MissingKeyFunction, ErrorCode::NotFound));
    CHECK(
        AnimationEventCompileRejects(Probe::KeyFunctionWithParameter, ErrorCode::InvalidArgument));
    CHECK(AnimationEventCompileRejects(Probe::KeyPastDuration, ErrorCode::InvalidArgument));
    CHECK(AnimationEventCompileRejects(Probe::MissingBindingAnimation, ErrorCode::NotFound));
    CHECK(
        AnimationEventCompileRejects(Probe::BindingFunctionWithResult, ErrorCode::InvalidArgument));
    CHECK(AnimationEventCompileRejects(Probe::ControllerWithoutFunction, ErrorCode::NotFound));
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::AnimationEventInvalid) ==
          StringView("AnimationEventInvalid"));
}

} // namespace rocks::ui
