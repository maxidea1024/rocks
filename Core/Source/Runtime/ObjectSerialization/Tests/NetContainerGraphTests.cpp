#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 원소 단위로 복제하는 컨테이너(Docs/Design/GameNetworking 6.16절)의 저장과 불러오기 시험이다. 보통
// Array·OrderedMap·OrderedSet처럼 저장하고, 원소 ID는 저장하지 않는다.
using namespace rocks;
using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedInventory;

namespace net_container_graph_tests_file {

TEST(NetContainerGraph_RoundTripsLikePlainContainers) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration bindings(types, allocator);
    REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
    REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
    REQUIRE(GeneratedType<ReplicatedInventory>::Register(types));
    ObjectRegistry source(allocator, types, {0x4e434752, 1});
    ObjectRegistry target(allocator, types, {0x4e434752, 2});
    const auto get = [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
        auto borrowed = objects.Resolve<ReplicatedInventory>(objects.OwnerAccess(), handle);
        CHECK(borrowed);
        return borrowed.Value().Get().Value(); // root가 붙들므로 빌린 뒤에도 쓴다
    };
    auto created = source.NewObject<ReplicatedInventory>(source.OwnerAccess(),
                                                         TypeIdOf<ReplicatedInventory>());
    REQUIRE(created);
    ReplicatedInventory& saved = *get(source, created.Value().Handle());
    for (int32 value : {4, 5, 6}) {
        ReplicatedHit hit(allocator);
        hit.damage = value;
        REQUIRE(hit.bones.TryPushBack(static_cast<uint8>(value)));
        REQUIRE(saved.hits.TryPushBack(Move(hit)));
        REQUIRE(saved.order.TryPushBack(value) && saved.tags.Add(value));
        REQUIRE(saved.bytes.TryPushBack(static_cast<uint8>(value)));
        String label(allocator);
        REQUIRE(label.TryAssign("slot"));
        REQUIRE(saved.labels.Insert(value, Move(label)));
        ReplicatedHit wound(allocator);
        wound.damage = value * 10;
        REQUIRE(saved.wounds.Insert(value, Move(wound)));
    }

    REQUIRE(saved.order.TryRemoveAt(0));
    auto bytes = SaveObjectGraph(allocator, source, source.OwnerAccess(), created.Value().Handle());
    REQUIRE(bytes);
    {
        auto loaded =
            LoadObjectGraph(allocator, target, types, target.OwnerAccess(), bytes.Value().View());
        REQUIRE(loaded);
        const ReplicatedInventory& read = *get(target, loaded.Value().Handle());
        REQUIRE(read.hits.Size() == 3 && read.order.Size() == 2 && read.bytes.Size() == 3);
        CHECK(read.hits[2].damage == 6 && read.hits[2].bones[0] == 6);
        CHECK(read.order[0] == 5 && read.order[1] == 6 && read.bytes[1] == 5);
        CHECK(read.order.IdAt(0) == 1 && read.order.IdAt(1) == 2);
        CHECK(read.labels.Count() == 3 && read.labels.Find(5)->View() == "slot");
        CHECK(read.tags.Contains(4) && read.tags.Count() == 3);
        CHECK(read.wounds.Count() == 3 && read.wounds.Find(6)->damage == 60);
        auto again =
            SaveObjectGraph(allocator, target, target.OwnerAccess(), loaded.Value().Handle());
        REQUIRE(again);
        CHECK(test::graph::SameBytes(bytes.Value().View(), again.Value().View()));
    }

    created.Value().Reset();
    REQUIRE(source.Shutdown(source.OwnerAccess()));
    REQUIRE(target.Shutdown(target.OwnerAccess()));
}

} // namespace net_container_graph_tests_file
