// 높이 그림으로 미는 메시의 유효성 판정 시험이다(Docs/Design/Ignis 14.8.10절 — IG3g): 추출한
// 지문과의 비교, 배율만 고침, 쥐거나 없는 높이 그림.
#include "IgnisDisplacedMeshFixture.h"
#include "IgnisValidityFixture.h"

using namespace rocks;
namespace ignis_validity_displaced_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

namespace {

constexpr CornellPart Block = CornellPart::ShortBlock;

} // namespace

// 추출과 같은 키를 만든다. 미는 값을 고치면 무효이고 되돌리면 유효하다.
TEST(IgnisValidity_Displaced) {
    DisplacedScene scene;
    REQUIRE(scene.ready);
    const LightmapInstanceEntry entry = BakeEntry(scene, Block);
    REQUIRE(entry.inputFingerprint != 0);
    World& world = scene.GetWorld();
    const ObjectHandle block = scene.box.meshes[static_cast<usize>(Block)];
    IgnisValidityProvider provider(scene.set);
    CHECK(provider.IsInstanceValid(world, block, entry));
    provider.Update();
    CHECK((provider.Revision() == 1u && provider.IsInstanceValid(world, block, entry)));
    CHECK(provider.FindLightmapResolution(scene.assets.mesh).HasValue());

    REQUIRE(ScaleDisplacement(scene, scene.assets.mesh, HeightMagnitude * 2.0f));
    provider.Update();
    CHECK((provider.Revision() == 2u && !provider.IsInstanceValid(world, block, entry)));
    REQUIRE(ScaleDisplacement(scene, scene.assets.mesh, HeightMagnitude));
    provider.Update();
    CHECK((provider.Revision() == 3u && provider.IsInstanceValid(world, block, entry)));

    // 높이 그림의 표시만 바뀌면 다시 읽고 알리지 않는다.
    const uint64 reads = provider.ReadCount();
    REQUIRE(scene.set.MarkDirty(scene.assets.height).IsOk());
    provider.Update();
    CHECK((provider.Revision() == 3u && provider.ReadCount() == reads + 1));

    // 칸을 없애면 밀기 전 모양이다.
    REQUIRE(StopDisplacing(scene, scene.assets.mesh));
    provider.Update();
    CHECK((provider.Revision() == 4u && !provider.IsInstanceValid(world, block, entry)));
}

// 쥔 높이 그림이면 앞선 답을 두고 다시 읽는다. 없으면 실패라 무효이고, 파일이 생기면 메시를 고치지
// 않아도 다시 읽는다.
TEST(IgnisValidity_DisplacedFiles) {
    SavedDisplacedScene scene("ignis-validity-displaced");
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    const LightmapInstanceEntry entry = BakeEntry(fixture, Block);
    REQUIRE(entry.inputFingerprint != 0);
    const usize open = fixture.set.Count();
    World& world = fixture.GetWorld();
    const ObjectHandle block = fixture.box.meshes[static_cast<usize>(Block)];
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, block, entry));
    scene.Hold("AssemblyHeight.rasset");
    provider.Update();
    CHECK((provider.ReadCount() == 1u && provider.Revision() == 0u));
    scene.Hold(nullptr);
    WaitForRetry(provider);
    CHECK((provider.ReadCount() == 2u && provider.Revision() == 1u));
    CHECK(provider.IsInstanceValid(world, block, entry));

    REQUIRE(scene.RemoveFile(AssemblyHeightName));
    provider.Update();
    CHECK((provider.Revision() == 2u && !provider.IsInstanceValid(world, block, entry)));
    REQUIRE(scene.RestoreFile(AssemblyHeightName));
    provider.Update();
    CHECK((provider.Revision() == 3u && provider.IsInstanceValid(world, block, entry)));
    CHECK(fixture.set.Count() == open);
}

} // namespace ignis_validity_displaced_tests_file
