#include "SkinnedMeshTestSupport.h"

// LOD 맞추기 컴포넌트 시험이다(Docs/Design/EngineRuntime 38.14절 9).
namespace rocks::test::skinned_mesh_component_tests_file {

// 38.14절 9: LodSync 기본값·setter 검증·리플렉션 형태·저장 왕복(UE ULODSyncComponent 헤더 기본값).
TEST(LodSync_DefaultsAndSaveRoundTrip) {
    using rocks::LodSyncComponent;
    using rocks::LodSyncMapping;
    using rocks::LodSyncOption;
    using rocks::LodSyncTarget;
    Fixture fixture(rocks::WorldKind::Editor);
    REQUIRE(fixture.registered);
    {
        auto base = fixture.types.Acquire(rocks::ObjectTypeIdOf<rocks::Component>());
        auto lease = fixture.types.Acquire(rocks::ObjectTypeIdOf<LodSyncComponent>());
        REQUIRE(base && lease);
        const rocks::TypeSchema& schema = lease.Value().Schema();
        CHECK(schema.baseType == rocks::ObjectTypeIdOf<rocks::Component>());
        CHECK(!rocks::HasFlag(schema.flags, rocks::TypeFlags::Abstract));
        CHECK(schema.fields.Size() == base.Value().Schema().fields.Size() + 5);
        auto target = fixture.types.AcquireValueType(rocks::TypeIdOf<LodSyncTarget>(),
                                                     rocks::TypeKind::Struct);
        auto mapping = fixture.types.AcquireValueType(rocks::TypeIdOf<LodSyncMapping>(),
                                                      rocks::TypeKind::Struct);
        REQUIRE(target && mapping);
        CHECK(target.Value().Schema().fields.Size() == 2 &&
              mapping.Value().Schema().fields.Size() == 2);
    }

    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Crowd");
    REQUIRE(level);
    rocks::SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActor<EmptyActor>(params);
    REQUIRE(actor);
    auto sync = world.AddComponent<LodSyncComponent>(actor.Value());
    REQUIRE(sync);
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
        CHECK(c.NumLods() == -1 && c.ForcedLod() == -1 && c.MinLod() == 0);
        CHECK(c.ComponentsToSync().IsEmpty() && c.CustomLodMapping().IsEmpty());
        CHECK(c.CurrentNumLods() == -1 && c.SyncedComponents().IsEmpty());
        CHECK(ErrorOf(c.SetNumLods(-2)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetForcedLod(-2)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetMinLod(-1)) == ErrorCode::InvalidArgument);
        LodSyncMapping bad(allocator);
        REQUIRE(bad.component.TryAssign("Body"));
        REQUIRE(bad.mapping.TryPushBack(0) && bad.mapping.TryPushBack(-1));
        CHECK(ErrorOf(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(&bad, 1))) ==
              ErrorCode::InvalidArgument);
        CHECK(c.CustomLodMapping().IsEmpty());
        // 값 바꾸기(그대로 저장된다 — 없는 이름은 등록 때 Warning).
        REQUIRE(c.SetNumLods(3) && c.SetForcedLod(1) && c.SetMinLod(1));
        LodSyncTarget body(allocator);
        REQUIRE(body.component.TryAssign("Body"));
        body.option = LodSyncOption::Passive;
        REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(&body, 1)));
        LodSyncMapping mapping(allocator);
        REQUIRE(mapping.component.TryAssign("Body"));
        const int32 values[] = {0, 0, 1};
        REQUIRE(mapping.mapping.TryAppend(rocks::Span<const int32>(values, 3)));
        REQUIRE(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(&mapping, 1)));
        CHECK(c.CurrentNumLods() == 3 && c.SyncedComponents().IsEmpty());
    }));

    rocks::Array<uint8> saved(allocator);
    {
        auto bytes =
            rocks::SaveObjectGraph(allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = rocks::Move(bytes.Value());
    }

    {
        rocks::ObjectRegistry restored(allocator, fixture.types, {0x4c445359ull, 2});
        const auto access = restored.OwnerAccess();
        auto root =
            rocks::LoadObjectGraph(allocator, restored, fixture.types, access, saved.View());
        REQUIRE(root);
        ObjectHandle syncHandle;
        {
            auto borrowed = restored.Resolve<rocks::Level>(access, root.Value().Handle());
            REQUIRE(borrowed);
            rocks::Level* pointer = Get(borrowed.Value());
            // 0번은 편집 World Level의 WorldSettings다.
            REQUIRE(pointer != nullptr && pointer->Actors().Size() == 2);
            CHECK(restored.Resolve<rocks::WorldSettings>(access, pointer->Actors()[0]));
            auto restoredActor = restored.Resolve<rocks::Actor>(access, pointer->Actors()[1]);
            REQUIRE(restoredActor);
            rocks::Actor* actorPointer = Get(restoredActor.Value());
            REQUIRE(actorPointer != nullptr && actorPointer->Components().Size() == 1);
            syncHandle = actorPointer->Components()[0];
        }

        auto borrowed = restored.Resolve<LodSyncComponent>(access, syncHandle);
        REQUIRE(borrowed);
        LodSyncComponent* c = Get(borrowed.Value());
        REQUIRE(c != nullptr);
        CHECK(c->NumLods() == 3 && c->ForcedLod() == 1 && c->MinLod() == 1);
        REQUIRE(c->ComponentsToSync().Size() == 1 && c->CustomLodMapping().Size() == 1);
        CHECK(c->ComponentsToSync()[0].component.View() == rocks::StringView("Body") &&
              c->ComponentsToSync()[0].option == LodSyncOption::Passive);
        const LodSyncMapping& mapping = c->CustomLodMapping()[0];
        CHECK(mapping.component.View() == rocks::StringView("Body") &&
              mapping.mapping.Size() == 3 && mapping.mapping[0] == 0 && mapping.mapping[2] == 1);
    }

    REQUIRE(world.Shutdown());
}

// 38.14절 9: 등록(이름 찾기·Disabled·Passive·못 찾은 이름·skinned 아님·LOD 수 최대), Tick 선행
// 간선, UpdateLod 순서(UE UpdateLOD — CVar·forcedLod·뒤 우선 drive·minLod·대응·streaming 요청),
// 설정 변경 즉시 갱신, 진단 문자열.
TEST(LodSync_UpdatesSyncedLods) {
    using rocks::LodSyncComponent;
    using rocks::LodSyncMapping;
    using rocks::LodSyncOption;
    using rocks::LodSyncTarget;
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    rocks::Allocator& allocator = fixture.allocator;
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<EmptyActor>(rocks::SpawnParams{});
    REQUIRE(actor);
    auto addMesh = [&](uint32 lodCount) noexcept -> ObjectHandle {
        auto added = world.AddComponent<SkeletalMeshComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto shared = assets.ReadWithLods(allocator, lodCount);
        auto applied = world.With<SkeletalMeshComponent>(
            added.Value(), [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                SoftObjectRef<SkinnedAsset> hero(allocator);
                if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                    return assigned;
                }

                if (auto set = c.SetSkinnedAsset(hero); !set) {
                    return set;
                }

                return c.ApplyLoadedSkinnedMesh(HeroAsset, shared);
            });
        return shared && applied ? added.Value() : ObjectHandle{};
    };
    // 몸 4 LOD·머리 3·옷 2, 렌더 몫 없는 메시 하나(best available −1).
    const ObjectHandle body = addMesh(4);
    const ObjectHandle head = addMesh(3);
    const ObjectHandle cloth = addMesh(2);
    const ObjectHandle empty = addMesh(0);
    REQUIRE(!body.IsNull() && !head.IsNull() && !cloth.IsNull() && !empty.IsNull());
    auto sync = world.AddComponent<LodSyncComponent>(actor.Value());
    REQUIRE(sync);
    auto nameOf = [&](ObjectHandle handle) noexcept {
        rocks::String name(allocator);
        CHECK(world.Objects().GetName(world.Access(), handle, name));
        return name;
    };
    const rocks::String bodyName = nameOf(body);
    const rocks::String headName = nameOf(head);
    const rocks::String clothName = nameOf(cloth);
    const rocks::String emptyName = nameOf(empty);
    const rocks::String syncName = nameOf(sync.Value());
    auto target = [&](const rocks::String& name, LodSyncOption option) noexcept {
        LodSyncTarget value(allocator);
        CHECK(value.component.TryAssign(name.View()));
        value.option = option;
        return value;
    };
    auto setDesired = [&](ObjectHandle handle, int32 lod) noexcept {
        CHECK(world.With<SkeletalMeshComponent>(
            handle, [lod](SkeletalMeshComponent& c) noexcept { c.SetDesiredLodFromRender(lod); }));
    };
    auto rendered = [&](ObjectHandle handle) noexcept {
        auto lod = world.With<SkeletalMeshComponent>(
            handle, [](SkeletalMeshComponent& c) noexcept { return c.ForceRenderedSyncLod(); });
        return lod ? lod.Value() : -100;
    };
    auto streamed = [&](ObjectHandle handle) noexcept {
        auto lod = world.With<SkeletalMeshComponent>(
            handle, [](SkeletalMeshComponent& c) noexcept { return c.SyncStreamedLod(); });
        return lod ? lod.Value() : -100;
    };
    auto update = [&]() noexcept {
        CHECK(world.With<LodSyncComponent>(sync.Value(),
                                           [](LodSyncComponent& c) noexcept { c.UpdateLod(); }));
    };
    auto expectLods = [&](int32 bodyLod, int32 headLod, int32 clothLod) noexcept {
        update();
        CHECK(rendered(body) == bodyLod);
        CHECK(rendered(head) == headLod);
        CHECK(rendered(cloth) == clothLod);
    };

    // 대상 없음: 아무것도 하지 않는다.
    expectLods(-1, -1, -1);
    // 등록: 몸·머리 Drive, 옷 Passive, 없는 이름·자기 자신(skinned 아님)·Disabled는 빠진다. 렌더
    // 몫 없는 메시는 Drive지만 LOD를 정하지 못한다(뒤가 우선 — 맨 뒤에 둔다).
    {
        rocks::String missingName(allocator);
        REQUIRE(missingName.TryAssign("NoSuchComponent"));
        const LodSyncTarget targets[] = {
            target(bodyName, LodSyncOption::Drive),     target(headName, LodSyncOption::Drive),
            target(clothName, LodSyncOption::Passive),  target(syncName, LodSyncOption::Drive),
            target(emptyName, LodSyncOption::Disabled), target(missingName, LodSyncOption::Drive),
        };
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 6)));
            REQUIRE(c.SyncedComponents().Size() == 3 && c.DriveComponents().Size() == 2);
            CHECK(c.SyncedComponents()[0] == body && c.SyncedComponents()[1] == head &&
                  c.SyncedComponents()[2] == cloth);
            CHECK(c.DriveComponents()[0] == body && c.DriveComponents()[1] == head);
            // numLods −1: Drive 최대(옷은 Passive라 세지 않는다).
            CHECK(c.CurrentNumLods() == 4);
            REQUIRE(c.SetNumLods(2));
            CHECK(c.CurrentNumLods() == 2);
            REQUIRE(c.SetNumLods(-1));
            CHECK(c.CurrentNumLods() == 4);
        }));
    }
    // 대상은 LodSync 뒤에 Tick한다(대상 → LodSync 사용자 간선은 고리).
    CHECK(ErrorOf(world.AddTickPrerequisite(rocks::TickPoint{sync.Value()},
                                            rocks::TickPoint{body})) == ErrorCode::CycleDetected);
    CHECK(ErrorOf(world.AddTickPrerequisite(rocks::TickPoint{sync.Value()},
                                            rocks::TickPoint{cloth})) == ErrorCode::CycleDetected);
    // 원하는 LOD가 아직 없다(렌더 값 없음): 바꾸지 않는다.
    expectLods(-1, -1, -1);
    // 뒤(머리)가 우선이다. 옷은 자기 LOD 수로 잘린다(UE SetForceRenderedLOD).
    setDesired(body, 2);
    setDesired(head, 1);
    expectLods(1, 1, 1);
    CHECK(streamed(body) == 1 && streamed(head) == 1 && streamed(cloth) == 1);
    // 머리가 원하는 LOD가 없으면 건너뛰고 몸이 정한다.
    setDesired(head, -1);
    expectLods(2, 2, 1);
    // 렌더 몫 없는 Drive(best available −1)는 원하는 값이 있어도 건너뛴다.
    setDesired(empty, 0);
    CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
        const LodSyncTarget targets[] = {
            target(bodyName, LodSyncOption::Drive), target(headName, LodSyncOption::Drive),
            target(clothName, LodSyncOption::Passive), target(emptyName, LodSyncOption::Drive)};
        REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 4)));
        CHECK(c.DriveComponents().Size() == 3 && c.CurrentNumLods() == 4);
    }));
    expectLods(2, 2, 1);
    // minLod로 자른다(UE Clamp(값, MinLOD, LOD 수 − 1)).
    CHECK(world.With<LodSyncComponent>(sync.Value(),
                                       [](LodSyncComponent& c) noexcept { (void)c.SetMinLod(3); }));
    expectLods(3, 2, 1);
    CHECK(world.With<LodSyncComponent>(sync.Value(),
                                       [](LodSyncComponent& c) noexcept { (void)c.SetMinLod(0); }));
    // forcedLod가 원하는 값보다 앞선다. LOD 수 이상이면 자동이다.
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(0); }));
    expectLods(0, 0, 0);
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(4); }));
    expectLods(2, 2, 1);
    // CVar가 forcedLod보다 앞선다.
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(0); }));
    REQUIRE(settings.Assign("render.force_lod", "3"));
    expectLods(3, 2, 1);
    REQUIRE(settings.Assign("render.force_lod", "-1"));
    CHECK(world.With<LodSyncComponent>(
        sync.Value(), [](LodSyncComponent& c) noexcept { (void)c.SetForcedLod(-1); }));
    // 대응: 머리 {0, 2, 2}(역 대응 0 → 0, 빈 1 → 앞 값 0, 2 → 뒤 index 2), 옷 {0, 0, 1, 1}. 같은
    // 컴포넌트의 두 번째 대응은 무시한다(Warning).
    {
        LodSyncMapping headMapping(allocator);
        REQUIRE(headMapping.component.TryAssign(headName.View()));
        const int32 headValues[] = {0, 2, 2};
        REQUIRE(headMapping.mapping.TryAppend(rocks::Span<const int32>(headValues, 3)));
        LodSyncMapping clothMapping(allocator);
        REQUIRE(clothMapping.component.TryAssign(clothName.View()));
        const int32 clothValues[] = {0, 0, 1, 1};
        REQUIRE(clothMapping.mapping.TryAppend(rocks::Span<const int32>(clothValues, 4)));
        LodSyncMapping duplicate(allocator);
        REQUIRE(duplicate.component.TryAssign(headName.View()));
        const int32 duplicateValues[] = {1, 1, 1, 1};
        REQUIRE(duplicate.mapping.TryAppend(rocks::Span<const int32>(duplicateValues, 4)));
        LodSyncMapping mappings[3] = {LodSyncMapping(allocator), LodSyncMapping(allocator),
                                      LodSyncMapping(allocator)};
        REQUIRE(mappings[0].TryCopyFrom(headMapping) && mappings[1].TryCopyFrom(clothMapping) &&
                mappings[2].TryCopyFrom(duplicate));
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(mappings, 3)));
        }));
    }
    setDesired(body, -1);
    setDesired(head, 1);
    // 머리 1 → 묶음 0 → 머리 mapping[0] 0, 옷 mapping[0] 0.
    expectLods(0, 0, 0);
    setDesired(head, 2);
    // 머리 2 → 묶음 2 → 머리 mapping[2] 2, 옷 mapping[2] 1.
    expectLods(2, 2, 1);
    CHECK(streamed(cloth) == 1);
    // 진단: 이름 : 렌더 LOD (원하는 LOD) — 원하는 값이 없으면 괄호 없음.
    {
        auto text = world.With<LodSyncComponent>(
            sync.Value(), [](LodSyncComponent& c) noexcept { return c.LodSyncDebugText(); });
        REQUIRE(text);
        auto expected =
            rocks::TryFormat(allocator, "{} : 2\n{} : 2 (2)\n{} : 1\n{} : -1 (0)\n",
                             bodyName.View(), headName.View(), clothName.View(), emptyName.View());
        REQUIRE(expected);
        CHECK(text.Value().View() == expected.Value().View());
    }
    // 대상을 비우면 바로 해제한다(간선이 없어져 반대 방향 간선을 걸 수 있다).
    CHECK(world.With<LodSyncComponent>(sync.Value(), [](LodSyncComponent& c) noexcept {
        REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>()));
        CHECK(c.SyncedComponents().IsEmpty() && c.DriveComponents().IsEmpty());
    }));
    REQUIRE(world.AddTickPrerequisite(rocks::TickPoint{sync.Value()}, rocks::TickPoint{body}));
    REQUIRE(world.RemoveTickPrerequisite(rocks::TickPoint{sync.Value()}, rocks::TickPoint{body}));
    REQUIRE(world.Shutdown());
}

// 38.14절 9(리뷰 반영): 등록 뒤 붙는 메시 사본(LOD 수를 UpdateLod마다 센다), 같은 대상 두 번(해제
// 때 두 번째는 조용히 NotFound), 없는 대응 이름, 파괴된 대상(해제 StaleHandle·다시 찾기 Warning),
// 대상이 남은 채 World 종료.
TEST(LodSync_LateMeshAndTargetChanges) {
    using rocks::LodSyncComponent;
    using rocks::LodSyncMapping;
    using rocks::LodSyncOption;
    using rocks::LodSyncTarget;
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    // UpdateLod가 render.force_lod를 읽는다(이 스레드에 설정 문맥이 묶여야 한다).
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    rocks::Allocator& allocator = fixture.allocator;
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<EmptyActor>(rocks::SpawnParams{});
    REQUIRE(actor);
    auto body = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto cloth = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto sync = world.AddComponent<LodSyncComponent>(actor.Value());
    REQUIRE(body && cloth && sync);
    auto nameOf = [&](ObjectHandle handle) noexcept {
        rocks::String name(allocator);
        CHECK(world.Objects().GetName(world.Access(), handle, name));
        return name;
    };
    const rocks::String bodyName = nameOf(body.Value());
    const rocks::String clothName = nameOf(cloth.Value());
    auto target = [&](const rocks::String& name, LodSyncOption option) noexcept {
        LodSyncTarget value(allocator);
        CHECK(value.component.TryAssign(name.View()));
        value.option = option;
        return value;
    };
    auto rendered = [&](ObjectHandle handle) noexcept {
        auto lod = world.With<SkeletalMeshComponent>(
            handle, [](SkeletalMeshComponent& c) noexcept { return c.ForceRenderedSyncLod(); });
        return lod ? lod.Value() : -100;
    };
    // 메시 사본 전: 대상은 찾지만 LOD 수는 0이다. 같은 대상을 두 번 둘 수 있다(UE와 같다).
    {
        const LodSyncTarget targets[] = {target(bodyName, LodSyncOption::Drive),
                                         target(bodyName, LodSyncOption::Drive),
                                         target(clothName, LodSyncOption::Passive)};
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 3)));
            CHECK(c.SyncedComponents().Size() == 3 && c.DriveComponents().Size() == 2);
            CHECK(c.CurrentNumLods() == 0);
        }));
    }
    // 사본이 붙은 뒤 UpdateLod가 LOD 수를 다시 센다(몸 3, 옷 2).
    auto apply = [&](ObjectHandle handle, uint32 lodCount) noexcept {
        auto shared = assets.ReadWithLods(allocator, lodCount);
        return shared && world
                             .With<SkeletalMeshComponent>(
                                 handle,
                                 [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                                     SoftObjectRef<SkinnedAsset> hero(allocator);
                                     if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                                         return assigned;
                                     }

                                     if (auto set = c.SetSkinnedAsset(hero); !set) {
                                         return set;
                                     }

                                     return c.ApplyLoadedSkinnedMesh(HeroAsset, shared);
                                 })
                             .IsOk();
    };
    REQUIRE(apply(body.Value(), 3) && apply(cloth.Value(), 2));
    CHECK(world.With<SkeletalMeshComponent>(
        body.Value(), [](SkeletalMeshComponent& c) noexcept { c.SetDesiredLodFromRender(2); }));
    CHECK(world.With<LodSyncComponent>(sync.Value(), [](LodSyncComponent& c) noexcept {
        c.UpdateLod();
        CHECK(c.CurrentNumLods() == 3);
    }));
    CHECK(rendered(body.Value()) == 2 && rendered(cloth.Value()) == 1);
    // 범위 밖 streaming 요청은 자기 LOD 수로 잘린다(UE SetForceStreamedLOD).
    CHECK(world.With<SkeletalMeshComponent>(cloth.Value(), [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SyncStreamedLod() == 1);
        c.SetSyncStreamedLod(9);
        CHECK(c.SyncStreamedLod() == 1);
        c.SetSyncStreamedLod(-5);
        CHECK(c.SyncStreamedLod() == -1);
    }));
    // 없는 이름의 대응은 Warning 뒤 쓰지 않는다.
    {
        LodSyncMapping mapping(allocator);
        REQUIRE(mapping.component.TryAssign("NoSuchComponent"));
        REQUIRE(mapping.mapping.TryPushBack(1));
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetCustomLodMapping(rocks::Span<const LodSyncMapping>(&mapping, 1)));
            c.UpdateLod();
        }));
        CHECK(rendered(body.Value()) == 2 && rendered(cloth.Value()) == 1);
    }
    // 대상 파괴: 다시 찾으면 그 이름은 Warning 뒤 빠지고, 떼는 간선은 StaleHandle로 조용히 넘긴다.
    REQUIRE(world.DestroyComponent(cloth.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    {
        const LodSyncTarget targets[] = {target(bodyName, LodSyncOption::Drive),
                                         target(clothName, LodSyncOption::Passive)};
        CHECK(world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& c) noexcept {
            REQUIRE(c.SetComponentsToSync(rocks::Span<const LodSyncTarget>(targets, 2)));
            CHECK(c.SyncedComponents().Size() == 1 && c.SyncedComponents()[0] == body.Value());
        }));
    }
    // 대상이 남은 채 World를 끝낸다(철거 중 해제는 간선을 떼지 않는다).
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::skinned_mesh_component_tests_file
