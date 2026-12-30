#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/World.h>

// 셀 스트리밍 소스 제공자 목록 시험이다(Docs/Design/WorldStreaming 4.2절): 등록 순서대로 모으고,
// 모으는 중에는 목록을 바꿀 수 없고, 실패하면 모은 것을 남기지 않으며, 끝난 객체는 부르지 않는다.
using namespace rocks;
namespace world_streaming_source_tests_file {

namespace {

// x 자리에 소스 하나를 내는 제공자다.
class PointProvider final : public IStreamingSourceProvider {
public:
    explicit PointProvider(double x) noexcept : x_(x) {
    }

    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        ++calls;
        if (world != nullptr) {
            added = world->AddStreamingSourceProvider(const_cast<PointProvider&>(*this)).Error();
            removed =
                world->RemoveStreamingSourceProvider(const_cast<PointProvider&>(*this)).Error();
            Array<StreamingSource> nested(out.GetAllocator());
            collected = world->CollectStreamingSources(nested).Error();
        }

        StreamingSource source(out.GetAllocator());
        source.location.x = x_;
        if (auto pushed = out.TryPushBack(Move(source)); !pushed) {
            return pushed;
        }

        return failure == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(failure);
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return owner;
    }

    bool IsPlayerView() const noexcept override {
        return player;
    }

    bool ReplacesPlayerViews() const noexcept override {
        return replacesPlayers;
    }

    bool player = false;
    bool replacesPlayers = false;
    ObjectHandle owner;
    ErrorCode failure = ErrorCode::None;
    // 있으면 모으는 중에 목록을 바꿔 보고 오류를 적는다.
    World* world = nullptr;
    mutable uint32 calls = 0;
    mutable ErrorCode added = ErrorCode::None;
    mutable ErrorCode removed = ErrorCode::None;
    mutable ErrorCode collected = ErrorCode::None;

private:
    double x_ = 0.0;
};

struct SourceFixture {
    SourceFixture() noexcept : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "StreamingSources";
        desc.context = {0x5352435344ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk();
        }
    }

    ~SourceFixture() {
        if (ready) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

TEST(WorldStreamingSource_CollectsInOrder) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    PointProvider first(1.0);
    PointProvider second(2.0);
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.IsEmpty());
    REQUIRE(world.AddStreamingSourceProvider(first));
    REQUIRE(world.AddStreamingSourceProvider(second));
    CHECK(world.AddStreamingSourceProvider(first).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 2);
    CHECK(sources[0].location.x == 1.0 && sources[1].location.x == 2.0);

    // 뒤에 이어 붙이고, 뺀 제공자는 부르지 않는다.
    REQUIRE(world.RemoveStreamingSourceProvider(first));
    CHECK(world.RemoveStreamingSourceProvider(first).Error() == ErrorCode::NotFound);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.Size() == 3 && sources[2].location.x == 2.0);
    CHECK(first.calls == 1 && second.calls == 2);
    REQUIRE(world.RemoveStreamingSourceProvider(second));
}

// 플레이어를 대신하는 제공자가 있는 동안 플레이어 제공자만 부르지 않는다(WSD22). 등록 순서는
// 상관없고 모을 때마다 다시 묻는다.
TEST(WorldStreamingSource_ReplacesPlayerViews) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    PointProvider player(1.0);
    player.player = true;
    PointProvider component(2.0);
    PointProvider editor(3.0);
    REQUIRE(world.AddStreamingSourceProvider(player));
    REQUIRE(world.AddStreamingSourceProvider(component));
    REQUIRE(world.AddStreamingSourceProvider(editor));
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.Size() == 3);

    editor.replacesPlayers = true;
    sources.Clear();
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 2);
    CHECK(sources[0].location.x == 2.0 && sources[1].location.x == 3.0);
    CHECK(player.calls == 1);

    editor.replacesPlayers = false;
    sources.Clear();
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.Size() == 3 && player.calls == 2);
    REQUIRE(world.RemoveStreamingSourceProvider(player));
    REQUIRE(world.RemoveStreamingSourceProvider(component));
    REQUIRE(world.RemoveStreamingSourceProvider(editor));
}

TEST(WorldStreamingSource_RefusesChangesWhileCollecting) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    PointProvider provider(1.0);
    provider.world = &world;
    REQUIRE(world.AddStreamingSourceProvider(provider));
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(provider.added == ErrorCode::Busy && provider.removed == ErrorCode::Busy &&
          provider.collected == ErrorCode::Busy);
    CHECK(sources.Size() == 1);
    REQUIRE(world.RemoveStreamingSourceProvider(provider));
}

TEST(WorldStreamingSource_FailureKeepsOnlyEarlierSources) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    PointProvider good(1.0);
    PointProvider bad(2.0);
    bad.failure = ErrorCode::OutOfMemory;
    REQUIRE(world.AddStreamingSourceProvider(good));
    REQUIRE(world.AddStreamingSourceProvider(bad));
    Array<StreamingSource> sources(fixture.allocator);
    StreamingSource kept(fixture.allocator);
    kept.location.x = 9.0;
    REQUIRE(sources.TryPushBack(Move(kept)));
    CHECK(world.CollectStreamingSources(sources).Error() == ErrorCode::OutOfMemory);
    REQUIRE(sources.Size() == 1);
    CHECK(sources[0].location.x == 9.0);

    // 다시 부를 수 있다.
    bad.failure = ErrorCode::None;
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.Size() == 3);
    REQUIRE(world.RemoveStreamingSourceProvider(good));
    REQUIRE(world.RemoveStreamingSourceProvider(bad));
}

// 등록을 풀지 못하고 끝난 객체의 제공자는 부르지 않고 목록에서 뺀다.
TEST(WorldStreamingSource_SkipsEndedOwner) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    auto next = world.SpawnActor<Actor>();
    REQUIRE(actor && next);
    PointProvider provider(1.0);
    provider.owner = actor.Value();
    REQUIRE(world.AddStreamingSourceProvider(provider));
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.Size() == 1);
    // 같은 주소를 다른 객체가 쓰면 새 등록이다.
    provider.owner = next.Value();
    REQUIRE(world.AddStreamingSourceProvider(provider));
    CHECK(world.AddStreamingSourceProvider(provider).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.DestroyActor(next.Value()));
    REQUIRE(world.Settle());
    sources.Clear();
    REQUIRE(world.CollectStreamingSources(sources));
    CHECK(sources.IsEmpty() && provider.calls == 1);
    CHECK(world.RemoveStreamingSourceProvider(provider).Error() == ErrorCode::NotFound);
}

} // namespace world_streaming_source_tests_file
