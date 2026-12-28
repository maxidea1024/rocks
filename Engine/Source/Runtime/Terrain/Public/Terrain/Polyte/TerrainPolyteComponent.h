#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Polyte/TerrainPolyteSection.h>
#include <Terrain/TerrainAllocator.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

class RenderTerrainScene;
struct TerrainMaterialParameterValue;

// 지형 component 묶음 하나를 Polyte로 그리는 메시다(Docs/Design/Terrain 16.7절 — UE
// ULandscapeNaniteComponent). TerrainPolyteSystem이 TerrainPolyteActor에 만들고 지운다. 저장하지
// 않는다. 충돌, 내비게이션, 집기가 없고, 이것을 가리키는 지형 component가 있을 때만 보인다. 직접
// 만들거나 고치지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Terrain Polyte Mesh", HiddenInPicker)
class ROCKS_TERRAIN_API TerrainPolyteComponent final : public StaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    static constexpr const char* PolyteCollisionProfileName = "NoCollision";

    // 지형이 그리지 않는 것(거리장, 간접광, WPO)을 끈다.
    explicit TerrainPolyteComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(PolyteCollisionProfileName);
    }

    // 섹션마다 그 지형 component의 머티리얼을 갖춘다. components는 묶음의 차례이고 비어 있지 않다.
    // 조합, 텍스처, proxy 값이 그대로인 섹션은 다시 만들지 않는다. 등록된 동안에만 부른다.
    //
    // 참이면 모든 섹션을 그릴 수 있다. 거짓이면 조합을 얻지 못한 섹션이 있으므로 이 메시로 그리면
    // 안 된다(까닭은 한 번 Error로 남긴다. 다시 부르면 다시 해 본다). 오류: 렌더 연결이나 머티리얼
    // 접점이 없거나 component의 heightmap이 없음 NotReady, component를 빌리지 못함, 할당 실패.
    // 오류면 고치지 못한 섹션은 앞의 것이다.
    //
    // 사용 예:
    //   auto complete = mesh.UpdateSections(group.components.View());
    //   if (complete && complete.Value()) { /* 지형 component를 이 메시에 잇는다 */ }
    Result<bool> UpdateSections(Span<const ObjectHandle> components) noexcept;

    // 바뀐 proxy 값 하나를 섹션마다 넣는다. previousRevision은 바뀌기 전의 번호다. 거짓이면 그
    // 번호의 섹션이 아니거나 넣지 못했으므로 UpdateSections를 다시 부른다.
    bool ApplyMaterialParameter(const TerrainMaterialParameterValue& value, uint64 previousRevision,
                                uint64 revision) noexcept;

    // 섹션의 머티리얼이다(진단과 시험). 다음 UpdateSections나 등록 해제까지 유효하다.
    Span<const TerrainPolyteSection> Sections() const noexcept {
        return sections_.View();
    }

    // 머티리얼의 Actor Position 노드가 읽는 자리다. heightmap과 같은 값이 되게 지형 Actor의 자리를
    // 준다.
    void SetTerrainActorLocation(const Vec3d& location) noexcept;

    SceneMaterialRef RenderMaterial(uint32 slot) const noexcept override;

    Vec3d ActorLocationForSceneProxy() const noexcept override {
        return terrainActorLocation_;
    }

    bool DrawsOnlyAsPolyte() const noexcept override {
        return true;
    }

protected:
    void OnUnregister() noexcept override;

private:
    // section을 component의 지금 값으로 맞춘다. 바뀌었으면 changed를 세운다.
    Result<void> UpdateSection(RenderTerrainScene& scene, ObjectHandle component,
                               TerrainPolyteSection& section, bool& changed) noexcept;
    // 머티리얼과 텍스처를 놓고 비운다.
    void ReleaseSection(TerrainPolyteSection& section) noexcept;
    void ReleaseSections() noexcept;

    ROCKS_NATIVE() Array<TerrainPolyteSection> sections_ { TerrainAllocator() };
    ROCKS_NATIVE() Vec3d terrainActorLocation_ {};
};

} // namespace rocks
