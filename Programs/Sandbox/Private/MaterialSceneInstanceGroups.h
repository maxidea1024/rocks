#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/VoxelConeTracing.h>

// 장면 IG(인스턴스 묶음 — Docs/Design/Renderer 55.8절 RSI2c)다. 같은 cube 216개를 낱개 메시로 그린
// 그림과 묶음 셋으로 그린 그림을 프레임마다 대조한다: 화면, 깊이, velocity, 그림자 atlas. 묶음마다
// 머티리얼이 다르다(조명, 마스크, 정점 변위). 다섯에 하나는 뒤집힌 배율이다. 벽이 그림자를 받는다.
// 옆에서 보는 직교 view가 같은 장면을 함께 그린다. spot 그림자 하나를 두 view가 나눠 쓴다.
//
// 프레임: (1) 추가, (2) 변경 없음, (3) 몇 개 이동, (4) 몇 개 지우고 묶음 하나의 컴포넌트를 이동,
// (5) 지운 것을 다시 추가하고 카메라 이동.
//
// voxel run 둘은 원근 view에 VoxelConeTracing을 켜고 같은 장면을 그린다. 화면과 함께 페이지마다의
// voxel(불투명도, albedo)을 대조한다. 가운데 묶음은 동적 층에 든다.
//
// LOD run 둘은 원근 view만 그린다. 낱개 메시는 정적 메시의 식(SelectStaticMeshLod)으로 고른 LOD의
// 메시를 쓰고, 묶음은 LOD 목록을 받아 렌더러가 인스턴스마다 고른다(55.6절). LOD마다 cube의 면 수가
// 다르고, 셋째 LOD는 섹션이 둘이다.
//
// 값 run은 머티리얼이 읽는 인스턴스 값(custom data, random, fade)을 화소에서 읽어 CPU 식과
// 대조한다.
namespace sandbox {

inline constexpr rocks::IntVec2 InstanceGroupSceneSize(256, 192);
inline constexpr rocks::uint32 InstanceGroupSceneFrames = 5;
inline constexpr rocks::uint32 InstanceGroupSceneGroups = 3;
inline constexpr rocks::uint32 InstanceGroupSceneViewCount = 2;
inline constexpr rocks::uint32 InstanceGroupSceneLightCount = 2;
inline constexpr rocks::uint32 InstanceGroupSceneLods = 3;
inline constexpr rocks::render::RenderSceneId InstanceGroupSceneId{73, 1, 0};

// 장면을 그리는 방법이다.
enum class InstanceGroupSceneMode : rocks::uint8 {
    // 낱개 메시다(기준 그림).
    Meshes,
    // 묶음 셋이다.
    Groups,
    // 묶음 셋이고, 둘째 프레임에 화면 밖의 큰 묶음을 더해 GPU Scene 버퍼를 늘린다.
    GrowingGroups,
    // 묶음 셋을 그림자 캐시 없이 그린다.
    UncachedGroups,
    // 최소·최대 그리기 거리가 있는 낱개 메시다(기준 그림).
    LimitedMeshes,
    // 같은 거리가 있는 묶음 셋이다. 인스턴스마다 자른다.
    LimitedGroups,
    // VoxelConeTracing을 켠 낱개 메시다(기준 그림).
    VoxelMeshes,
    // VoxelConeTracing을 켠 묶음 셋이다.
    VoxelGroups,
    // 인스턴스마다 CPU가 고른 LOD의 메시를 쓰는 낱개 메시다(기준 그림).
    LodMeshes,
    // LOD 목록을 받은 묶음 셋이다.
    LodGroups,
    // 인스턴스 값을 색으로 내는 묶음 하나와 낱개 메시 하나다. 프레임 하나만 그린다.
    Values,
    Count
};

inline constexpr rocks::uint32 InstanceGroupSceneModeCount =
    static_cast<rocks::uint32>(InstanceGroupSceneMode::Count);

// 장면이 쓰는 머티리얼이다.
struct InstanceGroupSceneMaterials {
    // 묶음마다 하나다.
    rocks::render::RenderMaterialId groups[InstanceGroupSceneGroups];
    rocks::render::RenderMaterialId values;
};

// 장면이 쓰는 메시다.
struct InstanceGroupSceneMeshes {
    // LOD마다 하나다. 첫째가 온전한 cube이고 LOD run이 아니면 그것만 쓴다. 셋째만 섹션이 둘이다.
    rocks::render::RenderMeshId cubes[InstanceGroupSceneLods];
    rocks::render::RenderMeshId plane;
};

// 렌더러 설정이다. 버퍼를 늘리는 run만 처음 행 수가 작고, 캐시 없는 run만 그림자 캐시를 끈다.
struct InstanceGroupSceneLimits {
    rocks::uint32 capacity = 0;
    rocks::uint32 growthRows = 0;
    bool cachesShadows = true;
};

InstanceGroupSceneLimits InstanceGroupSceneLimitsOf(InstanceGroupSceneMode mode) noexcept;

rocks::uint32 InstanceGroupSceneFramesOf(InstanceGroupSceneMode mode) noexcept;

// VoxelConeTracing을 켜는 run인가다. 장치가 받지 못하면 건너뛴다.
bool IsInstanceGroupSceneVoxelMode(InstanceGroupSceneMode mode) noexcept;

// LOD run인가다. 원근 view만 그린다: 낱개 메시 하나는 LOD 하나라 두 view에 다른 LOD를 줄 수 없다.
bool IsInstanceGroupSceneLodMode(InstanceGroupSceneMode mode) noexcept;

// voxel run의 설정이다. 모든 페이지를 한 프레임에 만들고 태양은 voxel 전용 그림자 맵을 쓴다.
rocks::render::VoxelConeTracingSettings InstanceGroupSceneVoxelSettings() noexcept;

// 앞에서 보는 원근 view(step 4에서 움직인다)와 옆에서 보는 직교 view다.
void MakeInstanceGroupSceneViews(
    rocks::render::RenderPath path, rocks::uint32 step,
    rocks::render::ViewDesc (&views)[InstanceGroupSceneViewCount]) noexcept;

// 태양과, 두 view가 그림자를 나눠 쓰는 spot이다.
void MakeInstanceGroupSceneLights(
    rocks::render::RenderLightAdd (&lights)[InstanceGroupSceneLightCount]) noexcept;

// 한 프레임의 변경이다. 배열을 갖고 있으므로 렌더러가 packet을 적용할 때까지 살아 있어야 한다.
//
//   InstanceGroupSceneChanges changes(allocator);
//   if (!changes.Build(mode, step, materials, meshes)) { ... }   // 할당 실패
//   changes.AppendTo(packet.changes);
class InstanceGroupSceneChanges {
public:
    explicit InstanceGroupSceneChanges(rocks::Allocator& allocator) noexcept;

    bool Build(InstanceGroupSceneMode mode, rocks::uint32 step,
               const InstanceGroupSceneMaterials& materials,
               const InstanceGroupSceneMeshes& meshes) noexcept;

    // 인스턴스 배열 넷과 LOD 목록만 채운다. 나머지 칸은 건드리지 않는다.
    void AppendTo(rocks::render::SceneChangeList& changes) const noexcept;

private:
    // 묶음 갱신 하나의 배열이다.
    struct GroupArrays {
        explicit GroupArrays(rocks::Allocator& allocator) noexcept;

        bool Place(rocks::uint32 slot, const rocks::render::RenderInstanceMatrix& local, bool isNew,
                   float random) noexcept;
        void AppendTo(rocks::render::RenderInstanceGroupUpdate& update) const noexcept;

        rocks::Array<rocks::uint32> slots;
        rocks::Array<rocks::render::RenderInstanceMatrix> transforms;
        rocks::Array<rocks::uint8> flags;
        rocks::Array<rocks::uint32> generations;
        rocks::Array<rocks::uint32> randomSlots;
        rocks::Array<float> randoms;
        rocks::Array<rocks::uint32> emptied;
    };

    bool BuildMeshes(InstanceGroupSceneMode mode, rocks::uint32 step,
                     const InstanceGroupSceneMeshes& meshes) noexcept;
    bool BuildGroups(InstanceGroupSceneMode mode, rocks::uint32 step,
                     const InstanceGroupSceneMeshes& meshes) noexcept;
    // LOD의 섹션 머티리얼이다. LOD run이 아니면 lod는 0이다.
    rocks::Span<const rocks::render::RenderMaterialId>
    MaterialsOf(rocks::uint32 group, rocks::uint32 lod) const noexcept;
    bool BuildFiller(rocks::render::RenderMeshId cube) noexcept;
    bool BuildValues(const InstanceGroupSceneMaterials& materials,
                     rocks::render::RenderMeshId cube) noexcept;
    bool PushUpdate(rocks::render::RenderInstanceId id,
                    const rocks::render::RenderInstanceGroupValues& values,
                    const GroupArrays& arrays) noexcept;

    rocks::Allocator& allocator_;

    // 묶음 셋과, 버퍼를 늘리는 묶음이다.
    GroupArrays groups_[InstanceGroupSceneGroups + 1];
    rocks::Array<rocks::render::RenderInstanceId> removes_;
    rocks::Array<rocks::render::RenderInstanceAdd> adds_;
    rocks::Array<rocks::render::RenderInstanceTransform> transforms_;
    rocks::Array<rocks::render::RenderInstanceGroupUpdate> updates_;
    // 묶음과 LOD마다의 섹션 머티리얼이다.
    rocks::render::RenderMaterialId lodMaterials_[InstanceGroupSceneGroups][InstanceGroupSceneLods]
                                                 [2];
    rocks::render::RenderInstanceLod lods_[InstanceGroupSceneGroups][InstanceGroupSceneLods];
    rocks::render::RenderInstanceLods lodLists_[InstanceGroupSceneGroups];
    rocks::uint32 lodListCount_ = 0;
};

// voxel run의 한 프레임이 만든 brick이다. brick 번호는 run마다 다를 수 있어 페이지 순서로 모은다.
struct InstanceGroupSceneVoxels {
    explicit InstanceGroupSceneVoxels(rocks::Allocator& allocator) noexcept
        : pages(allocator), opacity(allocator), albedo(allocator) {
    }

    // brick이 있는 페이지 × 층의 번호(페이지 테이블 칸 × 2 + 동적 층인가)다. 오름차순이다.
    rocks::Array<rocks::uint32> pages;
    // 위 항목마다 brick의 voxel 4096개다: 불투명도 한 byte와 albedo RGBA8이다.
    rocks::Array<rocks::uint8> opacity;
    rocks::Array<rocks::uint8> albedo;
    // 이 프레임에 다시 만든 페이지 수다.
    rocks::uint32 updates = 0;
};

// 읽은 페이지 테이블과 atlas(RGBA8 — 불투명도는 r)에서 brick을 모은다. 실패: 크기가 설정과 다르거나
// 할당하지 못함.
bool CollectInstanceGroupSceneVoxels(const rocks::render::VoxelConeTracingSettings& settings,
                                     rocks::Span<const rocks::uint32> pageTable,
                                     rocks::Span<const rocks::uint8> opacityAtlas,
                                     rocks::Span<const rocks::uint8> albedoAtlas,
                                     InstanceGroupSceneVoxels& out) noexcept;

// 한 run에서 읽은 값이다.
struct InstanceGroupSceneReadback {
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept
            : display(allocator), side(allocator), depth(allocator), velocity(allocator),
              atlas(allocator), sceneColor(allocator), voxels(allocator) {
        }

        // RGBA8 sRGB다.
        rocks::Array<rocks::uint8> display;
        // 직교 view의 화면이다(같은 형식). 원근 view만 그리는 run이면 비어 있다.
        rocks::Array<rocks::uint8> side;
        rocks::Array<float> depth;
        // 화소마다 half 둘이다. 첫 프레임은 이전 프레임이 없어 비어 있다.
        rocks::Array<rocks::uint8> velocity;
        // D16이고 한 변이 atlasSize다.
        rocks::Array<rocks::uint8> atlas;
        rocks::uint32 atlasSize = 0;
        // RGBA16Float다. 값 run과 광선 run만 읽는다.
        rocks::Array<rocks::uint8> sceneColor;
        // 광선 run의 인스턴스와, 빌드하고 갱신한 BLAS의 수다(RaySceneStats).
        rocks::uint32 rayInstances = 0;
        rocks::uint32 rayBuilt = 0;
        rocks::uint32 rayUpdated = 0;
        // voxel run만 채운다.
        InstanceGroupSceneVoxels voxels;
        // 이 프레임을 그린 뒤 GPU Scene 버퍼의 행 수와, 자리를 기다리는 물체 수다.
        rocks::uint32 capacity = 0;
        rocks::uint32 waiting = 0;
        // 캐시를 새로 그린 그림자 view와, 담긴 것을 그대로 쓴 그림자 view의 수다.
        rocks::uint32 shadowRefreshes = 0;
        rocks::uint32 shadowReuses = 0;
        // 원근 view와 그림자 view가 Polyte로 그린 물체 수다. 그림자는 view마다 센다.
        rocks::uint32 polyteInstances = 0;
        rocks::uint32 polyteCasters = 0;
    };

    explicit InstanceGroupSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool present = false;
    rocks::Array<Frame> frames;
};

using InstanceGroupSceneCheck = void (*)(bool, const char*) noexcept;

// 두 run이 얼마나 같아야 하는지다.
enum class InstanceGroupSceneMatch : rocks::uint8 {
    // 변환을 float로 다시 곱한 만큼의 화소 경계 차이를 허용한다.
    Edges,
    // 모든 값이 bit까지 같다. 같은 묶음을 다른 버퍼에서 읽는 run이다.
    Bits,
    // 깊이와 velocity는 같고 그림자 깊이는 래스터 자리의 반올림만큼 다르다. 캐시에 그려 옮긴 깊이와
    // atlas에 바로 그린 깊이는 viewport 자리가 다르다(CountShadowDepthMismatches).
    ShadowRaster
};

// 묶음 run을 기준 run과 match만큼 대조한다.
void CheckInstanceGroupScenePair(const char* name, const InstanceGroupSceneReadback& expected,
                                 const InstanceGroupSceneReadback& actual,
                                 InstanceGroupSceneMatch match,
                                 InstanceGroupSceneCheck check) noexcept;

// 거리 제한이 실제로 인스턴스를 뺐고 남겼는지, 버퍼가 실제로 늘었는지, 그림자 캐시가 묶음을
// 담았는지 본다. runs는 mode 순서다.
void CheckInstanceGroupSceneRuns(rocks::Span<const InstanceGroupSceneReadback> runs,
                                 InstanceGroupSceneCheck check) noexcept;

// LOD run이 LOD를 모두 쓰는지, 카메라가 움직인 프레임에만 LOD가 바뀌는지, 문턱에 붙은 인스턴스가
// 없는지, 거친 LOD가 화면에 드러나는지 본다. runs는 mode 순서다.
void CheckInstanceGroupSceneLods(rocks::Span<const InstanceGroupSceneReadback> runs,
                                 InstanceGroupSceneCheck check) noexcept;

// 묶음의 voxel이 낱개 메시의 voxel과 같은지, 바뀌지 않은 프레임에 다시 만든 페이지가 없는지 본다.
void CheckInstanceGroupSceneVoxels(const InstanceGroupSceneReadback& meshes,
                                   const InstanceGroupSceneReadback& groups,
                                   InstanceGroupSceneCheck check) noexcept;

// 값 run을 CPU 식과 대조한다.
void CheckInstanceGroupSceneValues(const InstanceGroupSceneReadback& read,
                                   InstanceGroupSceneCheck check) noexcept;

} // namespace sandbox
