#include <RenderData/SceneChangeList.h>
#include <TestSupport/Test.h>

// 장면 바뀜 마커 시험이다(Docs/Design/RocksStrata 37.13절 4 — Realtime이 꺼진 viewport가 받아들여진
// packet의 바뀜으로 다시 그린다): 빈 목록은 바뀜이 없다, 목록 칸 모두(칸마다 항목 하나)·바뀜 표시
// 넷·기본 머티리얼은 바뀜이다, pendingLoads·texturesSettling·천 갱신·SVT 스트리밍 요청만으로는
// 바뀜이 아니다. SceneChangeList에 목록 칸을 더하면 Lists 시험에도 한 줄 더한다.

using namespace rocks;

namespace scene_change_marker_tests_file {

using render::HasSceneChanges;
using render::SceneChangeList;

namespace {

// field 목록 칸에만 항목 하나를 둔 변경 목록이 바뀜인가다(항목 값은 보지 않는다 — 기본값).
template <typename T>
bool SceneChangeMarkerMarks(Span<const T> SceneChangeList::* field) noexcept {
    const T item{};
    SceneChangeList changes;
    changes.*field = Span<const T>(&item, 1);
    return HasSceneChanges(changes);
}

} // namespace

TEST(EditorFramework_SceneChangeMarkerEmpty) {
    SceneChangeList changes;
    CHECK(!HasSceneChanges(changes));
    // 남은 로드 수는 packet마다 싣는 지금 값이다(바뀜 아님).
    changes.pendingLoads = 3;
    CHECK(!HasSceneChanges(changes));
    // 텍스처가 자리를 잡는 중인지도 packet마다 싣는 지금 값이다(바뀜 아님).
    changes.texturesSettling = true;
    CHECK(!HasSceneChanges(changes));
    // 천 갱신은 매 packet 온다(값 바뀜은 렌더러가 따로 본다 — 목록 유무는 바뀜 아님).
    CHECK(!SceneChangeMarkerMarks(&SceneChangeList::clothUpdates));
    // SVT 스트리밍 요청은 소비자가 프레임마다 싣는다(Renderer 48.9절 2 — 바뀜 아님).
    CHECK(!SceneChangeMarkerMarks(&SceneChangeList::sparseVolumeTextureRequests));
}

// 가상 텍스처의 미리 부르기는 화면을 바꾸지 않지만 한 번만 실으므로 빈 packet으로 버리지 않는다.
TEST(EditorFramework_SceneChangeMarkerRequests) {
    SceneChangeList changes;
    CHECK(!render::HasSceneRequests(changes));
    const render::RenderVirtualTexturePreload preload{};
    changes.virtualTexturePreloads = Span<const render::RenderVirtualTexturePreload>(&preload, 1);
    CHECK(render::HasSceneRequests(changes) && !HasSceneChanges(changes));
}

// 간접 메시는 다시 그려야 하지만, 그것을 읽지 않는 그림(경로 추적의 누적)은 이어진다.
TEST(EditorFramework_SceneChangeMarkerIndirectMeshes) {
    SceneChangeList changes;
    const render::RenderInstanceIndirectMesh indirect{};
    changes.indirectMeshes = Span<const render::RenderInstanceIndirectMesh>(&indirect, 1);
    CHECK(HasSceneChanges(changes) && !render::HasDrawnSceneChanges(changes));
    const render::RenderInstanceMeshUpdate update{};
    changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&update, 1);
    CHECK(render::HasDrawnSceneChanges(changes));
}

// 준비 요청은 그림을 바꾸지 않지만, 그리는 프레임이 있어야 끝난다(Renderer 53.14.8절).
TEST(EditorFramework_SceneChangeMarkerMeshPrepares) {
    SceneChangeList changes;
    const render::RenderInstanceMeshPrepare prepare{};
    changes.meshPrepares = Span<const render::RenderInstanceMeshPrepare>(&prepare, 1);
    CHECK(HasSceneChanges(changes) && !render::HasDrawnSceneChanges(changes));
}

TEST(EditorFramework_SceneChangeMarkerLists) {
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::subsurfaceProfileAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::subsurfaceProfileUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightmapAtlasAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightmapAtlasReplaces));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightmapAtlasRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::materialAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::materialUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::meshAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::removes));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::adds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::meshUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::indirectMeshes));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::transforms));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::boundsUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::instanceGroupUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::flagUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::sectionStateUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::skinPoses));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::materialAssignments));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::meshRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::materialRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::subsurfaceProfileRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::lightTransforms));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::reflectionCaptureRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::reflectionCaptureAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::reflectionCaptureUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::reflectionCaptureRefreshes));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::decalRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::decalAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::decalUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::localFogVolumeRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::localFogVolumeAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::localFogVolumeUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainEditorFlagUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainCustomPrimitiveDataUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainPolyteUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::terrainEditorDisplayUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::heterogeneousVolumeRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::heterogeneousVolumeAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::heterogeneousVolumeUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::virtualTextureVolumeRemoves));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::virtualTextureVolumeAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::virtualTextureVolumeUpdates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::virtualTextureInvalidates));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::sparseVolumeTextureAdds));
    CHECK(SceneChangeMarkerMarks(&SceneChangeList::sparseVolumeTextureRemoves));
}

TEST(EditorFramework_SceneChangeMarkerFlags) {
    SceneChangeList fog;
    fog.fogChanged = true;
    CHECK(HasSceneChanges(fog));

    SceneChangeList sky;
    sky.skyLightChanged = true;
    CHECK(HasSceneChanges(sky));

    SceneChangeList atmosphere;
    atmosphere.skyAtmosphereChanged = true;
    CHECK(HasSceneChanges(atmosphere));

    SceneChangeList cloud;
    cloud.volumetricCloudChanged = true;
    CHECK(HasSceneChanges(cloud));

    SceneChangeList defaults;
    defaults.engineDefaultMaterial = render::RenderMaterialId{SlotHandle{0, 1}};
    CHECK(HasSceneChanges(defaults));

    SceneChangeList released;
    released.releaseEngineDefaultMaterial = true;
    CHECK(HasSceneChanges(released));
}

} // namespace scene_change_marker_tests_file
