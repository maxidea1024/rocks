#pragma once

#include "MaterialSceneInstanceGroups.h"
#include "MaterialSceneSkinned.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>

// 장면 CP(custom primitive data — Docs/Design/Renderer 58.9절 시험 6)다. 머티리얼이 번호로 읽은
// 값으로 칠하고 민 물체를, 상수로 칠하고 변환을 그만큼 옮긴 물체와 프레임마다 대조한다: 화면,
// 깊이, velocity, 그림자 atlas. view, 조명, 읽은 값은 장면 IG와 같다.
//
// 프레임: (1) 추가, (2) 변경 없음, (3) 미는 높이를 바꿈, (4) 색을 바꿈, (5) 카메라 이동. 표면의
// 색은 (4)부터 상수와 같고 그 앞은 다르다. 안개와 이종 볼륨은 앞 프레임의 이력을 섞으므로 (3)까지
// 상수와 같고 (4)부터 다르다.
namespace sandbox {

inline constexpr rocks::uint32 PrimitiveDataSceneFrames = 5;
inline constexpr rocks::render::RenderSceneId PrimitiveDataSceneId{93, 1, 0};

// 따로 그리는 부분이다.
enum class PrimitiveDataScenePart : rocks::uint8 {
    // 보통 메시, 인스턴스 묶음, 스플라인 메시, 스킨 메시다.
    Meshes,
    // Polyte로 그리는 메시 하나다. Deferred만 그린다.
    Polyte,
    // 세워 놓은 지형 component 하나다.
    Terrain,
    // 이종 볼륨 하나다. Deferred만 그린다.
    Volume,
    // 볼륨 안개와, 그 안의 Volume 머티리얼 상자다.
    Fog,
    Count
};

inline constexpr rocks::uint32 PrimitiveDataSceneParts =
    static_cast<rocks::uint32>(PrimitiveDataScenePart::Count);

const char* PrimitiveDataScenePartName(PrimitiveDataScenePart part) noexcept;

// 물체를 그리는 방법이다.
enum class PrimitiveDataSceneMode : rocks::uint8 {
    // 상수로 칠하고 변환을 옮긴다(기준 그림).
    Constants,
    // 머티리얼이 custom primitive data를 읽는다.
    Values
};

struct PrimitiveDataSceneMaterials {
    rocks::render::RenderMaterialId surface;
    rocks::render::RenderMaterialId surfaceReference;
    rocks::render::RenderMaterialId volume;
    rocks::render::RenderMaterialId volumeReference;
};

// 장면이 쓰는 메시와 지형의 높이 텍스처다. 물체의 메시는 머티리얼이 미는 만큼 bounds가 넓어야
// 한다(WidenPrimitiveDataSceneBounds).
struct PrimitiveDataSceneAssets {
    rocks::render::RenderMeshId cube;
    rocks::render::RenderMeshId column;
    rocks::render::RenderMeshId tube;
    rocks::render::RenderMeshId polyte;
    rocks::uint32 polyteSections = 1;
    rocks::render::RenderMeshId plane;
    rocks::render::RenderHandle heightmap;
};

// 메시의 bounds를 머티리얼이 미는 거리보다 넓힌다.
void WidenPrimitiveDataSceneBounds(rocks::render::RenderMeshDesc& desc) noexcept;

// 한 프레임의 변경이다. 배열을 갖고 있으므로 렌더러가 packet을 적용할 때까지 살아 있어야 하고
// 옮기지 않는다.
//
//   PrimitiveDataSceneChanges changes(allocator);
//   if (!changes.Build(part, mode, step, materials, assets)) { ... }   // 할당 실패
//   changes.AppendTo(packet.changes);
class PrimitiveDataSceneChanges {
public:
    explicit PrimitiveDataSceneChanges(rocks::Allocator& allocator) noexcept;
    PrimitiveDataSceneChanges(const PrimitiveDataSceneChanges&) = delete;
    PrimitiveDataSceneChanges& operator=(const PrimitiveDataSceneChanges&) = delete;

    bool Build(PrimitiveDataScenePart part, PrimitiveDataSceneMode mode, rocks::uint32 step,
               const PrimitiveDataSceneMaterials& materials,
               const PrimitiveDataSceneAssets& assets) noexcept;

    // 인스턴스, 지형, 볼륨, 안개의 칸을 채운다. 나머지 칸은 건드리지 않는다.
    void AppendTo(rocks::render::SceneChangeList& changes) const noexcept;

private:
    // 번호 0–6의 값이다. 1–3이 색, 6이 미는 높이(Volume은 소광 계수)다.
    static constexpr rocks::uint32 ValueCount = 7;
    static constexpr rocks::uint32 MaxSections = 4;
    static constexpr rocks::uint32 GroupSlots = 4;

    bool AddWall(rocks::render::RenderMeshId plane) noexcept;
    bool BuildObject(rocks::uint32 object, const PrimitiveDataSceneAssets& assets) noexcept;
    bool BuildGroup(rocks::render::RenderInstanceId id) noexcept;
    void BuildTerrain(rocks::render::RenderHandle heightmap) noexcept;
    void BuildVolume() noexcept;
    void FillValues(bool isVolume) noexcept;
    rocks::Span<const float> Values() const noexcept;

    PrimitiveDataScenePart part_ = PrimitiveDataScenePart::Meshes;
    PrimitiveDataSceneMode mode_ = PrimitiveDataSceneMode::Constants;
    rocks::uint32 step_ = 0;
    float values_[ValueCount] = {};
    rocks::render::RenderMaterialId sections_[MaxSections];
    rocks::Array<rocks::render::RenderInstanceAdd> adds_;
    rocks::Array<rocks::render::RenderInstanceTransform> transforms_;
    rocks::Array<rocks::render::RenderCustomPrimitiveDataUpdate> updates_;
    rocks::Array<rocks::render::RenderInstanceGroupUpdate> groups_;
    rocks::uint32 slots_[GroupSlots] = {};
    rocks::render::RenderInstanceMatrix matrices_[GroupSlots];
    rocks::uint8 slotFlags_[GroupSlots] = {};
    rocks::uint32 generations_[GroupSlots] = {};
    float randoms_[GroupSlots] = {};
    rocks::render::RenderSkinBone bones_[SkinnedSceneBones];
    rocks::render::RenderSkinPose pose_;
    bool hasPose_ = false;
    rocks::render::RenderTerrainAdd terrain_;
    rocks::render::RenderTerrainUpdate terrainUpdate_;
    rocks::render::RenderTerrainCustomPrimitiveDataUpdate terrainValues_;
    bool addsTerrain_ = false;
    bool updatesTerrain_ = false;
    bool updatesTerrainValues_ = false;
    rocks::render::RenderHeterogeneousVolumeAdd volume_;
    rocks::render::RenderHeterogeneousVolumeUpdate volumeUpdate_;
    bool addsVolume_ = false;
    bool updatesVolume_ = false;
};

// 값으로 그린 run을 상수로 그린 run과 대조하고, 값이 바뀐 프레임에 그림과 velocity와 그림자가 정말
// 바뀌었는지 본다.
void CheckPrimitiveDataScene(PrimitiveDataScenePart part,
                             const InstanceGroupSceneReadback& constants,
                             const InstanceGroupSceneReadback& values,
                             InstanceGroupSceneCheck check) noexcept;

} // namespace sandbox
