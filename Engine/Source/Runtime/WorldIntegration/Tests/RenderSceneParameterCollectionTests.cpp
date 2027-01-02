#include "ParameterCollectionWorldRig.h"
#include "RenderSceneTestSupport.h"
#include "ShaderBundleTestSupport.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <RenderData/RenderParameterCollectionUpdate.h>
#include <TestSupport/Test.h>

// World가 가진 파라미터 컬렉션 값이 장면 packet으로 나가는 규칙과, 컬렉션의 배치가 낡은 새 판을
// 버리는 규칙의 시험이다(Docs/Design/MaterialSystem 9.9절).
namespace rocks::test {

namespace render_scene_parameter_collection_tests_file {

using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::shader_bundle_test_support;
using namespace rocks::collection_world_test;

// 컬렉션을 읽는 AssetManager와, 그것을 쓰는 World의 렌더 연결이다.
struct SendRig {
    bool Start(bool refreshable = false) noexcept {
        return assets.CookStandard() && collections.StartAssets(refreshable) &&
               collections.MakeResident(StormId, storm) && scene.Begin() && Values() != nullptr &&
               Values()->BindManager(*collections.manager).IsOk() && Prime(scene);
    }

    ParameterCollectionSubsystem* Values() noexcept {
        return scene.world->GetSubsystem<ParameterCollectionSubsystem>();
    }

    bool SetFog(float value) noexcept {
        return Values()->SetScalar(Storm, assets.NameOf("Fog"), value).IsOk();
    }

    // 한 프레임을 만들고 그 packet의 컬렉션 갱신을 돌려준다.
    Span<const render::RenderParameterCollectionUpdate> Frame() noexcept {
        return scene.Frame(frame) && frame.packets.Size() == 1
                   ? frame.packets[0].changes.parameterCollectionUpdates
                   : Span<const render::RenderParameterCollectionUpdate>{};
    }

    // 이번 packet이 Storm의 지금 값 하나만 싣는가다.
    bool SendsStorm(float fog) noexcept {
        const Span<const render::RenderParameterCollectionUpdate> updates = Frame();
        auto constants = Values()->Constants(Storm);
        if (!constants || updates.Size() != 1 || !(updates[0].collection == Storm) ||
            !(updates[0].layout == constants.Value().layout) ||
            updates[0].values.Size() != constants.Value().vectors.Size()) {
            return false;
        }

        // Fog는 가장 깊은 base의 첫 scalar다.
        return updates[0].values[0].x == fog;
    }

    void Commit(bool accepted = true) noexcept {
        scene.connection->Commit(accepted);
    }

    CollectionAssets assets;
    CollectionWorldRig collections{assets};
    LoadTicket storm;
    SceneRig scene;
    RenderSceneFrame frame;
};

// 쓰지 않은 컬렉션은 보내지 않고, 쓴 컬렉션은 처음 한 번과 바뀔 때마다 마지막 값을 보낸다.
TEST(WorldIntegration_ParameterCollectionsSendChanges) {
    SendRig rig;
    REQUIRE(rig.Start());
    CHECK(rig.Frame().IsEmpty());
    rig.Commit();

    auto used = rig.Values()->Use(Storm);
    REQUIRE(used && used.Value() == ParameterCollectionState::Ready);
    CHECK(rig.SendsStorm(StormFog));
    rig.Commit();
    CHECK(rig.Frame().IsEmpty());
    rig.Commit();

    REQUIRE(rig.SetFog(2.0f) && rig.SetFog(3.0f));
    CHECK(rig.SendsStorm(3.0f));
    // packet은 컴포넌트가 아니라 프레임의 메모리를 가리킨다.
    REQUIRE(rig.SetFog(4.0f));
    CHECK(rig.frame.packets[0].changes.parameterCollectionUpdates[0].values[0].x == 3.0f);
    rig.Commit();
    CHECK(rig.SendsStorm(4.0f));
    rig.Commit();
    REQUIRE(rig.SetFog(4.0f));
    CHECK(rig.Frame().IsEmpty());
    rig.Commit();
}

// 거절된 packet의 값은 다음 packet이 마지막 값으로 다시 싣는다.
TEST(WorldIntegration_ParameterCollectionsResendRejected) {
    SendRig rig;
    REQUIRE(rig.Start());
    REQUIRE(rig.Values()->Use(Storm));
    CHECK(rig.SendsStorm(StormFog));
    rig.Commit(false);
    CHECK(rig.SendsStorm(StormFog));
    rig.Commit(false);
    REQUIRE(rig.SetFog(2.0f));
    CHECK(rig.SendsStorm(2.0f));
    rig.Commit();
    CHECK(rig.Frame().IsEmpty());
    rig.Commit();
}

// 새 연결의 장면은 비어 있으므로 바뀌지 않은 값도 다시 보낸다.
TEST(WorldIntegration_ParameterCollectionsFollowTheConnection) {
    SendRig rig;
    REQUIRE(rig.Start());
    REQUIRE(rig.Values()->Use(Storm) && rig.SetFog(2.0f));
    CHECK(rig.SendsStorm(2.0f));
    rig.Commit();
    REQUIRE(rig.scene.scene->AttachConnection(nullptr));
    REQUIRE(rig.scene.scene->AttachConnection(rig.scene.connection.Get()));
    CHECK(rig.SendsStorm(2.0f));
    rig.Commit();
    CHECK(rig.Frame().IsEmpty());
    rig.Commit();
}

// 다시 저장해 배치가 바뀐 컬렉션은 새 배치와 함께 나간다.
TEST(WorldIntegration_ParameterCollectionsSendTheNewLayout) {
    CollectionAssets edited;
    REQUIRE(edited.ready && edited.AddStandard() && edited.Scalar(StormId, "Extra", 9.0f) &&
            edited.Cook());
    SendRig rig;
    REQUIRE(rig.Start(true));
    REQUIRE(rig.Values()->Use(Storm) && rig.SetFog(2.0f));
    REQUIRE(rig.SendsStorm(2.0f));
    const ContentHash before = rig.frame.packets[0].changes.parameterCollectionUpdates[0].layout;
    rig.Commit();
    REQUIRE(rig.collections.Save(edited, {StormId}));
    rig.Values()->RequestChangedCollections();
    REQUIRE(rig.collections.Settle());
    // 사용자가 정한 값은 새 판에도 남는다.
    CHECK(rig.SendsStorm(2.0f));
    CHECK(!(rig.frame.packets[0].changes.parameterCollectionUpdates[0].layout == before));
    rig.Commit();
}

// 컬렉션의 배치만 바뀐 새 판은 버리고 지금 판이 계속 보인다. 다시 쿠킹한 판은 바꾼다.
TEST(WorldIntegration_StaleCollectionLayoutKeepsTheVersion) {
    SystemAllocator allocator;
    BundleDesc shown(allocator, 1);
    BundleDesc stale(allocator, 2);
    BundleDesc recooked(allocator, 2);
    REQUIRE(shown.ok && stale.ok && recooked.ok);
    ContentHash oldLayout;
    oldLayout.bytes[0] = 1;
    ContentHash newLayout;
    newLayout.bytes[0] = 2;
    const Vec4 values[] = {Vec4(1.0f, 0.0f, 0.0f, 0.0f)};
    const material::MaterialCollectionValues collection{Storm, newLayout, values};
    const auto reads = [&collection](BundleDesc& bundle, const ContentHash& layout) noexcept {
        bundle.desc.parameterCollectionCount = 1;
        bundle.desc.parameterCollections =
            Span<const material::MaterialCollectionValues>(&collection, 1);
        return bundle.artifact.collections.TryPushBack(0).IsOk() &&
               bundle.artifact.collectionLayouts.TryPushBack(layout).IsOk();
    };
    REQUIRE(reads(stale, oldLayout) && reads(recooked, newLayout));

    SceneRig rig;
    REQUIRE(rig.Begin() && Prime(rig));
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.state = MaterialRenderState::Ready;
    entry.desc = &shown.desc;
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);

    rig.resources.Ensure(MaterialAsset).nextDesc = &stale.desc;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastVerdict == MaterialNextVerdict::Drop);
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    // 버린 판은 남지 않아 다른 작업을 기다리게 하지 않는다.
    CHECK(!rig.connection->HasReadyRefresh());
    rig.connection->Commit(true);

    rig.resources.Ensure(MaterialAsset).nextDesc = &recooked.desc;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastVerdict == MaterialNextVerdict::Publish);
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 1);
    rig.connection->Commit(true);
}

} // namespace render_scene_parameter_collection_tests_file

} // namespace rocks::test
