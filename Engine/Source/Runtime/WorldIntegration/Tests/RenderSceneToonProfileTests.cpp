#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 렌더 장면 연결의 toon profile 시험이다(Docs/Design/ToonShading 5절). 순서·사용자 규칙은
// subsurface profile과 같은 코드를 쓰므로(RenderSceneProfileTests), 여기서는 toon 표의 값·수명과 두
// 표가 함께 쓰일 때를 본다.
using namespace rocks;

namespace render_scene_toon_profile_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId SecondMaterial{Guid{0x5253505254000000ull, 1}};
constexpr AssetId ToonP{Guid{0x5253505254000000ull, 2}};
constexpr AssetId ToonQ{Guid{0x5253505254000000ull, 3}};
constexpr AssetId Skin{Guid{0x5253505254000000ull, 4}};
constexpr float ExtinctionP = 3.0f;
constexpr float ExtinctionQ = 7.0f;
// 할당 실패 주입 시도 상한이다(이 안에 실패 없이 끝나야 한다).
constexpr uint64 FailureAttemptLimit = 256;

float ExtinctionOf(AssetId profile) noexcept {
    return profile == ToonP ? ExtinctionP : ExtinctionQ;
}

// profile마다 다른 표본·값을 가진 렌더 값이다.
SharedPtr<ToonProfileRenderData> MakeData(Allocator& allocator, AssetId profile) noexcept {
    auto made = SharedPtr<ToonProfileRenderData>::TryMake(allocator);
    if (!made) {
        return SharedPtr<ToonProfileRenderData>{};
    }

    ToonProfileRenderData& data = *made.Value();
    data.settings.shadowExtinction = ExtinctionOf(profile);
    for (uint32 index = 0; index < render::RenderToonRampSamples; ++index) {
        data.ramp[index].diffuse[0] = ExtinctionOf(profile) + static_cast<float>(index);
    }

    return Move(made.Value());
}

// material을 Ready로 두고 toon profile 칸과 override(null이면 없음)를 정한다.
bool ReadyWith(SceneRig& rig, AssetId material, Span<const AssetId> slots,
               AssetId overrideProfile = AssetId{}) noexcept {
    FakeResources::Entry& entry = rig.resources.Ensure(material);
    entry.state = MaterialRenderState::Ready;
    entry.toonCount = slots.Size();
    bool made = true;
    for (usize index = 0; index < slots.Size(); ++index) {
        entry.toonProfiles[index] = slots[index];
        entry.toonData[index] = MakeData(rig.allocator, slots[index]);
        made = made && static_cast<bool>(entry.toonData[index]);
    }

    entry.toonOverride = overrideProfile;
    entry.toonOverrideData = overrideProfile.IsNull() ? SharedPtr<ToonProfileRenderData>{}
                                                      : MakeData(rig.allocator, overrideProfile);
    return made && (overrideProfile.IsNull() || static_cast<bool>(entry.toonOverrideData));
}

const render::RenderToonProfileAdd* FindAdd(const render::SceneChangeList& changes,
                                            render::RenderToonProfileId id) noexcept {
    for (const render::RenderToonProfileAdd& add : changes.toonProfileAdds) {
        if (add.id == id) {
            return &add;
        }
    }

    return nullptr;
}

// 추가의 값과 표본이 profile의 것인가다.
bool Carries(const render::RenderToonProfileAdd* add, AssetId profile) noexcept {
    return add != nullptr && add->desc.settings.shadowExtinction == ExtinctionOf(profile) &&
           add->desc.ramp.Size() == render::RenderToonRampSamples &&
           add->desc.ramp[render::RenderToonRampSamples - 1].diffuse[0] ==
               ExtinctionOf(profile) + static_cast<float>(render::RenderToonRampSamples - 1);
}

// 두 머티리얼이 같은 profile을 쓰면 추가는 하나이고, 마지막 머티리얼을 지운 packet에 제거가 실린다.
// 표본은 packet 메모리로 복사되어 캐시의 값이 없어져도 남는다.
TEST(WorldIntegration_RenderSceneToonProfileShared) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId firstSlots[1] = {ToonP};
    const AssetId secondSlots[2] = {ToonQ, ToonP};
    REQUIRE(ReadyWith(rig, MaterialAsset, Span<const AssetId>(firstSlots, 1)));
    REQUIRE(ReadyWith(rig, SecondMaterial, Span<const AssetId>(secondSlots, 2), ToonQ));
    ObjectHandle firstActor;
    ObjectHandle secondActor;
    const ObjectHandle first = rig.AddMeshTo(*rig.world, firstActor, MaterialAsset);
    const ObjectHandle second = rig.AddMeshTo(*rig.world, secondActor, SecondMaterial);
    REQUIRE(!first.IsNull() && !second.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.toonProfileAdds.Size() == 2);
    CHECK(added.subsurfaceProfileAdds.IsEmpty());
    CHECK(rig.connection->LiveToonProfiles() == 2);
    CHECK(rig.connection->ToonProfileUsers(ToonP) == 2);
    CHECK(rig.connection->ToonProfileUsers(ToonQ) == 2);
    // 캐시 값을 놓아도 packet의 표본은 그대로다.
    for (const AssetId material : {MaterialAsset, SecondMaterial}) {
        FakeResources::Entry& entry = rig.resources.Ensure(material);
        for (SharedPtr<ToonProfileRenderData>& data : entry.toonData) {
            data = SharedPtr<ToonProfileRenderData>{};
        }
    }

    REQUIRE(added.materialAdds.Size() == 2);
    for (const render::RenderMaterialAdd& material : added.materialAdds) {
        const render::RenderMaterialDesc& desc = material.desc;
        CHECK(desc.subsurfaceProfileCount == 0);
        REQUIRE(desc.toonProfileCount == desc.toonProfiles.Size());
        if (desc.toonProfileCount == 1) {
            CHECK(Carries(FindAdd(added, desc.toonProfiles[0]), ToonP));
            CHECK(desc.toonProfileOverride.IsNull());
        } else {
            REQUIRE(desc.toonProfileCount == 2);
            CHECK(Carries(FindAdd(added, desc.toonProfiles[0]), ToonQ));
            CHECK(Carries(FindAdd(added, desc.toonProfiles[1]), ToonP));
            CHECK(desc.toonProfileOverride == desc.toonProfiles[0]);
        }
    }

    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.toonProfileRemoves.Size() == 1);
    CHECK(rig.connection->ToonProfileUsers(ToonQ) == 0);
    CHECK(rig.connection->ToonProfileUsers(ToonP) == 1);
    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.toonProfileRemoves.Size() == 1);
    CHECK(rig.connection->LiveToonProfiles() == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
}

// 머티리얼의 새 판은 이미 보낸 profile을 갱신한다. 패턴 텍스처만 새 판이면 그 handle만 바뀌고, 다른
// 머티리얼이 먼저 가져온 새 값은 남는다(Docs/Design/RocksStrata 49.4절).
TEST(WorldIntegration_RenderSceneToonProfileRefresh) {
    constexpr float NewExtinction = 11.0f;
    constexpr AssetId Pattern{Guid{0x5253505254000000ull, 5}};
    const render::RenderTextureRef oldPattern{SlotHandle{9, 1}};
    const render::RenderTextureRef newPattern{SlotHandle{9, 2}};
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ToonP};
    for (const AssetId material : {MaterialAsset, SecondMaterial}) {
        REQUIRE(ReadyWith(rig, material, Span<const AssetId>(slots, 1)));
        ToonProfileRenderData& data = *rig.resources.Ensure(material).toonData[0];
        data.patternAssets[0] = Pattern;
        data.patterns[0].texture = oldPattern;
        ObjectHandle actor;
        REQUIRE(!rig.AddMeshTo(*rig.world, actor, material).IsNull());
    }

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.toonProfileAdds.Size() == 1);
    const render::RenderToonProfileId profile = frame.packets[0].changes.toonProfileAdds[0].id;
    REQUIRE(Accept(rig));

    // 새 판이 새 값을 가져온다. 거부된 packet의 갱신은 다시 싣는다.
    SharedPtr<ToonProfileRenderData> fresh = MakeData(rig.allocator, ToonP);
    REQUIRE(fresh);
    fresh->settings.shadowExtinction = NewExtinction;
    fresh->patternAssets[0] = Pattern;
    fresh->patterns[0].texture = oldPattern;
    rig.resources.Ensure(MaterialAsset).toonData[0] = Move(fresh);
    rig.resources.listedMaterials[0] = MaterialAsset;
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        CHECK(changes.materialReplaces.Size() == 1);
        CHECK(changes.toonProfileAdds.IsEmpty() && changes.toonProfileRemoves.IsEmpty());
        REQUIRE(changes.toonProfileUpdates.Size() == 1);
        CHECK(render::HasSharedContentChanges(changes));
        CHECK(changes.toonProfileUpdates[0].id == profile);
        CHECK(changes.toonProfileUpdates[0].desc.settings.shadowExtinction == NewExtinction);
        CHECK(changes.toonProfileUpdates[0].desc.ramp.Size() == render::RenderToonRampSamples);
        rig.connection->Commit(accepted);
    }

    REQUIRE(rig.Settle());
    CHECK(rig.connection->ToonProfileUsers(ToonP) == 2);

    // 둘째 머티리얼의 복사본은 옛 값을 쥐고 있지만 패턴 텍스처는 새것이다.
    rig.resources.Ensure(SecondMaterial).toonData[0]->patterns[0].texture = newPattern;
    rig.resources.listedTextures[0] = Pattern;
    rig.resources.refilledMaterials[0] = SecondMaterial;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& refilled = frame.packets[0].changes;
    CHECK(refilled.materialReplaces.Size() == 1);
    REQUIRE(refilled.toonProfileUpdates.Size() == 1);
    CHECK(refilled.toonProfileUpdates[0].desc.settings.shadowExtinction == NewExtinction);
    CHECK(refilled.toonProfileUpdates[0].desc.diffuseOffset.texture == newPattern);
    REQUIRE(Accept(rig));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.toonProfileUpdates.IsEmpty());
    rig.connection->Commit(true);
}

// 월드가 없으면 toon profile 제거도 관리용 packet에 싣는다.
TEST(WorldIntegration_RenderSceneToonProfileHousekeeping) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ToonP};
    REQUIRE(ReadyWith(rig, MaterialAsset, Span<const AssetId>(slots, 1)));
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.toonProfileAdds.Size() == 1);
    const render::RenderToonProfileId profile = frame.packets[0].changes.toonProfileAdds[0].id;
    REQUIRE(Accept(rig));

    rig.world.Reset();
    rig.scene = nullptr;
    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::RendererFramePacket& housekeeping = frame.packets[0];
    CHECK(housekeeping.scene == render::RenderSceneId{});
    REQUIRE(housekeeping.changes.toonProfileRemoves.Size() == 1);
    CHECK(housekeeping.changes.toonProfileRemoves[0] == profile);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
}

// 두 표를 함께 잡는 것도 머티리얼 단위로 원자적이다. 어느 할당이 실패해도 subsurface·toon 사용자가
// 하나도 남지 않고, 다음 프레임에 정확한 수로 싣는다.
TEST(WorldIntegration_RenderSceneToonProfileTakeIsAtomic) {
    uint32 failures = 0;
    for (uint64 failAt = 1;; ++failAt) {
        REQUIRE(failAt < FailureAttemptLimit);
        SystemAllocator inner;
        test::NFailAllocator gate(inner);
        SceneRig rig;
        rig.connectionAllocator = &gate;
        REQUIRE(rig.Begin());
        REQUIRE(Prime(rig));
        ObjectHandle actor;
        REQUIRE(!rig.AddMesh(actor).IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        rig.connection->Commit(true);
        const AssetId slots[1] = {ToonP};
        REQUIRE(ReadyWith(rig, MaterialAsset, Span<const AssetId>(slots, 1), ToonQ));
        FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
        entry.profileCount = 1;
        entry.profiles[0] = Skin;

        (void)rig.arena.Reset();
        REQUIRE(rig.world->Tick(1.0 / 60.0));
        rig.connection->Update();
        gate.FailOnAttempt(failAt);
        auto built = rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame);
        gate.DisableFailure();
        REQUIRE(built);
        const bool taken = !frame.packets[0].changes.materialAdds.IsEmpty();
        if (!taken) {
            ++failures;
            CHECK(frame.packets[0].changes.toonProfileAdds.IsEmpty());
            CHECK(frame.packets[0].changes.subsurfaceProfileAdds.IsEmpty());
            CHECK(rig.connection->LiveToonProfiles() == 0);
            CHECK(rig.connection->LiveSubsurfaceProfiles() == 0);
            rig.connection->Commit(true);
            REQUIRE(rig.Frame(frame));
        }

        const render::SceneChangeList& changes = frame.packets[0].changes;
        CHECK(changes.materialAdds.Size() == 1);
        CHECK(changes.toonProfileAdds.Size() == 2);
        CHECK(changes.subsurfaceProfileAdds.Size() == 1);
        CHECK(rig.connection->ToonProfileUsers(ToonP) == 1);
        CHECK(rig.connection->ToonProfileUsers(ToonQ) == 1);
        CHECK(rig.connection->SubsurfaceProfileUsers(Skin) == 1);
        rig.connection->Commit(true);
        if (taken) {
            break;
        }
    }

    CHECK(failures > 0);
}

} // namespace render_scene_toon_profile_tests_file
