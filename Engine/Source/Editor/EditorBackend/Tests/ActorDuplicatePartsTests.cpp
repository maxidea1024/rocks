#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorDuplicateContext.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 함께 복제하는 일부와 등록 전 hook의 시험이다(Docs/Design/Terrain 19.3절): 일부를 더하기, 목록에도
// 있는 일부, 거부, 되돌리기, hook의 때와 차례와 실패, 새 Guid의 범위.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace actor_duplicate_parts_tests_file {

using editor::ActorDuplicateOptions;
using editor::DuplicateActorsRecorded;
using editor::RegistryEditing;
using editor::TransactionHistory;
using editor::TransactionScope;

namespace {

constexpr usize MaxLinks = 8;
constexpr usize MaxCalls = 32;
constexpr Guid OldGuid{0x11, 0x22};
constexpr StringView HookLabel = "Named by the hook";

// part가 owner의 일부다.
struct PartLink {
    ObjectHandle owner{};
    ObjectHandle part{};
};

// OnDuplicated 한 번이 본 것이다.
struct HookCall {
    ObjectHandle copy{};
    ObjectHandle source{};
    bool isComponent = false;
    bool hasLabel = false;
    bool registered = false;
    Vec3d location{};
    Guid fresh{};
    Guid again{};
    Guid other{};
    bool nullStaysNull = false;
    bool refusesStranger = false;
};

struct PartsWatch {
    PartLink links[MaxLinks];
    usize linkCount = 0;
    HookCall calls[MaxCalls];
    usize callCount = 0;
    // 0이 아니면 그 차례의 hook이 실패한다(1부터).
    usize failAt = 0;
    // 참이면 Actor의 hook이 이름을 HookLabel로 바꾼다.
    bool relabel = false;
    // 사본이 아닌 Actor다.
    ObjectHandle stranger{};
};

PartsWatch g_parts;

Result<void> AppendLinked(ObjectHandle owner, Array<ObjectHandle>& out) noexcept {
    for (usize index = 0; index < g_parts.linkCount; ++index) {
        if (g_parts.links[index].owner == owner) {
            if (auto pushed = out.TryPushBack(g_parts.links[index].part); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RecordHook(ActorDuplicateContext& context, ObjectHandle actor,
                        HookCall& call) noexcept {
    const auto fresh = [&](ObjectHandle owner, const Guid& old) noexcept {
        auto made = context.FreshGuid(owner, old);
        return made ? made.Value() : Guid{};
    };
    call.source = context.SourceOf(actor);
    call.fresh = fresh(actor, OldGuid);
    call.again = fresh(actor, OldGuid);
    call.other = fresh(actor, Guid{0x33, 0x44});
    auto none = context.FreshGuid(actor, Guid{});
    call.nullStaysNull = none && none.Value() == Guid{};
    auto stranger = context.FreshGuid(g_parts.stranger, OldGuid);
    call.refusesStranger = !stranger && stranger.Error() == ErrorCode::InvalidArgument &&
                           context.SourceOf(g_parts.stranger).IsNull();
    if (g_parts.callCount < MaxCalls) {
        g_parts.calls[g_parts.callCount] = call;
    }

    ++g_parts.callCount;
    return g_parts.callCount == g_parts.failAt ? Result<void>::Failure(ErrorCode::TypeMismatch)
                                               : Result<void>::Success();
}

Result<void> RecordActorHook(ActorDuplicateContext& context, Actor& actor) noexcept {
    HookCall call;
    call.copy = actor.Handle();
    call.hasLabel = !actor.Label().IsEmpty();
    auto placed = actor.GetWorld().With<SceneComponent>(actor.RootComponent(),
                                                        [&call](SceneComponent& root) noexcept {
                                                            call.location = root.WorldLocation();
                                                            call.registered = root.IsRegistered();
                                                        });
    if (!placed) {
        return placed;
    }

    if (g_parts.relabel) {
        if (auto labeled = actor.SetLabel(HookLabel); !labeled) {
            return labeled;
        }
    }

    return RecordHook(context, actor.Handle(), call);
}

// 일부를 가질 수 있는 Actor다.
class BoardActor final : public Actor {
    ROCKS_NATIVE_TYPE(BoardActor, Actor, 0x6a3e90d17c52b84full, 0x91f4c7028de36ba5ull)

public:
    explicit BoardActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept override {
        return AppendLinked(Handle(), out);
    }

    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override {
        return RecordActorHook(context, *this);
    }
};

// 혼자서는 복제할 수 없는 Actor다. 일부를 가질 수도 있다.
class PieceActor final : public Actor {
    ROCKS_NATIVE_TYPE(PieceActor, Actor, 0x2d85f1b6097ce43aull, 0xc70b6e59a1d2834full)

public:
    explicit PieceActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    bool CanBeDuplicated() const noexcept override {
        return false;
    }

    Result<void> AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept override {
        return AppendLinked(Handle(), out);
    }

    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override {
        return RecordActorHook(context, *this);
    }
};

class HookedComponent final : public Component {
    ROCKS_NATIVE_TYPE(HookedComponent, Component, 0xb91c4a7e3f60d258ull, 0x5e27d08b4c9af163ull)

public:
    explicit HookedComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override {
        HookCall call;
        call.copy = Handle();
        call.isComponent = true;
        call.registered = IsRegistered();
        return RecordHook(context, GetOwner(), call);
    }
};

struct PartsFixture {
    PartsFixture() noexcept : types(allocator), modules(types, allocator) {
        g_parts = {};
        registered = RegisterWorldTypes(modules).IsOk();
        Register<BoardActor>();
        Register<PieceActor>();
        Register<HookedComponent>();
        WorldDesc desc;
        desc.name = "ActorDuplicateParts";
        desc.context = {0x44555050ull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~PartsFixture() {
        editing.Reset();
        world.Reset();
        while (tokenCount > 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
        g_parts = {};
    }

    template <class T>
    void Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        registered = registered && token.IsOk();
        if (token) {
            tokens[tokenCount++] = token.Value();
        }
    }

    bool Start() noexcept {
        if (!registered || !world || !editing || !world->Initialize() || !editing->Start()) {
            return false;
        }

        g_parts.stranger = Spawn<BoardActor>("Stranger", Vec3d::Zero());
        return !g_parts.stranger.IsNull();
    }

    template <class T>
    ObjectHandle Spawn(StringView label, const Vec3d& location, bool transient = false) noexcept {
        SpawnParams params;
        params.transient = transient;
        auto actor = world->SpawnActor<T>(params);
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        auto set = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            auto rooted = value.SetRootComponent(root.Value());
            if (!rooted) {
                return rooted;
            }

            return value.SetLabel(label);
        });
        auto placed =
            world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(location);
            });
        return set && placed ? actor.Value() : ObjectHandle{};
    }

    static void Link(ObjectHandle owner, ObjectHandle part) noexcept {
        g_parts.links[g_parts.linkCount++] = PartLink{owner, part};
    }

    usize ActorCount() noexcept {
        usize count = 0;
        world->ForEachActor(
            [&](ObjectHandle actor) noexcept { count += world->IsPendingDestroy(actor) ? 0 : 1; });
        return count;
    }

    template <usize Count>
    Result<void> Duplicate(const ObjectHandle (&sources)[Count], ObjectHandle (&copies)[Count],
                           const Vec3d& offset = {}) noexcept {
        TransactionScope scope(editing->History(), "Duplicate Actors");
        ActorDuplicateOptions options;
        options.offset = offset;
        return DuplicateActorsRecorded(editing->History(), *world, sources, options, copies);
    }

    // source의 사본이 받은 Actor hook이다. 없으면 null이다.
    static const HookCall* CallOf(ObjectHandle source) noexcept {
        for (usize index = 0; index < g_parts.callCount && index < MaxCalls; ++index) {
            if (g_parts.calls[index].source == source && !g_parts.calls[index].isComponent) {
                return &g_parts.calls[index];
            }
        }

        return nullptr;
    }

    // 실패하고 아무것도 남지 않는지다.
    template <usize Count>
    bool Refuses(const ObjectHandle (&sources)[Count], ErrorCode error) noexcept {
        const usize count = ActorCount();
        const usize undo = editing->History().UndoCount();
        ObjectHandle copies[Count];
        for (ObjectHandle& copy : copies) {
            copy = sources[0];
        }

        const Result<void> made = Duplicate(sources, copies);
        bool empty = true;
        for (const ObjectHandle copy : copies) {
            empty = empty && copy.IsNull();
        }

        return !made && made.Error() == error && world->Settle() && empty &&
               ActorCount() == count && editing->History().UndoCount() == undo;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[3] = {};
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

} // namespace

// 일부와 일부의 일부가 함께 생기고, 기록 하나로 사라지고 돌아온다.
TEST(ActorDuplicate_PartsComeAlong) {
    PartsFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle board = fixture.Spawn<BoardActor>("Board", Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle piece = fixture.Spawn<PieceActor>("Piece", Vec3d(2.0, 0.0, 0.0));
    const ObjectHandle inner = fixture.Spawn<PieceActor>("Inner", Vec3d(3.0, 0.0, 0.0));
    REQUIRE(!board.IsNull() && !piece.IsNull() && !inner.IsNull());
    fixture.Link(board, piece);
    fixture.Link(piece, inner);
    const usize count = fixture.ActorCount();
    const ObjectHandle sources[] = {board};
    ObjectHandle copies[1];
    g_parts.relabel = true;
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(0.0, 5.0, 0.0)));
    CHECK(fixture.ActorCount() == count + 3);
    CHECK(g_parts.callCount == 3);
    const HookCall* boardCall = fixture.CallOf(board);
    const HookCall* pieceCall = fixture.CallOf(piece);
    const HookCall* innerCall = fixture.CallOf(inner);
    REQUIRE(boardCall != nullptr && pieceCall != nullptr && innerCall != nullptr);
    CHECK(boardCall->copy == copies[0]);
    CHECK((boardCall->location == Vec3d(1.0, 5.0, 0.0)));
    CHECK((pieceCall->location == Vec3d(2.0, 5.0, 0.0)));
    CHECK((innerCall->location == Vec3d(3.0, 5.0, 0.0)));
    // 한 묶음은 같은 옛 값에 같은 새 값을 받는다.
    CHECK(boardCall->fresh == pieceCall->fresh);
    CHECK(boardCall->fresh == innerCall->fresh);
    // hook이 저장하는 값을 바꾸면 기록에도 든다.
    const ObjectHandle made[] = {boardCall->copy, pieceCall->copy, innerCall->copy};
    const auto hookLabelsKept = [&]() noexcept {
        bool kept = true;
        for (const ObjectHandle copy : made) {
            auto same = fixture.world->With<Actor>(
                copy, [](Actor& actor) noexcept { return actor.Label() == HookLabel; });
            kept = kept && same && same.Value();
        }

        return kept;
    };
    CHECK(hookLabelsKept());

    TransactionHistory& history = fixture.editing->History();
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.ActorCount() == count);
    REQUIRE(history.Redo());
    CHECK(fixture.ActorCount() == count + 3);
    // 되돌리기는 hook을 부르지 않는다.
    CHECK(g_parts.callCount == 3);
    CHECK(hookLabelsKept());
}

// 목록에도 있는 일부는 한 번만 복제하고 그 자리에 사본을 준다. 차례는 상관없다.
TEST(ActorDuplicate_PartsInTheList) {
    PartsFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle board = fixture.Spawn<BoardActor>("Board", Vec3d::Zero());
    const ObjectHandle first = fixture.Spawn<PieceActor>("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn<PieceActor>("Second", Vec3d::Zero());
    fixture.Link(board, first);
    fixture.Link(board, second);
    const usize count = fixture.ActorCount();
    const ObjectHandle sources[] = {second, board};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(fixture.ActorCount() == count + 3);
    const HookCall* boardCall = fixture.CallOf(board);
    const HookCall* firstCall = fixture.CallOf(first);
    const HookCall* secondCall = fixture.CallOf(second);
    REQUIRE(boardCall != nullptr && firstCall != nullptr && secondCall != nullptr);
    CHECK(secondCall->copy == copies[0]);
    CHECK(boardCall->copy == copies[1]);
    CHECK(boardCall->fresh == secondCall->fresh);
    CHECK(boardCall->fresh == firstCall->fresh);
}

TEST(ActorDuplicate_PartsRefusals) {
    PartsFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle board = fixture.Spawn<BoardActor>("Board", Vec3d::Zero());
    const ObjectHandle other = fixture.Spawn<BoardActor>("Other", Vec3d::Zero());
    const ObjectHandle piece = fixture.Spawn<PieceActor>("Piece", Vec3d::Zero());
    const ObjectHandle passing = fixture.Spawn<PieceActor>("Passing", Vec3d::Zero(), true);
    REQUIRE(!board.IsNull() && !other.IsNull() && !piece.IsNull() && !passing.IsNull());

    // 주인 없이 고른 일부다.
    const ObjectHandle alone[] = {piece};
    CHECK(fixture.Refuses(alone, ErrorCode::Unsupported));
    const ObjectHandle unrelated[] = {piece, board};
    CHECK(fixture.Refuses(unrelated, ErrorCode::Unsupported));

    // 저장하지 않는 일부다.
    const ObjectHandle one[] = {board};
    fixture.Link(board, passing);
    CHECK(fixture.Refuses(one, ErrorCode::Unsupported));

    // 둘이 나눠 가진 일부다.
    g_parts.linkCount = 0;
    fixture.Link(board, piece);
    fixture.Link(other, piece);
    const ObjectHandle both[] = {board, other};
    CHECK(fixture.Refuses(both, ErrorCode::InvalidArgument));

    // 같은 일부를 두 번 준다.
    g_parts.linkCount = 0;
    fixture.Link(board, piece);
    fixture.Link(board, piece);
    CHECK(fixture.Refuses(one, ErrorCode::InvalidArgument));

    // 자기의 일부다.
    g_parts.linkCount = 0;
    fixture.Link(board, board);
    CHECK(fixture.Refuses(one, ErrorCode::InvalidArgument));
    g_parts.linkCount = 0;
    fixture.Link(board, other);
    fixture.Link(other, board);
    CHECK(fixture.Refuses(one, ErrorCode::InvalidArgument));
    CHECK(g_parts.callCount == 0);
}

// hook은 값과 이름과 자리를 다 쓴 뒤, 등록하기 전에 Actor, component 차례로 온다.
TEST(ActorDuplicate_HookTiming) {
    PartsFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn<BoardActor>("First", Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle second = fixture.Spawn<BoardActor>("Second", Vec3d(2.0, 0.0, 0.0));
    REQUIRE(fixture.world->AddComponent<HookedComponent>(first));
    REQUIRE(fixture.world->AddComponent<HookedComponent>(second));
    const ObjectHandle sources[] = {first, second};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(10.0, 0.0, 0.0)));
    REQUIRE(g_parts.callCount == 4);
    for (usize index = 0; index < 4; ++index) {
        const HookCall& call = g_parts.calls[index];
        const usize actor = index / 2;
        CHECK(call.isComponent == (index % 2 == 1));
        CHECK(call.source == sources[actor]);
        CHECK(!call.registered);
        CHECK((!(call.fresh == Guid{}) && !(call.fresh == OldGuid)));
        CHECK(call.fresh == call.again);
        CHECK(!(call.fresh == call.other));
        CHECK(call.nullStaysNull);
        CHECK(call.refusesStranger);
        if (!call.isComponent) {
            CHECK(call.copy == copies[actor]);
            CHECK(call.hasLabel);
            CHECK((call.location == Vec3d(11.0 + static_cast<double>(actor), 0.0, 0.0)));
        }
    }

    // component는 자기 Actor와 같은 묶음이고, 따로 고른 Actor는 다른 묶음이다.
    CHECK(g_parts.calls[0].fresh == g_parts.calls[1].fresh);
    CHECK(g_parts.calls[2].fresh == g_parts.calls[3].fresh);
    CHECK(!(g_parts.calls[0].fresh == g_parts.calls[2].fresh));
}

// 어느 hook이 실패해도 사본이 남지 않는다. 형이 아니라는 오류도 삼키지 않는다.
TEST(ActorDuplicate_HookFailureLeavesNothing) {
    PartsFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle board = fixture.Spawn<BoardActor>("Board", Vec3d::Zero());
    REQUIRE(fixture.world->AddComponent<HookedComponent>(board));
    const ObjectHandle one[] = {board};
    for (const usize failAt : {usize{1}, usize{2}}) {
        g_parts.callCount = 0;
        g_parts.failAt = failAt;
        CHECK(fixture.Refuses(one, ErrorCode::TypeMismatch));
        CHECK(g_parts.callCount == failAt);
    }

    g_parts.failAt = 0;
    ObjectHandle copies[1];
    CHECK(fixture.Duplicate(one, copies));
}

} // namespace actor_duplicate_parts_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
