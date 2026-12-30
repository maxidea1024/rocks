#include "AnimationPostProcessRig.h"

#include <Base/Compiler.h>
#include <Platform/PlatformMath.h>
#include <World/WorldCreationPermit.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 편집 World에서 재생을 진행한다(Docs/Design/AnimationGraph 21.5.2절).
namespace rocks::test {
namespace skeletal_mesh_editor_advance_tests_file {

using namespace graph_component_fixture;

constexpr StringView PostRequest = "PostProcess/Go";
// World의 시계만 가는 프레임이다. 전이 요청의 유지 시간(0.2초)과 Reentry보다 길게 간다.
constexpr double WorldFrame = 0.125;
constexpr uint32 WorldFrames = 16;
constexpr float Reentry = 0.5f;

struct EditorRig : PostRig {
    explicit EditorRig(WorldKind kind = WorldKind::Editor) noexcept : PostRig(kind) {
    }

    ErrorCode AdvanceError(double seconds) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.AdvanceInEditor(seconds));
            return true;
        });
        return error;
    }

    bool Advance(double seconds) noexcept {
        return AdvanceError(seconds) == ErrorCode::None;
    }

    // 컴포넌트를 멈춘 채 World의 시계만 간다.
    bool PassWorldTime() noexcept {
        const GameClock& clock = fixture.world->Clock();
        const double start = clock.GameTimeSeconds();
        for (uint32 index = 0; index < WorldFrames; ++index) {
            if (!fixture.world->UpdateEditorFrame(WorldFrame)) {
                return false;
            }
        }

        return clock.GameTimeSeconds() > start + 1.0;
    }

    bool IsPostIn(StringView state) noexcept {
        const Name machine = N(PostMachine);
        const Name expected = N(state);
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Optional<Name> current = c.CurrentAnimationState(machine);
            return current && *current == expected;
        });
    }
};

template <typename T, typename Same>
bool HaveSameValues(Span<T> left, Span<T> right, Same same) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!same(left[index], right[index])) {
            return false;
        }
    }

    return true;
}

// 두 컴포넌트의 자세, morph, 자리가 조금도 다르지 않은지다. World가 다르므로 하나씩 들어가 옮겨
// 적는다.
bool IsSamePose(PostRig& left, PostRig& right) noexcept {
    struct Snapshot {
        explicit Snapshot(Allocator& allocator) noexcept : pose(allocator), morphs(allocator) {
        }

        bool Take(PostRig& rig) noexcept {
            return rig.With([&](SkeletalMeshComponent& c) noexcept {
                location = c.WorldLocation();
                return pose.TryAppend(c.ComponentSpaceTransforms()).IsOk() &&
                       morphs.TryAppend(c.MorphWeights()).IsOk();
            });
        }

        Array<Transform3f> pose;
        Array<float> morphs;
        Vec3d location{};
    };

    Snapshot first(left.fixture.allocator);
    Snapshot second(right.fixture.allocator);
    return first.Take(left) && second.Take(right) && first.pose.Size() == 2 &&
           HaveSameValues(first.pose.View(), second.pose.View(),
                          [](const Transform3f& a, const Transform3f& b) noexcept {
                              return a.translation == b.translation && a.rotation == b.rotation &&
                                     a.scale == b.scale;
                          }) &&
           HaveSameValues(first.morphs.View(), second.morphs.View(),
                          [](float a, float b) noexcept { return a == b; }) &&
           first.location == second.location;
}

// 받은 이벤트의 순서와 내용이 같은지다. 이름은 pool이 달라 names에 있는 것끼리 비교한다.
bool HasSameEvents(PostRig& left, PostRig& right,
                   std::initializer_list<StringView> names) noexcept {
    if (left.recorder.seen.Size() != right.recorder.seen.Size()) {
        return false;
    }

    for (usize index = 0; index < left.recorder.seen.Size(); ++index) {
        const Seen& a = left.recorder.seen[index];
        const Seen& b = right.recorder.seen[index];
        bool isKnown = false;
        for (const StringView text : names) {
            isKnown = isKnown || (a.name == left.N(text) && b.name == right.N(text));
        }

        if (!isKnown || a.source != b.source || a.phase != b.phase) {
            return false;
        }
    }

    return true;
}

// 같은 시간을 넣은 게임의 Tick과 결과가 같다.
TEST(SkeletalMeshEditorAdvance_SameAsTick) {
    constexpr uint32 Frames = 12;
    PostRig game;
    EditorRig editor;
    GraphSpec main;
    main.withEvents = true;
    main.moves = true;
    PostSpec post;
    post.withEvents = true;
    for (PostRig* const rig : {&game, static_cast<PostRig*>(&editor)}) {
        REQUIRE(rig->ready && rig->SetMode(RootMotionMode::Everything) &&
                rig->UseGraph(rig->NewGraph(main)) && rig->UsePost(post));
    }

    for (uint32 frame = 0; frame < Frames; ++frame) {
        const float speed = static_cast<float>(frame) / Frames;
        REQUIRE(game.Set("Speed", speed) && editor.Set("Speed", speed));
        REQUIRE(game.Tick(ShortFrame));
        REQUIRE(editor.fixture.world->UpdateEditorFrame(WorldFrame) && editor.Advance(ShortFrame));
        CHECK(IsSamePose(game, editor));
    }

    CHECK(!game.IsActorAt(0.0f));
    CHECK(game.CountOf(Phase::Triggered, "step") == 1 &&
          game.CountOf(Phase::Triggered, "nudge") == 1);
    CHECK(HasSameEvents(game, editor, {"step", "swing", "nudge", "hold"}));
}

// 멈춰 있어도 파라미터를 바꾼 것이 자세에 나온다.
TEST(SkeletalMeshEditorAdvance_ZeroRefreshesThePose) {
    EditorRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewGraph(spec)) && rig.Advance(0.125));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.Set("Speed", 1.0f));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.PassWorldTime() && rig.Advance(0.0));
    CHECK(rig.IsArm(FastestArm));

    // 멈춘 동안 재생은 가지 않았다.
    REQUIRE(rig.Set("Speed", 0.0f) && rig.Advance(0.0) && rig.Advance(0.0625));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 0);
    REQUIRE(rig.Advance(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

// 전이 요청은 진행한 시간으로 끝난다. World의 시계로는 끝나지 않는다.
TEST(SkeletalMeshEditorAdvance_RequestsWaitWhilePaused) {
    EditorRig rig;
    StateGraphSpec main;
    main.takesRequests = true;
    PostSpec post;
    post.hasStates = true;
    REQUIRE(rig.PlayStates(main) && rig.UsePost(post) && rig.Advance(ShortFrame));
    REQUIRE(rig.Request("Go") && rig.Request(PostRequest) && rig.PassWorldTime() &&
            rig.Advance(ShortFrame));
    CHECK(rig.IsIn("Fast") && rig.IsPostIn("Turn"));
}

// 애니메이션만 멈춘 동안에도 컴포넌트가 진행한 시간은 간다.
TEST(SkeletalMeshEditorAdvance_RequestsExpireWithTheComponent) {
    EditorRig rig;
    StateGraphSpec main;
    main.takesRequests = true;
    const auto pause = [&](bool isPaused) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetPauseAnims(isPaused);
            return true;
        });
    };
    REQUIRE(rig.PlayStates(main) && rig.Advance(ShortFrame) && pause(true) && rig.Request("Go"));
    REQUIRE(rig.Advance(0.25) && rig.Advance(0.25) && pause(false) && rig.Advance(ShortFrame));
    CHECK(rig.IsIn("Calm"));
}

TEST(SkeletalMeshEditorAdvance_ReentryUsesTheAdvancedTime) {
    EditorRig rig;
    StateGraphSpec spec;
    spec.seconds = 0.0f;
    spec.minReentry = Reentry;
    REQUIRE(rig.PlayStates(spec) && rig.Advance(ShortFrame));
    REQUIRE(rig.Set("Run", true) && rig.Advance(ShortFrame) && rig.IsIn("Fast"));
    REQUIRE(rig.Set("Run", false) && rig.Set("Rest", true) && rig.Advance(ShortFrame) &&
            rig.IsIn("Calm"));
    REQUIRE(rig.Set("Run", true) && rig.Set("Rest", false) && rig.PassWorldTime() &&
            rig.Advance(ShortFrame));
    CHECK(rig.IsIn("Calm"));
    REQUIRE(rig.Advance(Reentry) && rig.Advance(ShortFrame));
    CHECK(rig.IsIn("Fast"));
}

// 미리 보기 World는 Tick으로도 돌 수 있다. 어느 쪽으로 진행해도 시계는 하나다.
TEST(SkeletalMeshEditorAdvance_PreviewWorld) {
    EditorRig rig(WorldKind::Preview);
    StateGraphSpec main;
    main.takesRequests = true;
    REQUIRE(rig.PlayStates(main) && rig.Advance(ShortFrame) && rig.Tick(ShortFrame));
    REQUIRE(rig.Request("Go") && rig.PassWorldTime() && rig.Advance(ShortFrame));
    CHECK(rig.IsIn("Fast"));
}

// 캐릭터 이동이 먼저 진행해도 그래프의 시계가 간다. 이어지는 진행은 다시 세지 않는다.
TEST(SkeletalMeshEditorAdvance_RootMotionMovesTheClock) {
    EditorRig rig(WorldKind::Preview);
    StateGraphSpec spec;
    spec.seconds = 0.0f;
    spec.minReentry = Reentry;
    const auto move = [&](double seconds) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            (void)c.AdvanceRootMotion(seconds);
            return true;
        });
    };
    REQUIRE(rig.SetMode(RootMotionMode::Everything) && rig.PlayStates(spec) &&
            rig.Advance(ShortFrame));
    REQUIRE(rig.Set("Run", true) && rig.Advance(ShortFrame) && rig.IsIn("Fast"));
    REQUIRE(rig.Set("Run", false) && rig.Set("Rest", true) && rig.Advance(ShortFrame) &&
            rig.IsIn("Calm"));
    REQUIRE(rig.Set("Run", true) && rig.Set("Rest", false) && rig.PassWorldTime());
    REQUIRE(move(Reentry * 0.5) && rig.Advance(Reentry * 0.5) && rig.IsIn("Calm"));
    REQUIRE(rig.PassWorldTime() && move(ShortFrame));
    CHECK(rig.IsIn("Calm"));
    REQUIRE(move(Reentry * 0.5));
    CHECK(rig.IsIn("Fast"));
}

// pose 확정 알림의 처리기가 다시 부르면 끝없이 진행한다.
TEST(SkeletalMeshEditorAdvance_RefusesInsideThePoseNotice) {
    EditorRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Advance(ShortFrame));
    SkeletalMeshComponent* mesh = nullptr;
    uint32 refused = 0;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        mesh = &c;
        return c
            .RegisterOnBoneTransformsFinalized(Delegate<void()>::CreateLambda([&]() noexcept {
                refused += ErrorOf(mesh->AdvanceInEditor(ShortFrame)) == ErrorCode::Busy ? 1 : 0;
            }))
            .IsOk();
    }));
    REQUIRE(rig.Advance(ShortFrame));
    CHECK(refused == 1);
    REQUIRE(rig.Advance(ShortFrame));
    CHECK(refused == 2);
}

TEST(SkeletalMeshEditorAdvance_Errors) {
    EditorRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewGraph(spec)) && rig.Advance(ShortFrame));
    for (const double seconds : {-ShortFrame, platform::PlatformMath::Infinity<double>(),
                                 platform::PlatformMath::QuietNaN<double>()}) {
        CHECK(rig.AdvanceError(seconds) == ErrorCode::InvalidArgument);
    }

    // 이벤트 처리기 안에서는 진행하지 않는다.
    uint32 refused = 0;
    auto advance = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent&) noexcept {
        refused += ErrorOf(c.AdvanceInEditor(ShortFrame)) == ErrorCode::Busy ? 1 : 0;
    };
    REQUIRE(rig.OnEvent(advance) && rig.Advance(0.25));
    CHECK(refused == 1 && rig.CountOf(Phase::Triggered, "step") == 1);

    EditorRig game(WorldKind::Game);
    REQUIRE(game.ready);
    CHECK(game.AdvanceError(ShortFrame) == ErrorCode::Unsupported);

    // Actor에 넣지 않은 컴포넌트는 등록하지 않았다.
    World& world = *rig.fixture.world;
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    auto created = world.Objects().NewObject<SkeletalMeshComponent>(
        world.Access(), ObjectTypeIdOf<SkeletalMeshComponent>(), {}, {},
        permit.Value().CreationKey());
    permit.Value().Release();
    REQUIRE(created);
    CHECK(world.With<SkeletalMeshComponent>(
        created.Value().Handle(), [](SkeletalMeshComponent& c) noexcept {
            CHECK(!c.IsRegistered() && ErrorOf(c.AdvanceInEditor(0.0)) == ErrorCode::NotReady);
        }));
}

} // namespace skeletal_mesh_editor_advance_tests_file
} // namespace rocks::test

#endif
