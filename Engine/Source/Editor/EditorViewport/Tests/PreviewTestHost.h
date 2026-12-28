#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 미리보기 장면 시험이 함께 쓰는 셸 서비스 대역이다.
namespace editor_viewport_test {

using namespace rocks;

// World 타입 등록부와 미리보기 World를 만드는 가짜 서비스다.
struct PreviewHost final : editor::PreviewWorldHost {
    PreviewHost() noexcept : types(allocator), modules(types, allocator), clients(allocator) {
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterWorldIntegrationTypes(modules).IsOk();
    }

    ~PreviewHost() {
        CHECK(clients.IsEmpty());
        CHECK(modules.Unregister().IsOk());
    }

    bool IsReady() const noexcept override {
        return ready;
    }

    Result<UniquePtr<World>> MakeWorld(StringView name) noexcept override {
        if (!ready) {
            return Result<UniquePtr<World>>::Failure(ErrorCode::NotReady);
        }

        WorldDesc desc;
        desc.name = name;
        desc.kind = WorldKind::Preview;
        desc.context = {0x5052455654455354ull, ++made};
        desc.subsystems = subsystems;
        auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (world) {
            if (auto initialized = world.Value()->Initialize(); !initialized) {
                return Result<UniquePtr<World>>::Failure(initialized.Error());
            }
        }

        return world;
    }

    Result<void> AddFrameClient(editor::PreviewWorldFrameClient& added) noexcept override {
        return refuseClient ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : clients.TryPushBack(&added);
    }

    void RemoveFrameClient(editor::PreviewWorldFrameClient& removed) noexcept override {
        for (usize index = 0; index < clients.Size(); ++index) {
            if (clients[index] == &removed) {
                CHECK(clients.TryRemoveAt(index));
                return;
            }
        }
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    // 지금 갱신을 받는 장면들이다(더한 차례).
    Array<editor::PreviewWorldFrameClient*> clients;
    // 만드는 World가 가질 subsystem이다(기본은 없음).
    Span<const WorldSubsystemType> subsystems;
    uint64 made = 0;
    bool registered = false;
    bool ready = true;
    bool refuseClient = false;
};

} // namespace editor_viewport_test
