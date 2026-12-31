// 같은 장면을 다시 추출한 값만 옮기는 것의 시험이다(Docs/Design/Ignis 14.20.9절 IG-V6b).
#include "../Private/Session/Follow/AdoptSceneValues.h"
#include "ExtractBothWays.h"
#include "IgnisExtractFixture.h"

#include <Ignis/BakeSceneExtract.h>
#include <TestSupport/Test.h>

namespace rocks::adopt_scene_values_tests_file {

using namespace rocks::ignis_extract_test;

// 장면은 그대로이고 지문이 달라진 편집 뒤에, 값만 옮긴 옛 결과가 새 추출과 모두 같다. 옮길 칸을
// 빠뜨리면 다르다.
TEST(AdoptSceneValues_MatchesNewExtraction) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const auto setResolution = [&](bool isOverridden) noexcept {
        return fixture.EditPart(CornellPart::Floor, [&](StaticMeshComponent& component) noexcept {
            component.SetOverrideLightMapRes(isOverridden);
            return component.SetOverriddenLightMapRes(StaticMeshDefaultLightMapResolution);
        });
    };
    REQUIRE(setResolution(true));
    BakeExtractResult running;
    REQUIRE(ExtractBakeScene(fixture.GetWorld(), fixture.Options(), running));
    REQUIRE(setResolution(false));
    // 거리장 설정은 굽는 모양에 닿지 않지만 메시의 키는 달라진다.
    REQUIRE(EditAsset<StaticMesh>(fixture.set, fixture.mesh, [](StaticMesh& value) noexcept {
        value.sourceLods[0].build.distanceFieldResolutionScale = 2.0f;
    }));
    BakeExtractResult edited;
    BakeExtractResult expected;
    REQUIRE(ExtractBakeScene(fixture.GetWorld(), fixture.Options(), edited));
    REQUIRE(ExtractBakeScene(fixture.GetWorld(), fixture.Options(), expected));
    CHECK(running.bakeFingerprint != expected.bakeFingerprint);
    REQUIRE((running.lightmapMeshes.Size() == 1 && expected.lightmapMeshes.Size() == 1));
    CHECK(!(running.lightmapMeshes[0] == expected.lightmapMeshes[0]));

    // 후보는 같은 장면이면 장면을 비운다.
    edited.scene = BakeScene(fixture.env.allocator);
    bake_session::AdoptSceneValues(edited, running);
    CHECK(SameExtraction(running, expected));
}

} // namespace rocks::adopt_scene_values_tests_file
