#include "AnimationCompositionComponentTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Core/Move.h>
#include <math.h>

#include <Base/InitializerList.h>

// SkeletalMeshComponent의 컴포지션 재생 시험이다(Docs/Design/AnimationComposition 6.1, 6.7, 6.9절).
// 재생 자료를 ApplyLoadedAnimationComposition으로 넣으므로 loader가 없다. 로드를 기다리는 재생은
// SkeletalMeshAnimationCompositionLoadTests.cpp다. 시간은 이진 소수라 정확히 비교한다.
namespace rocks::test {
namespace skeletal_mesh_animation_composition_tests_file {

using namespace composition_component_fixture;
namespace mesh_fixture = skinned_mesh_component_tests_file;

using mesh_fixture::ClipAsset;
using mesh_fixture::ErrorOf;
using mesh_fixture::HeroAsset;
using mesh_fixture::OtherSkeletonAsset;
using mesh_fixture::SkeletonAsset;
using mesh_fixture::VillainAsset;
using MutableComposition = SharedPtr<AnimationCompositionShared>;

constexpr float BlendTime = 0.25f;
constexpr float CompositionLength = 2.0f;
constexpr uint64 CompositionAssetHigh = 0x434f4d5000000000ull;

AssetId CompositionId(uint64 low) noexcept {
    return AssetId{Guid{CompositionAssetHigh, low}};
}

// 자주 쓰는 컴포지션 둘이다.
constexpr uint64 Attack = 1;
constexpr uint64 Wave = 2;

// HeroAsset 메시가 있는 컴포넌트 하나와 기록기다. World에 loader가 없다.
struct Rig {
    Rig() noexcept : settings(fixture), assets(fixture), recorder(fixture.allocator) {
        ready = fixture.registered && settings.ready && assets.ready && fixture.world &&
                fixture.world->Initialize().IsOk();
        if (!ready) {
            return;
        }

        component = fixture.AddMesh();
        ready = !component.IsNull() && SetMesh(HeroAsset) && ApplyMesh(HeroAsset) &&
                With([&](SkeletalMeshComponent& c) noexcept { return recorder.Attach(c); });
    }

    template <typename Body>
    bool With(Body&& body) noexcept {
        bool passed = false;
        const auto entered = fixture.world->With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& c) noexcept { passed = body(c); });
        return entered.IsOk() && passed;
    }

    bool SetMesh(AssetId asset) noexcept {
        SoftObjectRef<SkinnedAsset> reference(fixture.allocator);
        return (asset.IsNull() || reference.TryAssign(asset, {}).IsOk()) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   return c.SetSkinnedAsset(reference).IsOk();
               });
    }

    // asset의 새 사본을 넣는다.
    bool ApplyMesh(AssetId asset) noexcept {
        auto mesh = assets.ReadWithLods(fixture.allocator, 1, 0, SkeletonAsset);
        return mesh && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.ApplyLoadedSkinnedMesh(asset, mesh).IsOk();
               });
    }

    Name N(StringView text) noexcept {
        return assets.Intern(text);
    }

    // 섹션 A [0, 1) → B [1, 2], 블렌드는 앞뒤 모두 0.25초 Linear다. 클립은 없다.
    MutableComposition Make(StringView group = "Body") noexcept {
        auto made = MutableComposition::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            return {};
        }

        AnimationCompositionShared& data = *made.Value();
        data.skeleton = SkeletonAsset;
        data.slotGroup = N(group);
        data.length = CompositionLength;
        data.blendIn.time = BlendTime;
        data.blendIn.easing = BlendEasing::Linear;
        data.blendOut.time = BlendTime;
        data.blendOut.easing = BlendEasing::Linear;
        AnimationCompositionSection first;
        first.name = N("A");
        first.nextSection = N("B");
        AnimationCompositionSection second;
        second.name = N("B");
        second.startTime = 1.0f;
        const bool filled = data.sections.TryPushBack(first) && data.sections.TryPushBack(second);
        return filled ? Move(made.Value()) : MutableComposition{};
    }

    bool AddEvent(const MutableComposition& data, StringView name, float time, float duration,
                  bool immediate) noexcept {
        ClipEvent event;
        event.name = N(name);
        event.time = time;
        event.duration = duration;
        event.immediate = immediate;
        return data->events.TryPushBack(event).IsOk();
    }

    ErrorCode ApplyError(uint64 id, const MutableComposition& data) noexcept {
        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedAnimationComposition(CompositionId(id), data));
            return true;
        });
        return error;
    }

    bool Apply(uint64 id, const MutableComposition& data) noexcept {
        return data && ApplyError(id, data) == ErrorCode::None;
    }

    // 실패하면 null이고 lastError가 이유다.
    Handle Play(uint64 id, const AnimationCompositionPlayOptions& options = {}) noexcept {
        SoftObjectRef<AnimationComposition> reference(fixture.allocator);
        Handle handle;
        lastError = ErrorCode::OutOfMemory;
        if (!reference.TryAssign(CompositionId(id), {})) {
            return handle;
        }

        (void)With([&](SkeletalMeshComponent& c) noexcept {
            auto played = c.PlayAnimationComposition(reference, options);
            lastError = ErrorOf(played);
            handle = played ? played.Value() : Handle{};
            return true;
        });
        return handle;
    }

    ErrorCode PlayError(uint64 id, const AnimationCompositionPlayOptions& options = {}) noexcept {
        (void)Play(id, options);
        return lastError;
    }

    bool Tick(double delta) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            TickContext context;
            context.deltaSeconds = delta;
            context.frameIndex = ++frame;
            c.OnTick(context);
            return true;
        });
    }

    Optional<AnimationCompositionStatus> Status(Handle handle) noexcept {
        Optional<AnimationCompositionStatus> status;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            status = c.FindAnimationComposition(handle);
            return true;
        });
        return status;
    }

    bool IsAt(Handle handle, StringView section, float position) noexcept {
        const auto status = Status(handle);
        return status && !status->loading && status->section == N(section) &&
               status->position == position;
    }

    mesh_fixture::Fixture fixture;
    mesh_fixture::SettingsFixture settings;
    mesh_fixture::SkinnedAssets assets;
    Recorder recorder;
    ObjectHandle component{};
    uint64 frame = 0;
    ErrorCode lastError = ErrorCode::None;
    bool ready = false;
};

// 처음부터 끝까지: 시작 통지는 부른 자리에서, 나머지는 그 프레임에 온다.
TEST(SkeletalMeshComposition_WholePlay) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    CHECK(rig.recorder.seen.IsEmpty());
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
    CHECK(rig.IsAt(handle, "A", 0.0f));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.ActiveAnimationComposition(rig.N("Body")) == handle &&
               c.ActiveAnimationComposition(rig.N("Face")).IsNull();
    }));

    rig.recorder.Clear();
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.recorder.Are({Change(handle, Kind::BlendedIn)}));
    CHECK(rig.IsAt(handle, "A", 0.5f));
    REQUIRE(rig.Tick(0.75));
    CHECK(rig.IsAt(handle, "B", 1.25f));
    REQUIRE(rig.Tick(0.625));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.recorder.Are({Change(handle, Kind::BlendedIn), Entered(handle, rig.N("B")),
                            Change(handle, Kind::BlendingOut), Change(handle, Kind::Ended),
                            AllEnded()}));
    CHECK(!rig.Status(handle));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.StopAnimationComposition(handle)) == ErrorCode::StaleHandle;
    }));

    // 항목이 남아 있어 다시 재생하면 바로 시작한다.
    rig.recorder.Clear();
    const Handle again = rig.Play(Attack);
    CHECK(rig.recorder.Are({Change(again, Kind::Started)}) && again.id > handle.id);
}

// 받아들이지 않는 재생은 오류만 돌려주고 아무 통지도 내지 않는다.
TEST(SkeletalMeshComposition_Rejections) {
    Rig rig;
    REQUIRE(rig.ready);
    // 재생한 적이 없는 컴포넌트의 조작이다.
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Handle unknown = Handle::Create();
        Array<AnimationCompositionLink> links(rig.fixture.allocator);
        return ErrorOf(c.StopAnimationComposition(unknown)) == ErrorCode::StaleHandle &&
               ErrorOf(c.JumpToAnimationCompositionSection(unknown, rig.N("A"))) ==
                   ErrorCode::StaleHandle &&
               ErrorOf(c.SetNextAnimationCompositionSection(unknown, rig.N("A"), {})) ==
                   ErrorCode::StaleHandle &&
               ErrorOf(c.SetAnimationCompositionPosition(unknown, 0.0f, false)) ==
                   ErrorCode::StaleHandle &&
               ErrorOf(c.SetAnimationCompositionPlayRate(unknown, 1.0f)) ==
                   ErrorCode::StaleHandle &&
               ErrorOf(c.SetAnimationCompositionPaused(unknown, true)) == ErrorCode::StaleHandle &&
               ErrorOf(c.CopyAnimationCompositionLinkOverrides(unknown, links)) ==
                   ErrorCode::StaleHandle &&
               !c.FindAnimationComposition(unknown) && c.StopAllAnimationCompositions() &&
               c.StopAnimationCompositionsInGroup(rig.N("Body")) &&
               c.ActiveAnimationComposition(rig.N("Body")).IsNull();
    }));

    REQUIRE(rig.Apply(Attack, rig.Make()));
    CHECK(rig.ApplyError(Attack, {}) == ErrorCode::InvalidArgument);
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        SoftObjectRef<AnimationComposition> reference(rig.fixture.allocator);
        const bool nullRejected =
            ErrorOf(c.PlayAnimationComposition(reference)) == ErrorCode::InvalidArgument &&
            ErrorOf(c.PreloadAnimationComposition(reference)) == ErrorCode::InvalidArgument;
        return nullRejected && reference.TryAssign(CompositionId(Attack), "Inner") &&
               ErrorOf(c.PlayAnimationComposition(reference)) == ErrorCode::Unsupported;
    }));

    // loader가 없어 넣지 않은 컴포지션은 기다릴 수 없다.
    CHECK(rig.PlayError(Wave) == ErrorCode::Unsupported);

    AnimationCompositionPlayOptions options;
    options.playRate = NAN;
    CHECK(rig.PlayError(Attack, options) == ErrorCode::InvalidArgument);
    options = {};
    options.startSection = rig.N("Missing");
    CHECK(rig.PlayError(Attack, options) == ErrorCode::NotFound);
    options = {};
    options.blendIn = AnimationCompositionBlendOverride{};
    options.resume = AnimationCompositionResume{};
    CHECK(rig.PlayError(Attack, options) == ErrorCode::InvalidArgument);
    options = {};
    options.blendIn = AnimationCompositionBlendOverride{};
    options.blendIn->easing = BlendEasing::Custom;
    options.blendIn->customCurve = CompositionId(Wave);
    CHECK(rig.PlayError(Attack, options) == ErrorCode::NotReady);

    // 스켈레톤이 다르다.
    const MutableComposition foreign = rig.Make();
    REQUIRE(foreign);
    foreign->skeleton = OtherSkeletonAsset;
    REQUIRE(rig.Apply(Wave, foreign));
    CHECK(rig.PlayError(Wave) == ErrorCode::TypeMismatch);
    foreign->skeleton = {};
    CHECK(rig.PlayError(Wave) == ErrorCode::TypeMismatch);

    // 시간을 진행하지 않는 컴포넌트다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetEnableAnimation(false);
        return true;
    }));
    CHECK(rig.PlayError(Attack) == ErrorCode::Unsupported);
    const ObjectHandle leader = rig.fixture.AddMesh();
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        c.SetEnableAnimation(true);
        return c.SetLeaderPoseComponent(leader).IsOk();
    }));
    CHECK(rig.PlayError(Attack) == ErrorCode::Unsupported);
    REQUIRE(rig.With(
        [](SkeletalMeshComponent& c) noexcept { return c.SetLeaderPoseComponent({}).IsOk(); }));

    // 메시가 없고 오지도 않는다.
    REQUIRE(rig.SetMesh({}));
    CHECK(rig.PlayError(Attack) == ErrorCode::NotReady);
    CHECK(rig.recorder.seen.IsEmpty());
}

// 같은 그룹의 새 재생은 앞 재생을 끊는다. 시작 통지가 끊긴 재생의 통지보다 먼저다.
TEST(SkeletalMeshComposition_GroupReplacement) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()) && rig.Apply(Wave, rig.Make("Face")));
    const Handle first = rig.Play(Attack);
    const Handle face = rig.Play(Wave);
    REQUIRE(!first.IsNull() && !face.IsNull() && rig.Tick(0.5));
    rig.recorder.Clear();

    const Handle second = rig.Play(Attack);
    CHECK(
        rig.recorder.Are({Change(second, Kind::Started), Change(first, Kind::BlendingOut, true)}));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.recorder.Has(Change(first, Kind::Ended, true)));
    CHECK(rig.recorder.Has(Change(second, Kind::BlendedIn)));
    CHECK(!rig.recorder.Has(AllEnded()));
    CHECK(!rig.Status(first) && rig.IsAt(face, "B", 1.0f));

    AnimationCompositionPlayOptions together;
    together.stopOthersInGroup = false;
    rig.recorder.Clear();
    const Handle third = rig.Play(Attack, together);
    CHECK(rig.recorder.Are({Change(third, Kind::Started)}));
    CHECK(rig.Status(second) && rig.Status(second)->phase == AnimationCompositionBlendPhase::In);

    // 그룹 정지는 다른 그룹을 두고, 전체 정지는 모두 끝낸다.
    rig.recorder.Clear();
    AnimationCompositionBlendOverride fast;
    fast.time = 0.125f;
    fast.easing = BlendEasing::Linear;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationCompositionsInGroup(rig.N("Body"), fast).IsOk();
    }));
    CHECK(rig.recorder.Has(Change(second, Kind::BlendingOut, true)));
    CHECK(rig.recorder.Has(Change(third, Kind::BlendingOut, true)));
    CHECK(!rig.recorder.Has(Change(face, Kind::BlendingOut, true)));
    REQUIRE(rig.Tick(0.125));
    CHECK(!rig.Status(second) && !rig.Status(third) && rig.Status(face));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions(fast).IsOk();
    }));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.recorder.IsBefore(Change(face, Kind::Ended, true), AllEnded()));
}

// 조작 함수가 재생기까지 간다.
TEST(SkeletalMeshComposition_Controls) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    AnimationCompositionPlayOptions options;
    options.playRate = 0.5f;
    options.startSection = rig.N("B");
    const Handle handle = rig.Play(Attack, options);
    REQUIRE(!handle.IsNull());
    CHECK(rig.IsAt(handle, "B", 1.0f));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "B", 1.25f));

    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPaused(handle, true).IsOk() &&
               c.SetAnimationCompositionPlayRate(handle, 1.0f).IsOk();
    }));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsAt(handle, "B", 1.25f) && rig.Status(handle)->paused &&
          rig.Status(handle)->playRate == 1.0f &&
          rig.Status(handle)->asset == CompositionId(Attack));

    rig.recorder.Clear();
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPaused(handle, false).IsOk() &&
               c.JumpToAnimationCompositionSection(handle, rig.N("A")).IsOk() &&
               c.SetNextAnimationCompositionSection(handle, rig.N("A"), rig.N("A")).IsOk();
    }));
    CHECK(rig.recorder.Are({Entered(handle, rig.N("A"))}));
    CHECK(rig.IsAt(handle, "A", 0.0f));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationCompositionLink> links(rig.fixture.allocator);
        return c.CopyAnimationCompositionLinkOverrides(handle, links) && links.Size() == 1 &&
               links[0].section == rig.N("A") && links[0].nextSection == rig.N("A");
    }));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPosition(handle, 0.75f, false).IsOk();
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.25f));
}

// 늦게 접속한 쪽은 얻은 상태를 옮겨 같은 위치와 가중에서 잇는다.
TEST(SkeletalMeshComposition_Resume) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(0.125));
    const auto status = rig.Status(handle);
    REQUIRE(status && status->weight == 0.5f);

    const AnimationCompositionLink links[] = {{rig.N("A"), rig.N("A")}};
    AnimationCompositionPlayOptions options;
    options.startPosition = status->position;
    options.resume = AnimationCompositionResume{};
    options.resume->paused = true;
    options.resume->phase = status->phase;
    options.resume->blend.time = status->blendTime;
    options.resume->blend.easing = status->blendEasing;
    options.resume->blendFrom = status->blendFrom;
    options.resume->blendElapsed = status->blendElapsed;
    options.resume->linkOverrides = links;
    const Handle resumed = rig.Play(Attack, options);
    REQUIRE(!resumed.IsNull());
    CHECK(rig.IsAt(resumed, "A", 0.125f));
    CHECK(rig.Status(resumed)->paused && rig.Status(resumed)->weight == 0.5f);
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationCompositionLink> copied(rig.fixture.allocator);
        return c.CopyAnimationCompositionLinkOverrides(resumed, copied) && copied.Size() == 1;
    }));
}

// 단일 클립 하나를 함께 재생한다: step 0.3초, swing 0.5–0.7초.
bool StartSingleClip(Rig& rig) noexcept {
    auto clip = mesh_fixture::MakeAnimatedClip(rig.fixture.allocator, rig.assets.skeleton,
                                               rig.N("m0"), rig.N("step"), rig.N("swing"));
    SoftObjectRef<AnimationAsset> reference(rig.fixture.allocator);
    return clip && reference.TryAssign(ClipAsset, {}) &&
           rig.With([&](SkeletalMeshComponent& c) noexcept {
               // 단일 재생은 모드를 바꿀 때 지금 지정한 클립으로 시작하므로 클립이 먼저다.
               if (!c.SetAnimationToPlay(reference)) {
                   return false;
               }

               c.SetInitialPlaying(true);
               c.SetAnimationMode(AnimationMode::AnimationSingleNode);
               return c.ApplyLoadedClip(ClipAsset, clip).IsOk();
           });
}

// 한 프레임의 순서: 즉시 이벤트 → 단일 클립의 이벤트 → 컴포지션의 이벤트 → 통지.
TEST(SkeletalMeshComposition_EventOrder) {
    Rig rig;
    const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
    REQUIRE(data && StartSingleClip(rig));
    REQUIRE(rig.AddEvent(data, "hit", 0.25f, 0.0f, false) &&
            rig.AddEvent(data, "combo", 0.375f, 0.0f, true) &&
            rig.AddEvent(data, "trail", 0.5f, 1.0f, false) && rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    rig.recorder.Clear();
    REQUIRE(rig.Tick(0.4375));
    CHECK(rig.recorder.Are({Fired(handle, ClipEventPhase::Triggered, rig.N("combo"), true),
                            Fired({}, ClipEventPhase::Triggered, rig.N("step")),
                            Fired(handle, ClipEventPhase::Triggered, rig.N("hit")),
                            Change(handle, Kind::BlendedIn)}));

    rig.recorder.Clear();
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.recorder.Are({Fired({}, ClipEventPhase::Began, rig.N("swing")),
                            Fired({}, ClipEventPhase::Ticked, rig.N("swing")),
                            Fired(handle, ClipEventPhase::Began, rig.N("trail")),
                            Fired(handle, ClipEventPhase::Ticked, rig.N("trail"))}));

    // 발행을 끄면 이벤트는 버리고 통지는 낸다.
    rig.recorder.Clear();
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetSuppressNotifyEventDispatch(true);
        return true;
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.recorder.Are({Entered(handle, rig.N("B"))}));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetSuppressNotifyEventDispatch(false);
        return true;
    }));

    // 활성 구간의 끝은 그 재생의 Ended보다 먼저다.
    rig.recorder.Clear();
    REQUIRE(rig.SetMesh(VillainAsset));
    CHECK(rig.recorder.IsBefore(Fired(handle, ClipEventPhase::Ended, rig.N("trail")),
                                Change(handle, Kind::Ended, true)));
    CHECK(rig.recorder.seen[rig.recorder.seen.Size() - 1] == AllEnded());
}

// 단일 클립의 처리기가 프레임 안에서 부른 조작의 결과는 컴포지션의 차례에 나온다.
TEST(SkeletalMeshComposition_OperationInsideFrame) {
    Rig rig;
    REQUIRE(rig.ready && StartSingleClip(rig) && rig.Apply(Attack, rig.Make()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    SkeletalMeshComponent* target = nullptr;
    bool stopped = false;
    const Name step = rig.N("step");
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (event.name == step) {
                    stopped = target->StopAllAnimationCompositions().IsOk();
                }
            })
            .IsOk();
    }));
    rig.recorder.Clear();
    REQUIRE(rig.Tick(0.625));
    CHECK(stopped);
    CHECK(rig.recorder.Are({Fired({}, ClipEventPhase::Triggered, step),
                            Fired({}, ClipEventPhase::Began, rig.N("swing")),
                            Fired({}, ClipEventPhase::Ticked, rig.N("swing")),
                            Change(handle, Kind::BlendingOut, true),
                            Change(handle, Kind::BlendedIn)}));
}

// Started를 먼저 받은 쪽이 정지해도 나중에 받는 쪽의 첫 통지는 Started다.
TEST(SkeletalMeshComposition_StartedReachesEveryListenerFirst) {
    SystemAllocator allocator;
    // 컴포넌트보다 오래 살아야 한다.
    Recorder later(allocator);
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    SkeletalMeshComponent* target = nullptr;
    bool stopped = false;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
                   .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                                     const AnimationCompositionChange& change) noexcept {
                       if (change.kind == Kind::Started) {
                           stopped = target->StopAnimationComposition(change.handle).IsOk();
                       }
                   })
                   .IsOk() &&
               later.Attach(c);
    }));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && stopped);
    REQUIRE(!later.seen.IsEmpty());
    CHECK(later.seen[0] == Change(handle, Kind::Started));
    CHECK(later.IsBefore(Change(handle, Kind::Started), Change(handle, Kind::BlendingOut, true)));
}

// 즉시 이벤트의 처리기가 컴포넌트를 파괴하거나 메시를 바꿔도 Ended는 한 번만 온다.
TEST(SkeletalMeshComposition_TeardownInsideImmediateEvent) {
    for (const bool destroys : {true, false}) {
        Rig rig;
        const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
        REQUIRE(data && rig.AddEvent(data, "combo", 0.375f, 0.0f, true) &&
                rig.AddEvent(data, "trail", 0.25f, 1.0f, false) && rig.Apply(Attack, data));
        const Handle handle = rig.Play(Attack);
        SoftObjectRef<SkinnedAsset> other(rig.fixture.allocator);
        REQUIRE(!handle.IsNull() && other.TryAssign(VillainAsset, {}));
        SkeletalMeshComponent* target = nullptr;
        bool done = false;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            target = &c;
            return c.clipEvent
                .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                                  const SkeletalMeshClipEvent& event) noexcept {
                    if (event.immediate) {
                        done = destroys ? rig.fixture.world->DestroyComponent(rig.component).IsOk()
                                        : target->SetSkinnedAsset(other).IsOk();
                    }
                })
                .IsOk();
        }));
        rig.recorder.Clear();
        REQUIRE(rig.Tick(0.5));
        CHECK(done);
        REQUIRE(rig.fixture.world->Tick(0.0));
        CHECK(rig.recorder.Count(Kind::Ended) == 1);
        CHECK(rig.recorder.Has(Change(handle, Kind::Ended, true)));
    }
}

// Ended 처리기가 다시 재생하면 새 재생이 바로 시작하고 allAnimationCompositionsEnded는 나오지
// 않는다.
TEST(SkeletalMeshComposition_ReplayInsideHandler) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    SoftObjectRef<AnimationComposition> reference(rig.fixture.allocator);
    REQUIRE(reference.TryAssign(CompositionId(Attack), {}));
    SkeletalMeshComponent* target = nullptr;
    uint32 replays = 1;
    Handle again;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.kind == Kind::Ended && replays != 0) {
                    --replays;
                    auto played = target->PlayAnimationComposition(reference);
                    again = played ? played.Value() : Handle{};
                }
            })
            .IsOk();
    }));
    const Handle first = rig.Play(Attack);
    REQUIRE(!first.IsNull() && rig.Tick(1.875));
    rig.recorder.Clear();
    REQUIRE(rig.Tick(0.25));
    REQUIRE(!again.IsNull());
    CHECK(rig.recorder.Are({Change(first, Kind::Ended), Change(again, Kind::Started)}));
    CHECK(rig.IsAt(again, "A", 0.0f));

    REQUIRE(rig.Tick(1.875) && rig.Tick(0.25));
    CHECK(rig.recorder.IsBefore(Change(again, Kind::Ended), AllEnded()));
}

// SectionChanged 처리기가 늘 섹션을 옮겨도 끝난다. 남은 통지는 다음 프레임에 온다.
TEST(SkeletalMeshComposition_NoticeLimit) {
    constexpr usize Limit = 1024;
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    const Name first = rig.N("A");
    const Name second = rig.N("B");
    SkeletalMeshComponent* target = nullptr;
    bool jumping = true;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (jumping && change.kind == Kind::SectionChanged) {
                    (void)target->JumpToAnimationCompositionSection(
                        change.handle, change.section == first ? second : first);
                }
            })
            .IsOk();
    }));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.JumpToAnimationCompositionSection(handle, second).IsOk();
    }));
    CHECK(rig.recorder.Count(Kind::SectionChanged) == Limit);
    jumping = false;
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.recorder.Count(Kind::SectionChanged) == Limit + 1);
}

// 메시를 바꾸거나 같은 메시의 새 사본이 오면 재생이 끝난다.
TEST(SkeletalMeshComposition_MeshChange) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    const Handle first = rig.Play(Attack);
    REQUIRE(!first.IsNull());
    rig.recorder.Clear();
    REQUIRE(rig.SetMesh(VillainAsset));
    CHECK(rig.recorder.Are({Change(first, Kind::Ended, true), AllEnded()}));
    CHECK(!rig.Status(first) && rig.PlayError(Attack) == ErrorCode::NotReady);

    REQUIRE(rig.ApplyMesh(VillainAsset));
    const Handle second = rig.Play(Attack);
    REQUIRE(!second.IsNull());
    rig.recorder.Clear();
    REQUIRE(rig.ApplyMesh(VillainAsset));
    CHECK(rig.recorder.Are({Change(second, Kind::Ended, true), AllEnded()}));
    CHECK(!rig.Play(Attack).IsNull());
}

// 진행이 멈춘 컴포넌트에서 메시 사본만 지워도 Ended가 바로 온다.
TEST(SkeletalMeshComposition_ClearMeshWhilePaused) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    rig.recorder.Clear();
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        c.ClearLoadedSkinnedMesh();
        return true;
    }));
    CHECK(rig.recorder.Are({Change(handle, Kind::Ended, true), AllEnded()}));
}

// 컴포넌트가 사라지면 Ended만 오고, World가 철거되면 아무것도 오지 않는다.
TEST(SkeletalMeshComposition_Teardown) {
    {
        Rig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull());
        rig.recorder.Clear();
        REQUIRE(rig.fixture.world->DestroyComponent(rig.component));
        REQUIRE(rig.fixture.world->Tick(0.0));
        CHECK(rig.recorder.Has(Change(handle, Kind::Ended, true)));
        CHECK(rig.recorder.Count(Kind::Ended) == 1);
    }

    {
        // 처리기가 파괴한 뒤에는 Ended만 온다.
        Rig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull());
        World& world = *rig.fixture.world;
        bool destroyed = false;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.animationCompositionChanged
                .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                                  const AnimationCompositionChange& change) noexcept {
                    if (change.kind == Kind::BlendedIn) {
                        destroyed = world.DestroyComponent(rig.component).IsOk();
                    }
                })
                .IsOk();
        }));
        rig.recorder.Clear();
        // 한 프레임에 BlendedIn과 SectionChanged가 함께 생긴다.
        REQUIRE(rig.Tick(1.25));
        CHECK(destroyed && rig.recorder.Has(Change(handle, Kind::BlendedIn)));
        CHECK(rig.recorder.Count(Kind::SectionChanged) == 0);
        REQUIRE(world.Tick(0.0));
        CHECK(rig.recorder.Count(Kind::Ended) == 1);
    }

    {
        Rig rig;
        REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()) && !rig.Play(Attack).IsNull());
        rig.recorder.Clear();
        REQUIRE(rig.fixture.world->Shutdown());
        CHECK(rig.recorder.seen.IsEmpty());
    }
}

// 단일 클립과 같은 조건에서 멈추고, 전역 배율을 곱한다.
TEST(SkeletalMeshComposition_TimeConditions) {
    Rig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    auto set = [&](bool pause, bool skip, bool enable) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetPauseAnims(pause);
            c.SetNoSkeletonUpdate(skip);
            c.SetEnableAnimation(enable);
            return true;
        });
    };
    REQUIRE(set(true, false, true) && rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.0f));
    REQUIRE(set(false, true, true) && rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.0f));
    REQUIRE(set(false, false, false) && rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.0f));
    REQUIRE(set(false, false, true) && rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetGlobalAnimRateScale(0.5f).IsOk();
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.25f));
}

// 항목은 32개다. 가장 오래전에 쓴 것부터 놓고, 진행 중인 재생은 항목을 놓아도 이어진다.
TEST(SkeletalMeshComposition_EntryLimit) {
    constexpr uint64 SlotCount = 32;
    constexpr uint64 FirstId = 100;
    Rig rig;
    const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
    REQUIRE(data);
    for (uint64 index = 0; index < SlotCount; ++index) {
        REQUIRE(rig.Apply(FirstId + index, data));
    }

    // 첫 항목을 다시 써서 두 번째가 가장 오래된 것이 된다.
    const Handle handle = rig.Play(FirstId);
    REQUIRE(!handle.IsNull() && rig.Apply(FirstId + SlotCount, data));
    CHECK(rig.PlayError(FirstId + 1) == ErrorCode::Unsupported);
    CHECK(rig.Status(handle));

    for (uint64 index = 1; index <= SlotCount; ++index) {
        REQUIRE(rig.Apply(FirstId + SlotCount + index, data));
    }

    CHECK(rig.PlayError(FirstId) == ErrorCode::Unsupported);
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsAt(handle, "A", 0.5f));
}

} // namespace skeletal_mesh_animation_composition_tests_file
} // namespace rocks::test
