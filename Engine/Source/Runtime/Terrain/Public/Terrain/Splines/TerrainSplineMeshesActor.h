#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <Terrain/Splines/TerrainSplineMeshRecord.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 지형 spline의 점과 segment가 만든 메시를 담는 Actor다(Docs/Design/Terrain 8.13.5절 — UE
// ALandscapeSplineMeshesActor). region이 있는 지형은 칸마다 하나라 region과 함께 스트리밍되고, 칸에
// 두지 않는 메시는 늘 로드되는 하나에 모인다. TerrainTools의 TerrainSplineMeshUpdate가 spline에서
// 구해 만들고 고친다. 직접 만들거나 고치지 않는다: 다음 갱신이 되돌린다.
//
// 레벨에 저장하지만 undo에는 남지 않는다. Outliner에 나오지 않고, 화면에서 누르면 지형이 골라진다.
//
// 사용 예:
//   for (const ObjectHandle actor : terrainSubsystem->SplineMeshActors()) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_TERRAIN_API TerrainSplineMeshesActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainSplineMeshesActor(Allocator& allocator) noexcept;

    // 선언 root의 기본값이다(Mobility Static).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 메시 컴포넌트가 붙는 root다. 방향과 크기는 spline component와 같고, 자리는 칸이면 그 칸 땅의
    // 가운데, 아니면 spline component의 자리다.
    ObjectHandle SceneRootHandle() const noexcept {
        return sceneRoot.Handle();
    }

#if ROCKS_WITH_EDITOR_DATA
    bool IsListedInOutliner() const noexcept override {
        return false;
    }

    // 등록된 지형의 주인이다. 없으면 자신이다(고를 수 없으므로 아무것도 골라지지 않는다).
    ObjectHandle PickTarget() const noexcept override;

    // 지형의 GUID다. 주인 Actor를 이것으로 찾는다.
    ROCKS_PROPERTY(EditorOnly)
    Guid terrainGuid;

    // isCell이면 region 격자의 칸이다. 아니면 늘 로드되는 하나이고 뜻이 없다.
    ROCKS_PROPERTY(EditorOnly)
    IntVec2 cell;

    ROCKS_PROPERTY(EditorOnly)
    bool isCell = false;

    // 메시의 자리를 잰 root의 자리다(spline component의 좌표). 격자가 바뀌어 root가 옮겨 갈 때,
    // 다시 구하지 못한 메시를 제자리에 두는 데 쓴다.
    ROCKS_PROPERTY(EditorOnly)
    Vec3d origin;

    // 가진 메시들의 출처다.
    ROCKS_PROPERTY(EditorOnly)
    Array<TerrainSplineMeshRecord> meshes;
#endif

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;

#if ROCKS_WITH_EDITOR_DATA
    // 지형 색인(TerrainWorldSubsystem::SplineMeshActors)에 들고 난다.
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;
#endif
};

} // namespace rocks
