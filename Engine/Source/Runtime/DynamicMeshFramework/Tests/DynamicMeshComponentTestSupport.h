#pragma once

// 편집 메시 컴포넌트 시험의 공용 틀이다(Docs/Design/DynamicMesh 6.7절).
#include "MeshConversionTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMeshBytes.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>
#include <Object/PropertyPath.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace dynamic_mesh_component_test {

using namespace rocks;
using namespace rocks::mesh_conversion_test;

class ErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors += event.level == LogLevel::Error ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// Error의 수를 센다.
class ErrorLogs {
public:
    ErrorLogs() noexcept : logs_(allocator_, Config()), installed_(logs_) {
        ready = logs_.Start().IsOk() && logs_.AddSink(counter_).IsOk();
    }

    uint32 Count() noexcept {
        (void)logs_.Pump();
        return counter_.errors;
    }

    bool ready = false;

private:
    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    ErrorCounter counter_;
    SystemAllocator allocator_;
    LogSystem logs_;
    LogInstallScope installed_;
};

// 저장할 때와 같은 byte인지로 두 메시를 견준다. 번호, 이웃, 층이 모두 같아야 참이다.
inline bool IsSameMesh(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> leftBytes(allocator);
    Array<uint8> rightBytes(allocator);
    CHECK(WriteDynamicMesh(left, leftBytes) && WriteDynamicMesh(right, rightBytes));
    return leftBytes.Size() == rightBytes.Size() &&
           platform::MemoryEquals(leftBytes.Data(), rightBytes.Data(), leftBytes.Size());
}

// component의 컴포넌트에 change를 부르고 그 결과를 준다.
template <class Change>
Result<void> EditComponent(World& world, ObjectHandle component, Change&& change) noexcept {
    return world.With<DynamicMeshComponent>(component, change);
}

// 최상위 필드 name의 id다.
inline Guid FieldOf(TypeRegistry& types, StringView name) noexcept {
    PropertyPathBuffer path;
    auto lease = types.Acquire(ObjectTypeIdOf<DynamicMeshComponent>());
    const bool found = lease && ParsePropertyPath(lease.Value(), name, path);
    CHECK(found);
    return found ? path.View().steps[0].fieldId : Guid{};
}

// 렌더 장면이 없는 World와 컴포넌트 하나다. 컴포넌트는 저장할 수 있는 레벨에 있다.
//
// 사용 예:
//   ComponentBench bench;
//   REQUIRE(bench.ready);
//   REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
//       BuildGrid(mesh, 2, 2);
//       return Result<void>::Success();
//   }));
struct ComponentBench {
    // World는 worldAllocator를 쓴다. 할당 실패를 넣는 시험은 끝날 때 world를 비운다.
    explicit ComponentBench(WorldKind kind = WorldKind::Game,
                            Allocator* worldAllocator = nullptr) noexcept
        : types(allocator), modules(types, allocator) {
        if (!RegisterDynamicMeshFrameworkTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "DynamicMeshComponentTests";
        desc.context = {0x44594e4d, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto made = UniquePtr<World>::TryMake(
            allocator, worldAllocator != nullptr ? *worldAllocator : allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        world = Move(made.Value());
        if (kind == WorldKind::Game && !world->BeginPlay()) {
            return;
        }

        auto created = world->CreateLevel("Rocks");
        if (!created) {
            return;
        }

        level = created.Value();
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<Actor>(params);
        auto added = actor ? world->AddComponent<DynamicMeshComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (added) {
            component = added.Value();
            ready = true;
        }
    }

    ~ComponentBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    template <class Change>
    Result<void> Edit(Change&& change) noexcept {
        return EditComponent(*world, component, change);
    }

    template <class Change>
    Result<void> EditMesh(Change&& change) noexcept {
        return Edit([&](DynamicMeshComponent& mesh) noexcept { return mesh.EditMesh(change); });
    }

    // read(컴포넌트)를 부른다. 컴포넌트가 없으면 시험이 실패한다.
    template <class Read>
    void Look(Read&& read) noexcept {
        CHECK(world->With<DynamicMeshComponent>(
            component, [&](DynamicMeshComponent& mesh) noexcept { read(mesh); }));
    }

    // 지금 메시의 사본이다.
    DynamicMesh Copy() noexcept {
        DynamicMesh copy(allocator);
        Look([&](const DynamicMeshComponent& mesh) noexcept {
            CHECK(copy.CopyFrom(mesh.GetMesh()));
        });
        return copy;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle level;
    ObjectHandle component;
    bool ready = false;
};

} // namespace dynamic_mesh_component_test
