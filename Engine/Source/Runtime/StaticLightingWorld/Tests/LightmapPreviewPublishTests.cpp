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

    // 한 변이 side인 atlas 하나를 가진 미리보기를 만들어 다음 것으로 시작한다. maximumBytes는
    // 등록부에 넣을 때 본다.
    LightmapPreview* BeginNext(uint32 side = 4, uint64 maximumBytes = 0,
                               const CancelToken& cancel = {}) noexcept {
        LightmapPreviewDesc desc(scene.env.allocator);
        desc.maximumBytes = maximumBytes;
        desc.cancel = cancel;
        if (!desc.atlases.TryPushBack(LightmapPreviewDesc::AtlasSize{side, side})) {
            return nullptr;
        }

        auto created = LightmapPreview::Create(scene.env.allocator, Move(desc));
        auto begun = created ? scene.registry->BeginNextPreview(Move(created.Value()))
                             : Result<LightmapPreview*>::Failure(created.Error());
        return begun ? begun.Value() : nullptr;
    }

    // 화면이 지금 미리보기를 쓰는지 적는다.
    void NoteShown(bool isShown) noexcept {
        LightmapPreviewDisplay display;
        display.isShown = isShown;
        scene.registry->Preview()->NoteDisplay(display);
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

// 화면이 쓰는 동안에만 다음 것을 따로 준비한다.
TEST(StaticLightingWorld_RegistryPreparesNextPreview) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.scene.registry;
    LightmapPreview* shown = registry.Preview();
    CHECK(registry.BeginNextPreview({}).Error() == ErrorCode::InvalidArgument);
    CHECK((registry.Preview() == shown && registry.NextPreview() == nullptr));

    LightmapPreview* next = rig.BeginNext();
    REQUIRE((next != nullptr && next != shown));
    CHECK((registry.Preview() == shown && registry.NextPreview() == next));
    CHECK((registry.FindPreview(shown->Serial()) == shown &&
           registry.FindPreview(next->Serial()) == next && registry.FindPreview(0) == nullptr));

    // 준비하는 동안 또 바꾸면 앞에 준비하던 것을 놓는다.
    const uint64 droppedSerial = next->Serial();
    next = rig.BeginNext();
    REQUIRE(next != nullptr);
    CHECK((registry.Preview() == shown && registry.NextPreview() == next));
    CHECK(registry.FindPreview(droppedSerial) == nullptr);

    const uint64 shownSerial = shown->Serial();
    registry.SwitchPreview();
    CHECK((registry.Preview() == next && registry.NextPreview() == nullptr));
    CHECK(registry.FindPreview(shownSerial) == nullptr);

    // 화면이 아직(또는 숨겨서) 쓰지 않으면 바로 바꾼다.
    LightmapPreview* replacing = rig.BeginNext();
    REQUIRE(replacing != nullptr);
    CHECK((registry.Preview() == replacing && registry.NextPreview() == nullptr));

    // 새 굽기의 BeginPreview와 EndPreview는 둘 다 놓는다.
    rig.NoteShown(true);
    REQUIRE((rig.BeginNext() != nullptr && registry.NextPreview() != nullptr && rig.Show()));
    CHECK(registry.NextPreview() == nullptr);
    REQUIRE((rig.BeginNext() != nullptr && registry.NextPreview() != nullptr));
    registry.EndPreview();
    CHECK((registry.Preview() == nullptr && registry.NextPreview() == nullptr));

    // 앞의 것이 없으면 그것이 처음 것이다.
    REQUIRE(rig.BeginNext() != nullptr);
    CHECK((registry.Preview() != nullptr && registry.NextPreview() == nullptr));
}

// 다음 것이 켜지기 전에 굽기가 끝나면 화면의 것이 게시한 판을 기다린다.
TEST(StaticLightingWorld_FinishDropsNextPreview) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    PublishRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.scene.registry;
    LightmapPreview* shown = registry.Preview();
    REQUIRE((rig.BeginNext() != nullptr && registry.NextPreview() != nullptr));
    rig.Finish(rig.level, 1);
    CHECK((registry.Preview() == shown && registry.NextPreview() == nullptr));
    CHECK(registry.IsPreviewFinishing());

    // 끝낸 것 위에 새로 시작하면 기다리지 않는다.
    LightmapPreview* begun = rig.BeginNext();
    CHECK((begun != nullptr && registry.Preview() == begun && !registry.IsPreviewFinishing()));

    // 그사이 화면에서 숨겼으면 둘 다 놓는다.
    rig.NoteShown(true);
    REQUIRE((rig.BeginNext() != nullptr && registry.NextPreview() != nullptr));
    rig.NoteShown(false);
    rig.Finish(rig.level, 1);
    CHECK((registry.Preview() == nullptr && registry.NextPreview() == nullptr));
}

// 둘의 그림이 상한을 넘으면 앞의 것을 먼저 놓는다.
TEST(StaticLightingWorld_NextPreviewStaysWithinLimit) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    for (const bool isWithin : {false, true}) {
        PublishRig rig(env);
        REQUIRE(rig.Begin());
        LevelLightingRegistry& registry = *rig.scene.registry;
        registry.EndPreview();
        REQUIRE(rig.BeginNext(8) != nullptr);
        rig.NoteShown(true);
        const uint64 shownBytes = LightmapPreview::ImageBytes(registry.Preview()->Desc());
        const uint64 limit = shownBytes + shownBytes / 4 - (isWithin ? 0u : 1u);
        LightmapPreview* next = rig.BeginNext(4, limit);
        REQUIRE(next != nullptr);
        CHECK((registry.Preview() == next) == !isWithin);
        CHECK((registry.NextPreview() == next) == isWithin);
    }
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

    // 취소된 것만 놓는다. 앞의 것이 취소되면 다음 것이 그 자리에 온다.
    registry.EndPreview();
    for (const bool isShownCancelled : {false, true}) {
        auto shown = CancelSource::Create(env.allocator);
        auto next = CancelSource::Create(env.allocator);
        REQUIRE((shown && next));
        registry.EndPreview();
        const LightmapPreview* first = rig.BeginNext(4, 0, shown.Value().Token());
        rig.NoteShown(true);
        const LightmapPreview* second = rig.BeginNext(4, 0, next.Value().Token());
        REQUIRE((registry.UpdateValidity() && registry.Preview() == first &&
                 registry.NextPreview() == second));
        (isShownCancelled ? shown : next).Value().Cancel();
        REQUIRE(registry.UpdateValidity());
        CHECK((registry.Preview() == (isShownCancelled ? second : first) &&
               registry.NextPreview() == nullptr));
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
