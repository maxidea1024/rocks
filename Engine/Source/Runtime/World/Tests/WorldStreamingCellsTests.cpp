#include <TestSupport/Test.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Streaming/IStreamingCellLocator.h>
#include <World/World.h>

// 자리의 스트리밍 셀을 묻는 World API 시험이다(Docs/Design/GameNetworking 7.29절). 셀을 고르는
// 규칙은 WorldStreaming 모듈의 시험이 본다.
namespace world_streaming_cells_tests_file {

namespace {

using namespace rocks;

struct CellsFixture {
    CellsFixture() noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "StreamingCells";
        desc.context = {0x5753434cull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created && created.Value()->Initialize()) {
            world = Move(created.Value());
        }
    }

    ~CellsFixture() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(types.Shutdown().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

struct Locator final : IStreamingCellLocator {
    Result<void> AppendCellLevelsAt(const Vec3d& place,
                                    Array<ObjectHandle>& out) const noexcept override {
        asked = place;
        ++calls;
        return error == ErrorCode::None ? out.TryPushBack(level) : Result<void>::Failure(error);
    }

    ObjectHandle level;
    ErrorCode error = ErrorCode::None;
    mutable Vec3d asked;
    mutable uint32 calls = 0;
};

} // namespace

// 스트리밍을 쓰지 않는 World에는 셀이 없다. 하나만 달 수 있고, 떼면 다른 것을 단다.
TEST(WorldStreamingCells_AskTheOneLocator) {
    CellsFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    Array<ObjectHandle> out(fixture.allocator);
    REQUIRE(world.AppendStreamingCellLevels(Vec3d(1.0, 2.0, 3.0), out));
    CHECK(out.IsEmpty());

    Locator first;
    Locator second;
    auto level = world.CreateLevel("Cell");
    REQUIRE(level);
    first.level = level.Value();
    REQUIRE(world.SetStreamingCellLocator(&first));
    CHECK(world.SetStreamingCellLocator(&second).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.AppendStreamingCellLevels(Vec3d(1.0, 2.0, 3.0), out));
    REQUIRE(world.AppendStreamingCellLevels(Vec3d(4.0, 5.0, 6.0), out));
    CHECK((out.Size() == 2 && out[0] == level.Value() && out[1] == level.Value()));
    CHECK((first.asked == Vec3d(4.0, 5.0, 6.0) && first.calls == 2 && second.calls == 0));
    first.error = ErrorCode::OutOfMemory;
    CHECK(world.AppendStreamingCellLevels(Vec3d(), out).Error() == ErrorCode::OutOfMemory);

    REQUIRE(world.SetStreamingCellLocator(nullptr));
    REQUIRE(world.SetStreamingCellLocator(nullptr)); // 없는 것을 떼도 된다
    REQUIRE(world.AppendStreamingCellLevels(Vec3d(), out));
    CHECK((out.Size() == 2 && first.calls == 3));
    REQUIRE(world.SetStreamingCellLocator(&second));
    REQUIRE(world.AppendStreamingCellLevels(Vec3d(), out));
    CHECK(second.calls == 1);
    REQUIRE(world.SetStreamingCellLocator(nullptr));
}

} // namespace world_streaming_cells_tests_file
