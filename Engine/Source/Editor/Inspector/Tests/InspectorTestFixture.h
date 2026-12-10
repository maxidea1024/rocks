#pragma once

#include "../Private/InspectorSource.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/InspectorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Inspector 시험 공용 준비다(Docs/Design/RocksStrata 29.5절): 편집 World 하나, 그 문서(문서 표에
// 등록)와 편집 명령, 시험 Actor 타입.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::inspector_test_fixture {

inline constexpr double FrameSeconds = 1.0 / 60.0;

class InspectorActor final : public Actor {
    ROCKS_NATIVE_TYPE(InspectorActor, Actor, 0x5d0f2a7c94e13b68ull, 0xb2c6e41f08a97d35ull)

public:
    explicit InspectorActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 소멸: 문서 등록 해제 → 편집 명령 → 문서 → World → 등록 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<InspectorActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "InspectorSource";
        desc.context = {0x494e5350ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<editor::WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~Fixture() {
        if (document && started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk()) {
            return false;
        }

        started = documents.Register(*document).IsOk();
        return started;
    }

    editor::TransactionHistory& History() noexcept {
        return document->History();
    }

    // 문서·편집 명령과 함께 넘기는 대상이다(commands 없이 보려면 직접 만든다).
    editor::InspectorTargets Targets(Span<const ObjectHandle> objects) noexcept {
        return {.document = document.Get(), .commands = &commands, .objects = objects};
    }

    template <class T>
    ObjectHandle MakeProbe() noexcept {
        auto actor = world->SpawnActor<InspectorActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world->AddComponent<T>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    void WithProbe(ObjectHandle probe, Body&& body) noexcept {
        (void)world->With<world_fixture::InspectorProbeComponent>(
            probe, [&](world_fixture::InspectorProbeComponent& value) noexcept {
                body(value);
                return Result<void>::Success();
            });
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    UniquePtr<editor::WorldDocument> document;
    editor::EditDocuments documents;
    editor::EditCommands commands;
    ObjectHandle lastActor{};
};

inline ui::PropertyGridItem Describe(const editor::InspectorSource& source, uint64 key) noexcept {
    ui::PropertyGridItem item;
    CHECK(source.Describe(key, item));
    return item;
}

} // namespace rocks::inspector_test_fixture

#endif
