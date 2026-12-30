#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <StaticLightingTypes/LevelLightingPayload.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// 스트리밍 셀 편입 옵션 시험이다(Docs/Design/WorldStreaming 4.3.1·4.10절): 셀 번호를 Level 레코드가
// 기억하고, 셀과 함께 쓸 수 없는 옵션이면 World를 바꾸지 않고 거절한다.
using namespace rocks;
namespace world_level_streaming_cell_tests_file {

namespace {

constexpr AssetId MapAsset{Guid{0x43454c4c4d415000ull, 1}};
constexpr Guid SomeInstance{0x43454c4c00000000ull, 2};
constexpr int32 SomeCell = 3;

struct CellFixture {
    CellFixture() noexcept : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "LevelStreamingCell";
        desc.context = {0x4c56534cull, 1};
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

    ~CellFixture() {
        if (ready) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // Actor 하나가 든 편입 전 Level이다.
    Result<RootRef<Object>> MakeLevel() noexcept {
        using Out = Result<RootRef<Object>>;
        auto source = world->CreateLevel("Source");
        if (!source) {
            return Out::Failure(source.Error());
        }

        SpawnParams params;
        params.level = source.Value();
        if (auto actor = world->SpawnActor<Actor>(params); !actor) {
            return Out::Failure(actor.Error());
        }

        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), source.Value());
        if (!bytes) {
            return Out::Failure(bytes.Error());
        }

        if (auto destroyed = world->DestroyLevel(source.Value()); !destroyed) {
            return Out::Failure(destroyed.Error());
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Out::Failure(permit.Error());
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        return LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                               bytes.Value().View(), options);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool ready = false;
};

// World가 타입을 모르는 조명 결과다. 사라지면 released가 참이다.
class TestLightingPayload final : public LevelLightingPayload {
public:
    explicit TestLightingPayload(bool& releasedFlag) noexcept : released_(releasedFlag) {
    }

    ~TestLightingPayload() override {
        released_ = true;
    }

    const void* PayloadType() const noexcept override {
        return &released_;
    }

private:
    bool& released_;
};

LevelAdoptOptions CellOptions(int32 cell) noexcept {
    LevelAdoptOptions options;
    options.levelAsset = MapAsset;
    options.streamingCell = cell;
    return options;
}

} // namespace

// 셀 번호는 레코드에 남고, 셀이 아닌 Level은 NoStreamingCell, 이 World의 Level이 아니면
// StaleHandle이다.
TEST(LevelStreamingCell_RecordedAtAdoption) {
    CellFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    for (const int32 cell : {0, SomeCell, NoStreamingCell}) {
        auto root = fixture.MakeLevel();
        REQUIRE(root);
        const ObjectHandle level = root.Value().Handle();
        CHECK(world.GetLevelStreamingCell(level).Error() == ErrorCode::StaleHandle);
        REQUIRE(world.AdoptLevel(Move(root.Value()), CellOptions(cell)));
        auto stored = world.GetLevelStreamingCell(level);
        CHECK(stored && stored.Value() == cell);
        CHECK(world.MainLevel() != level);
        REQUIRE(world.DestroyLevel(level));
        // 파괴를 기다리는 동안은 아직 이 World의 Level이다.
        auto pending = world.GetLevelStreamingCell(level);
        CHECK(pending && pending.Value() == cell);
        REQUIRE(world.Settle());
        CHECK(world.GetLevelStreamingCell(level).Error() == ErrorCode::StaleHandle);
    }

    auto created = world.CreateLevel("Plain");
    REQUIRE(created);
    auto plain = world.GetLevelStreamingCell(created.Value());
    CHECK(plain && plain.Value() == NoStreamingCell);
    CHECK(world.GetLevelStreamingCell(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
}

// baseNavigation은 셀의 값만 남고, 셀이 아닌 Level은 거짓을 줘도 참이다.
TEST(LevelStreamingCell_BaseNavigationRecorded) {
    CellFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    struct Case {
        int32 cell;
        bool given;
        bool expected;
    };

    for (const Case& each : {Case{SomeCell, true, true}, Case{SomeCell, false, false},
                             Case{NoStreamingCell, false, true}}) {
        auto root = fixture.MakeLevel();
        REQUIRE(root);
        const ObjectHandle level = root.Value().Handle();
        CHECK(world.IsLevelBaseNavigation(level).Error() == ErrorCode::StaleHandle);
        LevelAdoptOptions options = CellOptions(each.cell);
        options.baseNavigation = each.given;
        REQUIRE(world.AdoptLevel(Move(root.Value()), Move(options)));
        auto stored = world.IsLevelBaseNavigation(level);
        CHECK(stored && stored.Value() == each.expected);
        REQUIRE(world.DestroyLevel(level));
        // 등록 해제를 받는 쪽이 보므로 파괴를 기다리는 동안에도 읽힌다.
        auto pending = world.IsLevelBaseNavigation(level);
        CHECK(pending && pending.Value() == each.expected);
        REQUIRE(world.Settle());
        CHECK(world.IsLevelBaseNavigation(level).Error() == ErrorCode::StaleHandle);
    }

    auto created = world.CreateLevel("Plain");
    REQUIRE(created);
    auto plain = world.IsLevelBaseNavigation(created.Value());
    CHECK(plain && plain.Value());
}

// 함께 읽은 조명 결과는 Level이 있는 동안 World가 쥐고, 그 Level의 자료는 바꿀 수 없다. 자료 id나
// 레벨 인스턴스와 함께 주면 거절한다(Docs/Design/Ignis 14.17.6절).
TEST(LevelStreamingCell_HoldsLightingPayload) {
    constexpr AssetId LightingAsset{Guid{0x43454c4c4c495400ull, 1}};
    CellFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    for (const int32 cell : {SomeCell, NoStreamingCell}) {
        bool released = false;
        auto payload = SharedPtr<TestLightingPayload>::TryMake(fixture.allocator, released);
        REQUIRE(payload);
        const LevelLightingPayload* given = payload.Value().Get();
        LevelAdoptOptions options = CellOptions(cell);
        options.lightingPayload = Move(payload.Value());
        auto root = fixture.MakeLevel();
        REQUIRE(root);
        const ObjectHandle level = root.Value().Handle();
        REQUIRE(world.AdoptLevel(Move(root.Value()), Move(options)));
        {
            auto stored = world.GetLevelLightingPayload(level);
            CHECK((stored && stored.Value().Get() == given));
        }

        CHECK(world.SetLevelLightingData(level, LightingAsset).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!released);
        REQUIRE((world.DestroyLevel(level) && world.Settle()));
        CHECK(released);
        CHECK(world.GetLevelLightingPayload(level).Error() == ErrorCode::StaleHandle);
    }

    auto plain = fixture.MakeLevel();
    REQUIRE(plain);
    const ObjectHandle bare = plain.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(plain.Value()), CellOptions(SomeCell)));
    auto none = world.GetLevelLightingPayload(bare);
    CHECK((none && !none.Value()));

    for (const bool isInstance : {false, true}) {
        bool released = false;
        auto payload = SharedPtr<TestLightingPayload>::TryMake(fixture.allocator, released);
        REQUIRE(payload);
        LevelAdoptOptions options = CellOptions(NoStreamingCell);
        options.lightingPayload = Move(payload.Value());
        if (isInstance) {
            options.levelInstanceGuid = SomeInstance;
        } else {
            options.lightingData = LightingAsset;
        }

        auto root = fixture.MakeLevel();
        REQUIRE(root);
        const ObjectHandle level = root.Value().Handle();
        CHECK(world.AdoptLevel(Move(root.Value()), Move(options)).Error() ==
              ErrorCode::InvalidArgument);
        // 거절하면 options가 그대로 쥔다. World에는 남지 않는다.
        CHECK((!released && options.lightingPayload));
        options.lightingPayload.Reset();
        CHECK((released && !world.HasLevel(level)));
    }
}

// 음수 번호·주 Level·레벨 인스턴스·옮긴 레벨·레벨 에셋 없음은 InvalidArgument이고 World가
// 그대로다.
TEST(LevelStreamingCell_RejectsOtherOptions) {
    CellFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    constexpr uint32 Cases = 5;
    for (uint32 index = 0; index < Cases; ++index) {
        LevelAdoptOptions options = CellOptions(SomeCell);
        switch (index) {
        case 0:
            options.streamingCell = NoStreamingCell - 1;
            break;
        case 1:
            options.main = true;
            break;
        case 2:
            options.levelInstanceGuid = SomeInstance;
            break;
        case 3:
            options.levelTransform.translation = Vec3d(10.0, 0.0, 0.0);
            break;
        default:
            options.levelAsset = AssetId{};
            break;
        }

        auto root = fixture.MakeLevel();
        REQUIRE(root);
        const ObjectHandle level = root.Value().Handle();
        CHECK(world.AdoptLevel(Move(root.Value()), Move(options)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!world.HasLevel(level) && world.MainLevel() != level);
    }
}

} // namespace world_level_streaming_cell_tests_file
