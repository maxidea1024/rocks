#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#include "LevelLightingRegistryFixture.h"
#include "LightmapPreviewFixture.h"

// 등록부가 쥐는 미리보기와, 끝난 굽기가 게시한 판을 기다리는 상태의 시험이다(Docs/Design/Ignis
// 14.20.6절). 렌더 장면이 켜고 끄는 것은 RenderSceneLightmapPreviewTests.cpp가 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace lightmap_preview_publish_tests {

using namespace rocks::lighting_registry_test;

// 자료 LitAId를 가진 주 Level 하나와 화면이 쓰고 있는 미리보기다.
struct PublishRig {
    explicit PublishRig(AssetEnv& env) noexcept : scene(env) {
        scene.isRefreshable = true;
    }

    // settles면 첫 판이 올라온 뒤다. 아니면 읽는 중이다.
    bool Begin(bool settles = true) noexcept {
        if (!scene.MakeAuthor()) {
            return false;
        }

        const AuthoredLevel source = scene.Author(true);
        const LitSpec spec = SpecOf(LitAId, 1);
        if (!scene.Cook(Span<const LitSpec>(&spec, 1)) || !scene.MakeWorld(true)) {
            return false;
        }

        level = scene.Adopt(source, LitAId, {}, true);
        return !level.IsNull() && (!settles || scene.rig.Settle()) && Show();
    }

    // 미리보기를 시작하고 화면이 쓰고 있다고 적는다.
    bool Show() noexcept {
        LightmapPreviewDesc desc(scene.env.allocator);
        auto begun = scene.registry->BeginPreview(Move(desc));
        if (!begun) {
            return false;
        }

        LightmapPreviewDisplay display;
        display.isShown = true;
        begun.Value()->NoteDisplay(display);
        return true;
    }

    // published를 round번 구운 판으로 게시하고 끝낸다.
    void Finish(ObjectHandle published, uint64 round) noexcept {
        PublishedLevelLighting level;
        level.level = published;
        level.publishId = LitPublishId(LitAId, round);
        scene.registry->FinishPreview(Span<const PublishedLevelLighting>(&level, 1));
    }

    // 게시한 판 하나의 답이다. serial도 적는다.
    PublishedLightingState State() noexcept {
        PublishedLightingState answer = PublishedLightingState::Missing;
        uint32 count = 0;
        scene.registry->ForEachPreviewPublish(
            [&](PublishedLightingState state, uint64 found) noexcept {
                answer = state;
                serial = found;
                ++count;
            });
        CHECK(count == 1u);
        return answer;
    }

    // UpdateValidity를 updates번 부르는 동안 답이 늘 expected다.
    bool Stays(PublishedLightingState expected, uint32 updates) noexcept {
        for (uint32 update = 0; update < updates; ++update) {
            if (!scene.registry->UpdateValidity() || State() != expected) {
                return false;
            }
        }

        return true;
    }

    bool Save(LitVersion& version, uint64 round, bool isBroken = false) noexcept {
        LitSpec spec = SpecOf(LitAId, 1);
        spec.round = round;
        spec.corrupt = isBroken;
        return version.Write(spec) && scene.Save(version.scene, {LitAId});
    }

    RegistryScene scene;
    ObjectHandle level;
    uint64 serial = 0;
};

constexpr uint32 Limit = LevelLightingRegistry::MaxOutdatedUpdates;

TEST(StaticLightingWorld_RegistryHoldsOnePreview) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.scene.registry;
    LightmapPreview* first = registry.Preview();
    REQUIRE(first != nullptr);
    const uint64 firstSerial = first->Serial();
    CHECK(firstSerial != 0u);

    // 만들지 못하면 앞의 것이 남는다.
    LightmapPreviewDesc broken(env.allocator);
    REQUIRE(broken.atlases.TryPushBack(LightmapPreviewDesc::AtlasSize{}));
    CHECK(registry.BeginPreview(Move(broken)).Error() == ErrorCode::InvalidArgument);
    CHECK((registry.Preview() == first && first->Display().isShown));

    REQUIRE(rig.Show());
    CHECK(registry.Preview()->Serial() != firstSerial);
    // 게시된 조명의 답은 그대로다.
    CHECK((registry.IsRegistered(rig.level) && registry.FindInstance(LitKey(1), 0).IsFound()));
    rig.Finish(rig.level, 1);
    CHECK(registry.IsPreviewFinishing());
    // 새 굽기가 기다리던 것을 놓는다.
    REQUIRE(rig.Show());
    CHECK((!registry.IsPreviewFinishing() && registry.Preview() != nullptr));
    registry.EndPreview();
    CHECK((registry.Preview() == nullptr && !registry.IsPreviewFinishing()));
    // 미리보기가 없으면 할 일이 없다.
    rig.Finish(rig.level, 1);
    CHECK(!registry.IsPreviewFinishing());

    // 화면이 쓰지 않으면 바로 놓는다.
    LightmapPreviewDesc hidden(env.allocator);
    REQUIRE(registry.BeginPreview(Move(hidden)));
    rig.Finish(rig.level, 1);
    CHECK((registry.Preview() == nullptr && !registry.IsPreviewFinishing()));
}

TEST(StaticLightingWorld_PublishedLightingArrives) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.scene.registry;
    const uint64 oldSerial = registry.FindInstance(LitKey(1), 0).serial;
    rig.Finish(rig.level, 1);
    CHECK(rig.Stays(PublishedLightingState::Waiting, 3));
    LitVersion next;
    REQUIRE(rig.Save(next, 1));
    registry.RequestChangedData();
    // 읽는 동안은 세지 않는다.
    CHECK(rig.Stays(PublishedLightingState::Waiting, 2 * Limit));
    REQUIRE(rig.scene.SettleChanges());
    REQUIRE(rig.State() == PublishedLightingState::Registered);
    CHECK((rig.serial != oldSerial && rig.serial == registry.FindInstance(LitKey(1), 0).serial));
    REQUIRE(registry.UpdateValidity());

    // 또 다른 판으로 바뀌면 기다린 판은 오지 않는다.
    LitVersion later;
    REQUIRE((rig.Save(later, 2) && rig.scene.SettleChanges()));
    CHECK(rig.State() == PublishedLightingState::Missing);
}

// 처음 구운 Level의 읽기가 늦어도 기다린다.
TEST(StaticLightingWorld_PublishedLightingWaitsForSlowReads) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin(false));
    CHECK(rig.scene.registry->IsPending(rig.level));
    rig.Finish(rig.level, 0);
    CHECK(rig.Stays(PublishedLightingState::Waiting, 2 * Limit));
    REQUIRE(rig.scene.rig.Settle());
    CHECK(rig.State() == PublishedLightingState::Registered);
}

// 앞 판을 오래 읽느라 지난 시간은 새 판을 기다린 수에 들지 않는다.
TEST(StaticLightingWorld_PublishedLightingIgnoresReadingTime) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin(false));
    rig.Finish(rig.level, 1);
    CHECK(rig.Stays(PublishedLightingState::Waiting, 2 * Limit));
    REQUIRE((rig.scene.rig.Settle() && rig.scene.registry->IsRegistered(rig.level)));
    CHECK(rig.Stays(PublishedLightingState::Waiting, Limit));
    REQUIRE(rig.scene.registry->UpdateValidity());
    CHECK(rig.State() == PublishedLightingState::Missing);
}

TEST(StaticLightingWorld_PublishedLightingMayNeverArrive) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.scene.registry;

    // 새 판의 소식이 없으면 상한까지만 기다린다.
    rig.Finish(rig.level, 1);
    CHECK(rig.Stays(PublishedLightingState::Waiting, Limit));
    REQUIRE(registry.UpdateValidity());
    CHECK(rig.State() == PublishedLightingState::Missing);

    // 새 판을 읽지 못하면 옛 판이 남지만 더 기다리지 않는다.
    REQUIRE(rig.Show());
    rig.Finish(rig.level, 1);
    CHECK(rig.State() == PublishedLightingState::Waiting);
    LitVersion broken;
    REQUIRE((rig.Save(broken, 1, true) && rig.scene.SettleChanges()));
    CHECK((registry.IsRegistered(rig.level) && rig.State() == PublishedLightingState::Missing));

    // 고쳐서 다시 저장하면 올라온다.
    LitVersion repaired;
    REQUIRE((rig.Save(repaired, 1) && rig.scene.SettleChanges()));
    CHECK(rig.State() == PublishedLightingState::Registered);

    // Level이 사라졌거나 처음부터 없었다.
    REQUIRE(rig.scene.world->DestroyLevel(rig.level));
    CHECK(rig.State() == PublishedLightingState::Missing);
    REQUIRE(rig.Show());
    rig.Finish(ObjectHandle{}, 1);
    CHECK(rig.State() == PublishedLightingState::Missing);
}

// 굽기가 취소되면 World를 더 보지 않는 굽기의 미리보기도 다음 갱신에서 놓는다. 게시를 기다리는
// 것은 놓지 않는다. 번호는 World가 달라도 겹치지 않는다.
TEST(StaticLightingWorld_CancelledBakeDropsPreview) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.scene.registry;
    uint64 lastSerial = registry.Preview()->Serial();
    for (const bool isFinishing : {false, true}) {
        auto source = CancelSource::Create(env.allocator);
        REQUIRE(source);
        LightmapPreviewDesc desc(env.allocator);
        desc.cancel = source.Value().Token();
        auto begun = registry.BeginPreview(Move(desc));
        REQUIRE((begun && begun.Value()->Serial() > lastSerial));
        lastSerial = begun.Value()->Serial();
        LightmapPreviewDisplay display;
        display.isShown = true;
        begun.Value()->NoteDisplay(display);
        REQUIRE((registry.UpdateValidity() && registry.Preview() != nullptr));
        if (isFinishing) {
            rig.Finish(rig.level, 1);
        }

        source.Value().Cancel();
        CHECK(registry.Preview() != nullptr);
        REQUIRE(registry.UpdateValidity());
        CHECK((registry.Preview() != nullptr) == isFinishing);
    }

    auto other = rig.scene.NewWorld(2);
    REQUIRE(other.Get() != nullptr);
    LightmapPreviewDesc desc(env.allocator);
    auto begun = other->GetSubsystem<LevelLightingRegistry>()->BeginPreview(Move(desc));
    CHECK((begun && begun.Value()->Serial() > lastSerial));
    CHECK(other->Shutdown());
}

// 끝내기 전에 앞 판을 읽다 실패한 것은 게시한 판의 소식이 아니다.
TEST(StaticLightingWorld_PublishedLightingOutlivesOldFailure) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LitVersion broken;
    REQUIRE((rig.Save(broken, 1, true) && rig.scene.SettleChanges()));
    REQUIRE(rig.scene.registry->UpdateValidity());
    rig.Finish(rig.level, 2);
    CHECK(rig.Stays(PublishedLightingState::Waiting, 3));
    LitVersion next;
    REQUIRE((rig.Save(next, 2) && rig.scene.SettleChanges()));
    CHECK(rig.State() == PublishedLightingState::Registered);
}

// 기다릴 판을 적지 못하면 미리보기를 바로 놓는다.
TEST(StaticLightingWorld_UnrecordedPublishEndsPreview) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    lightmap_preview_test::FailingAllocator allocator(env.allocator);
    PublishRig rig(env);
    rig.scene.worldAllocator = &allocator;
    REQUIRE(rig.Begin());
    allocator.failAt = allocator.allocations + 1;
    rig.Finish(rig.level, 1);
    CHECK(allocator.allocations == allocator.failAt);
    LevelLightingRegistry& registry = *rig.scene.registry;
    CHECK((registry.Preview() == nullptr && !registry.IsPreviewFinishing()));
    REQUIRE(rig.Show());
    rig.Finish(rig.level, 1);
    CHECK((registry.Preview() != nullptr && registry.IsPreviewFinishing()));
}

} // namespace lightmap_preview_publish_tests

#endif
