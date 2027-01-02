#include "../../EnginePlume/Tests/EnginePlumeStaticMeshWorldRig.h"

#include <Object/ObjectAccessContext.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeRegistryAssetLookup.h"

// 에셋 찾기(PlumeRegistryAssetLookup) 시험이다: 에셋 매니저가 있는 World에서 메시 에셋 객체의
// 에셋 id를 World 문맥 밖과 안(BuildParticles·World tick처럼 World 문맥이 열린 동안)에서 모두
// 찾는다. 전에는 World 문맥 안에서 에셋 Registry의 Package 읽기가 WrongContext라 Sprite
// 머티리얼이 모두 기본 머티리얼로 그려졌다(2027-01-01 Sandbox plume-sprites).
namespace rocks::plume_registry_asset_lookup_test {

namespace {

using namespace rocks::engine_plume_static_mesh_world_test;

TEST(PlumeRender_RegistryAssetLookupInWorldScope) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle component = rig.AddMeshComponent(actor, MeshOneQuad);
    REQUIRE(!component.IsNull());
    REQUIRE(rig.SettleAndTick());
    auto lease = rig.manager->AcquireResidentLease(MeshId(MeshOneQuad));
    REQUIRE(lease);
    ObjectHandle mesh;
    REQUIRE(rig.manager->With(
        lease.Value(), [&](ObjectHandle representative) noexcept { mesh = representative; }));
    REQUIRE(!mesh.IsNull());

    PlumeRegistryAssetLookup lookup(*rig.world);
    CHECK(lookup.MeshAsset(mesh) == MeshId(MeshOneQuad));
    {
        const ObjectAccessScope scope(rig.world->Access());
        CHECK(lookup.MeshAsset(mesh) == MeshId(MeshOneQuad));
        // 타입이 다르면(메시는 머티리얼·텍스처가 아님) null id이고, World 객체도 null id다.
        CHECK(lookup.MaterialAsset(mesh).IsNull());
        CHECK(lookup.TextureAsset(mesh).IsNull());
        CHECK(lookup.MeshAsset(component).IsNull());
    }
}

} // namespace

} // namespace rocks::plume_registry_asset_lookup_test
