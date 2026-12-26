#pragma once

#include "../../MeshTools/Tests/MeshToolsTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Math/Float16.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Scene/BakeLight.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceData.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>
#include <World/LightBake/LightBakeImportanceVolume.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/Light.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/RectLight.generated.h>
#include <World/Lights/RectLight.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Lights/SpotLight.generated.h>
#include <World/Lights/SpotLight.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <string.h>

// Cornell box 굽기 장면 함수다(Docs/Design/Ignis 14.8.6절 — 시험 지원, 공개 헤더가 아니다).
// 형태·값은 13.3.1절이다: 안쪽 555 cm 상자(앞면 −X 열림), 블록 둘(yaw −18°·17°), 천장 rect 광원
// 130 × 105 cm(−Z). 벽 두께는 10 cm이고, 메시는 단위 정육면체 StaticMesh 하나를 컴포넌트 축척으로
// 늘려 쓴다. 메시 에셋은 MakeCornellBoxMesh가 에디터 패키지 집합에 새 패키지로 만든다(여러 장면이
// 나눈다). 추출 시험의 변형 메시(UV 없음·좌표 번호·LOD 수)는 MakeBakeTestMesh로 만든다.
namespace rocks::ignis_test {

// 장면의 면이다(벽 다섯, 블록 둘, 칸막이). 순서는 만드는 기본 순서다.
enum class CornellPart : uint8 {
    Floor,
    Ceiling,
    Back,
    Left,
    Right,
    ShortBlock,
    TallBlock,
    Divider,
};

inline constexpr usize CornellPartCount = 8;
inline constexpr usize CornellWallCount = 5;
inline constexpr usize CornellBlockCount = 2;

// 안쪽 상자 한 변·벽 두께·블록 크기(cm)와 블록 yaw(도)다(13.3.1절).
inline constexpr double CornellInner = 555.0;
inline constexpr double CornellWall = 10.0;
inline constexpr double CornellBlock = 165.0;
inline constexpr double CornellShortYaw = -18.0;
inline constexpr double CornellTallYaw = 17.0;
// 블록이 상자 가운데에서 비켜 선 거리(cm — 앞 오른쪽 낮은 블록, 뒤 왼쪽 높은 블록)다.
inline constexpr double CornellBlockOffset = 92.5;

// 천장 rect 광원 크기(cm)와 천장 아래 거리(cm)다.
inline constexpr float CornellLightWidth = 130.0f;
inline constexpr float CornellLightHeight = 105.0f;
inline constexpr double CornellLightDrop = 1.0;

// 라이트맵 해상도 override다(벽 128, 블록 64 — 메시 기본값 4는 결과가 거의 상수다).
inline constexpr int32 CornellWallResolution = 128;
inline constexpr int32 CornellBlockResolution = 64;

// directional 광원 pitch(도 — 열린 앞면으로 비스듬히 든다)다.
inline constexpr double CornellSunPitch = -30.0;

// Entity Guid·메시 id의 위 64 bit다(아래 64 bit = guidSeed).
inline constexpr uint64 CornellEntityHigh = 0x49474e53434e0000ull;
inline constexpr uint64 BakeTestMeshHigh = 0x49474e534d455300ull;

// Entity Guid 역할 번호다(면 번호 다음).
inline constexpr uint64 CornellLightRole = 0x20;
inline constexpr uint64 CornellSkyRole = 0x21;
inline constexpr uint64 CornellVolumeRole = 0x22;

inline constexpr StringView CornellMeshPath = "/Game/Ignis/CornellCube";

// 시험 메시의 UV다: None은 코너 UV 속성 없음, CubeFaces는 면마다 [0, 1]²(라이트맵 채널로 쓰면
// 겹친다).
enum class BakeTestUvs : uint8 {
    None,
    CubeFaces,
    // 정육면체 대신 위도·경도 UV를 가진 구다(지름 1 — 축소 LOD 시험).
    Sphere,
};

// MakeBakeTestMesh의 메시 모양이다.
// - variant: id 위 64 bit에 더하는 값이다(같은 seed의 메시 여럿을 가른다). path도 달라야 한다.
// - sourceLods: 원본을 가진 LOD 수, reducedLods: 그 뒤 원본 없는 LOD 수다(둘 다 0이면 LOD가 없다).
// - emptySources: 참이면 모든 LOD의 hasSource가 거짓이다(빌드할 LOD 없음).
struct BakeTestMeshSpec {
    StringView path = CornellMeshPath;
    uint64 variant = 0;
    uint32 sourceLods = 1;
    uint32 reducedLods = 0;
    // 원본 없는 LOD가 남기는 삼각형 비율이다.
    float reducedPercent = 1.0f;
    bool emptySources = false;
    // 참이면 면이 안쪽을 본다(하늘 돔).
    bool inward = false;
    BakeTestUvs uvs = BakeTestUvs::CubeFaces;
    bool generateLightmapUvs = true;
    int32 lightMapCoordinateIndex = 1;
    int32 lightMapResolution = StaticMeshDefaultLightMapResolution;
};

// 텍스처 id의 위 64 bit다(아래 64 bit = guidSeed).
inline constexpr uint64 BakeTestTextureHigh = 0x49474e5354455800ull;

// MakeBakeTestTexture의 텍스처 모양이다.
// - cube: 참이면 TextureCube, 거짓이면 TextureLightProfile(Texture2D 파생 — IES)이다.
// - variant: id 위 64 bit에 더하는 값이다(같은 seed의 텍스처 여럿을 가른다). path도 달라야 한다.
// - size·slices: 한 변(texel)과 slice 수다(cube는 6, IES는 1 — 불일치 시험은 다르게 둔다).
// - texels: slice 순·행 우선 선형 값이다(size² × slices개).
// - cooked: 참이면 원본 없이 platformData mip 0만 cookedFormat으로 둔다(RGBA32Float·RGBA16Float의
//   선형 값, 그 밖의 형식은 texel마다 0 byte 하나 — 지원하지 않는 형식 시험용).
// - compression·adjustBrightness·lodBias·maxTextureSize: 원본 텍스처의 빌드 설정이다(기본
//   HDR_F32 — 빌드 값이 원본과 같다).
// - iesBrightness·iesTextureMultiplier: IES 에셋 밝기다(TextureLightProfile).
// - plainTexture2D: 참이면 cube 대신 TextureLightProfile이 아닌 Texture2D다(형 불일치 시험).
struct BakeTestTextureSpec {
    StringView path;
    uint64 variant = 0;
    bool cube = true;
    uint32 size = 4;
    uint32 slices = 6;
    Span<const LinearColor> texels;
    bool cooked = false;
    graphics::PixelFormat cookedFormat = graphics::PixelFormat::RGBA32Float;
    TextureCompressionSettings compression = TextureCompressionSettings::HDR_F32;
    float adjustBrightness = 1.0f;
    int32 lodBias = 0;
    int32 maxTextureSize = 0;
    float iesBrightness = -1.0f;
    float iesTextureMultiplier = 1.0f;
    bool plainTexture2D = false;
};

struct CornellBoxMaterials {
    AssetId white;
    AssetId red;
    AssetId green;
};

// 장면 변형이다(13.3.1절 "변형"). reverseOrder면 Actor를 거꾸로 만든다(키가 만드는 순서와
// 무관한지 보는 시험).
struct CornellBoxOptions {
    BakeLightType light = BakeLightType::Rect;
    ComponentMobility lightMobility = ComponentMobility::Static;
    ComponentMobility blockMobility = ComponentMobility::Static;
    bool divider = false;
    bool skyLight = false;
    bool importanceVolume = true;
    bool reverseOrder = false;
    Vec3d center{};
    uint64 guidSeed = 0;
};

// 만든 Actor·컴포넌트다(없는 것은 null — 칸막이·하늘·볼륨).
struct CornellBoxScene {
    ObjectHandle actors[CornellPartCount] = {};
    ObjectHandle meshes[CornellPartCount] = {};
    ObjectHandle lightActor;
    ObjectHandle light;
    ObjectHandle skyActor;
    ObjectHandle sky;
    ObjectHandle volumeActor;
    ObjectHandle volume;
};

namespace detail {

// bulk ref 하나를 패키지 저장소로 옮긴다(MemoryBulkSource의 byte를 StageBulk로 둔다).
inline Result<void> StageRef(EditorPackageSet& set, AssetId id, MemoryBulkSource& bulk,
                             BulkDataRef& ref) noexcept {
    auto bytes = bulk.ReadBulk(ref);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<uint8> copy(set.Registry().ObjectAllocator());
    if (auto copied = copy.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    auto staged = set.StageBulk(id, Move(copy));
    if (!staged) {
        return Result<void>::Failure(staged.Error());
    }

    ref = staged.Value();
    return Result<void>::Success();
}

// 모든 모서리를 hard로 표시한다. 그러지 않으면 법선 재계산이 만나는 면들의 평균 법선을 만들어
// 상자의 면이 둥글게 셰이딩된다.
inline bool MarkEdgesHard(MeshSource& mesh) noexcept {
    auto isHard =
        mesh.AddAttribute(MeshElement::Edge, MeshAttributeName::IsHard, MeshValueType::Bool, 1);
    if (!isHard) {
        return false;
    }

    for (uint8& value : mesh.BoolValues(isHard.Value(), 0)) {
        value = 1;
    }

    return true;
}

// 단위 정육면체 원본을 data에 쓰고 bulk를 id 패키지로 옮긴다. inward면 면이 안쪽을 본다.
inline Result<void> StoreCube(EditorPackageSet& set, AssetId id, BakeTestUvs uvs, bool inward,
                              MeshSourceData& data) noexcept {
    Allocator& allocator = set.Registry().ObjectAllocator();
    NamePool* names = set.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshSource cube(allocator);
    // 점을 원점에 대칭하면 감기 방향은 그대로인데 면이 뒤집힌다.
    const float size = inward ? -1.0f : 1.0f;
    const bool sphere = uvs == BakeTestUvs::Sphere;
    const bool built = sphere ? mesh_tools_test::BuildUvSphere(cube, 0.5f, 48, 24)
                       : uvs == BakeTestUvs::None ? mesh_tools_test::BuildCubeShape(cube, size)
                                                  : mesh_tools_test::BuildCube(cube, size);
    if (!built || (!sphere && !MarkEdgesHard(cube))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MemoryBulkSource bulk(allocator);
    if (auto stored = cube.Store(bulk, *names, data); !stored) {
        return stored;
    }

    if (auto topology = StageRef(set, id, bulk, data.topology); !topology) {
        return topology;
    }

    for (MeshAttributeRecord& record : data.attributes) {
        if (auto moved = StageRef(set, id, bulk, record.data); !moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

inline Transform PartTransform(const Vec3d& location, const Vec3d& size,
                               double yaw = 0.0) noexcept {
    return Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), location, size);
}

// 면 part의 변환이다(가운데 center — 13.3.1절 형태, 14.8.6절 벽 범위).
inline Transform CornellPartTransform(CornellPart part, const Vec3d& center) noexcept {
    const double half = CornellInner * 0.5;
    const double wallCenter = half + CornellWall * 0.5;
    // 바닥·천장·옆벽은 X로 −277.5 … +287.5(뒷벽 두께까지)를 덮는다.
    const double depth = CornellInner + CornellWall;
    const double depthCenter = CornellWall * 0.5;
    const double span = CornellInner + CornellWall * 2.0;
    switch (part) {
    case CornellPart::Floor:
        return PartTransform(center + Vec3d(depthCenter, 0.0, -wallCenter),
                             Vec3d(depth, span, CornellWall));
    case CornellPart::Ceiling:
        return PartTransform(center + Vec3d(depthCenter, 0.0, wallCenter),
                             Vec3d(depth, span, CornellWall));
    case CornellPart::Back:
        return PartTransform(center + Vec3d(wallCenter, 0.0, 0.0),
                             Vec3d(CornellWall, CornellInner, CornellInner));
    case CornellPart::Left:
        return PartTransform(center + Vec3d(depthCenter, -wallCenter, 0.0),
                             Vec3d(depth, CornellWall, CornellInner));
    case CornellPart::Right:
        return PartTransform(center + Vec3d(depthCenter, wallCenter, 0.0),
                             Vec3d(depth, CornellWall, CornellInner));
    case CornellPart::ShortBlock:
        return PartTransform(
            center + Vec3d(-CornellBlockOffset, CornellBlockOffset, -half + CornellBlock * 0.5),
            Vec3d(CornellBlock, CornellBlock, CornellBlock), CornellShortYaw);
    case CornellPart::TallBlock:
        return PartTransform(
            center + Vec3d(CornellBlockOffset, -CornellBlockOffset, -half + CornellBlock),
            Vec3d(CornellBlock, CornellBlock, CornellBlock * 2.0), CornellTallYaw);
    case CornellPart::Divider:
        return PartTransform(center, Vec3d(CornellInner, CornellWall, CornellInner));
    }

    return Transform();
}

inline AssetId CornellPartMaterial(CornellPart part,
                                   const CornellBoxMaterials& materials) noexcept {
    switch (part) {
    case CornellPart::Left:
        return materials.red;
    case CornellPart::Right:
        return materials.green;
    default:
        return materials.white;
    }
}

inline bool IsCornellBlock(CornellPart part) noexcept {
    return part == CornellPart::ShortBlock || part == CornellPart::TallBlock;
}

inline Guid CornellEntity(uint64 role, uint64 guidSeed) noexcept {
    return Guid{CornellEntityHigh | role, guidSeed};
}

// 면 part 하나를 StaticMeshActor로 놓는다.
inline Result<void> SpawnPart(World& world, ObjectHandle level, AssetId mesh,
                              const CornellBoxMaterials& materials,
                              const CornellBoxOptions& options, CornellPart part,
                              CornellBoxScene& out) noexcept {
    const usize index = static_cast<usize>(part);
    SpawnParams params = SpawnParams::At(CornellPartTransform(part, options.center), level);
    params.entityGuid = CornellEntity(index, options.guidSeed);
    auto actor = world.SpawnActor<StaticMeshActor>(params);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component =
        world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    Allocator& allocator = world.Objects().ObjectAllocator();
    SoftObjectRef<StaticMesh> meshRef(allocator);
    SoftObjectRef<MaterialBase> materialRef(allocator);
    if (auto assigned = meshRef.TryAssign(mesh, ""); !assigned) {
        return assigned;
    }

    if (auto assigned = materialRef.TryAssign(CornellPartMaterial(part, materials), "");
        !assigned) {
        return assigned;
    }

    const bool block = IsCornellBlock(part);
    auto edited = world.With<StaticMeshComponent>(
        component.Value(), [&](StaticMeshComponent& value) noexcept -> Result<void> {
            value.SetMobility(block ? options.blockMobility : ComponentMobility::Static);
            if (auto set = value.SetStaticMesh(meshRef); !set) {
                return set;
            }

            if (auto set = value.SetMaterial(0, materialRef); !set) {
                return set;
            }

            value.SetOverrideLightMapRes(true);
            return value.SetOverriddenLightMapRes(block ? CornellBlockResolution
                                                        : CornellWallResolution);
        });
    if (!edited) {
        return edited;
    }

    out.actors[index] = actor.Value();
    out.meshes[index] = component.Value();
    return Result<void>::Success();
}

// 광원 Actor의 광원 컴포넌트다.
inline Result<ObjectHandle> LightComponentOf(World& world, ObjectHandle actor) noexcept {
    return world.With<Light>(actor,
                             [](Light& value) noexcept { return value.LightComponentHandle(); });
}

// 광원 root의 world 회전이다. 국소 광원은 −Z를 보고(광원 앞 = 컴포넌트 +X, pitch −90°),
// directional은 열린 앞면으로 비스듬히 든다(pitch CornellSunPitch).
inline Quatd CornellLightRotation(const CornellBoxOptions& options) noexcept {
    const double pitch = options.light == BakeLightType::Directional ? CornellSunPitch : -90.0;
    return Rotator<double>(pitch, 0.0, 0.0).ToQuaternion();
}

// 광원 종류의 Actor를 놓는다. 국소 광원은 천장 바로 아래, directional은 상자 가운데다. 회전은
// 생성 뒤 SpawnLight가 root에 직접 준다 — UE처럼 생성 변환은 root 기본 회전(SpotLight −90°·
// DirectionalLight −46°)에 곱해지므로(UE AActor::PostSpawnInitialize의 RootTransform ×
// SpawnTransform) 생성 변환에 회전을 넣으면 두 번 돈다.
inline Result<ObjectHandle> SpawnLightActor(World& world, ObjectHandle level,
                                            const CornellBoxOptions& options) noexcept {
    const Vec3d below = options.center + Vec3d(0.0, 0.0, CornellInner * 0.5 - CornellLightDrop);
    SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), below, Vec3d::One()), level);
    params.entityGuid = CornellEntity(CornellLightRole, options.guidSeed);
    switch (options.light) {
    case BakeLightType::Rect:
        return world.SpawnActor<RectLight>(params);
    case BakeLightType::Point:
        return world.SpawnActor<PointLight>(params);
    case BakeLightType::Spot:
        return world.SpawnActor<SpotLight>(params);
    case BakeLightType::Directional:
        params.transform = Transform(Quatd::Identity(), options.center, Vec3d::One());
        return world.SpawnActor<DirectionalLight>(params);
    }

    return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
}

inline Result<void> SpawnLight(World& world, ObjectHandle level, const CornellBoxOptions& options,
                               CornellBoxScene& out) noexcept {
    auto actor = SpawnLightActor(world, level, options);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component = LightComponentOf(world, actor.Value());
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    // root라 상대 회전이 world 회전이다.
    if (auto moved = world.With<SceneComponent>(
            component.Value(),
            [&](SceneComponent& value) noexcept -> Result<void> {
                value.SetMobility(options.lightMobility);
                return value.SetRelativeRotation(CornellLightRotation(options));
            });
        !moved) {
        return moved;
    }

    if (options.light == BakeLightType::Rect) {
        auto sized = world.With<RectLightComponent>(
            component.Value(), [](RectLightComponent& value) noexcept -> Result<void> {
                if (auto width = value.SetSourceWidth(CornellLightWidth); !width) {
                    return width;
                }

                return value.SetSourceHeight(CornellLightHeight);
            });
        if (!sized) {
            return sized;
        }
    }

    out.lightActor = actor.Value();
    out.light = component.Value();
    return Result<void>::Success();
}

inline Result<void> SpawnSky(World& world, ObjectHandle level, const CornellBoxOptions& options,
                             CornellBoxScene& out) noexcept {
    SpawnParams params =
        SpawnParams::At(Transform(Quatd::Identity(), options.center, Vec3d::One()), level);
    params.entityGuid = CornellEntity(CornellSkyRole, options.guidSeed);
    auto actor = world.SpawnActor<SkyLight>(params);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component = LightComponentOf(world, actor.Value());
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    if (auto moved = world.With<SceneComponent>(
            component.Value(),
            [](SceneComponent& value) noexcept { value.SetMobility(ComponentMobility::Static); });
        !moved) {
        return moved;
    }

    out.skyActor = actor.Value();
    out.sky = component.Value();
    return Result<void>::Success();
}

// 중요도 볼륨은 메시 경계(벽 바깥 면까지)를 덮는다.
inline Result<void> SpawnVolume(World& world, ObjectHandle level, const CornellBoxOptions& options,
                                CornellBoxScene& out) noexcept {
    const double half = CornellInner * 0.5 + CornellWall;
    const Vec3d middle = options.center + Vec3d(CornellWall * 0.5, 0.0, 0.0);
    SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), middle, Vec3d::One()), level);
    params.entityGuid = CornellEntity(CornellVolumeRole, options.guidSeed);
    auto actor = world.SpawnActor<LightBakeImportanceVolume>(params);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    struct Handles {
        ObjectHandle bounds;
        ObjectHandle volume;
    };

    auto handles = world.With<LightBakeImportanceVolume>(
        actor.Value(), [](LightBakeImportanceVolume& value) noexcept {
            return Handles{value.BoundsHandle(), value.VolumeHandle()};
        });
    if (!handles) {
        return Result<void>::Failure(handles.Error());
    }

    const Vec3d extent(CornellInner * 0.5 + CornellWall * 0.5, half, half);
    if (auto sized = world.With<BoxComponent>(
            handles.Value().bounds,
            [&](BoxComponent& value) noexcept { return value.SetBoxExtent(extent); });
        !sized) {
        return sized;
    }

    out.volumeActor = actor.Value();
    out.volume = handles.Value().volume;
    return Result<void>::Success();
}

} // namespace detail

// spec 모양의 정육면체 StaticMesh 에셋을 집합에 새 패키지(spec.path, id = (BakeTestMeshHigh +
// variant, guidSeed))로 만든다. 저장하지 않는다(dirty — 원본 bulk는 StageBulk로 둔다). 슬롯은
// 머티리얼 없는 하나다(컴포넌트 override가 정한다). 오류: Create·StageBulk·원본 쓰기의 오류.
inline Result<AssetId> MakeBakeTestMesh(EditorPackageSet& set, uint64 guidSeed,
                                        const BakeTestMeshSpec& spec) noexcept {
    using Out = Result<AssetId>;
    Allocator& allocator = set.Registry().ObjectAllocator();
    const AssetId id{Guid{BakeTestMeshHigh + spec.variant, guidSeed}};
    auto path = ParseLogicalPath(allocator, spec.path);
    if (!path) {
        return Out::Failure(path.Error());
    }

    auto package = set.Create(path.Value(), GeneratedType<StaticMesh>::Id(), id);
    if (!package) {
        return Out::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), "");
    if (!representative) {
        return Out::Failure(representative.Error());
    }

    // 원본 LOD를 먼저 꾸린다(bulk 옮기기는 메시를 빌리지 않은 채로 한다).
    Array<StaticMeshSourceLod> lods(allocator);
    const uint32 lodCount = spec.sourceLods + spec.reducedLods;
    for (uint32 index = 0; index < lodCount; ++index) {
        StaticMeshSourceLod lod(allocator);
        lod.build.generateLightmapUVs = spec.generateLightmapUvs;
        lod.hasSource = !spec.emptySources && index < spec.sourceLods;
        if (index >= spec.sourceLods) {
            lod.reduction.percentTriangles = spec.reducedPercent;
        }

        if (lod.hasSource) {
            if (auto stored = detail::StoreCube(set, id, spec.uvs, spec.inward, lod.source);
                !stored) {
                return Out::Failure(stored.Error());
            }
        }

        if (auto pushed = lods.TryPushBack(Move(lod)); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    auto borrowed = registry.ResolveForWrite<StaticMesh>(access, representative.Value());
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto mesh = borrowed.Value().Get();
    if (!mesh) {
        return Out::Failure(mesh.Error());
    }

    StaticMesh& value = *mesh.Value();
    value.lightMapCoordinateIndex = spec.lightMapCoordinateIndex;
    value.lightMapResolution = spec.lightMapResolution;
    if (auto slot = registry.AddElement(access, representative.Value(), value.materialSlots);
        !slot) {
        return Out::Failure(slot.Error());
    }

    for (StaticMeshSourceLod& lod : lods) {
        if (auto pushed = value.sourceLods.TryPushBack(Move(lod)); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return Out::Success(id);
}

namespace detail {

// 텍스처 byte다: RGBA32F 또는 RGBA16F(little-endian) 선형 값, 그 밖의 형식은 texel마다 0 byte 하나.
inline Result<void> TextureBytes(Span<const LinearColor> texels, graphics::PixelFormat format,
                                 Array<uint8>& out) noexcept {
    for (const LinearColor& texel : texels) {
        const float channels[4] = {texel.r, texel.g, texel.b, texel.a};
        for (const float channel : channels) {
            if (format == graphics::PixelFormat::RGBA32Float) {
                uint8 bytes[sizeof(float)];
                memcpy(bytes, &channel, sizeof(float));
                if (auto appended = out.TryAppend(Span<const uint8>(bytes, sizeof(float)));
                    !appended) {
                    return appended;
                }
            } else if (format == graphics::PixelFormat::RGBA16Float) {
                const uint16 bits = Float16::FromFloat(channel).bits;
                const uint8 bytes[2] = {static_cast<uint8>(bits & 0xffu),
                                        static_cast<uint8>(bits >> 8)};
                if (auto appended = out.TryAppend(Span<const uint8>(bytes, 2)); !appended) {
                    return appended;
                }
            }
        }

        if (format != graphics::PixelFormat::RGBA32Float &&
            format != graphics::PixelFormat::RGBA16Float) {
            if (auto pushed = out.TryPushBack(0); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace detail

// 굽기 시험 텍스처 패키지를 path에 id (BakeTestTextureHigh + variant, guidSeed)로 만든다. 저장하지
// 않는다(byte는 StageBulk로 둔다). 원본은 RGBA32F 선형이다. 오류: Create·StageBulk의 오류,
// texels 개수가 size² × slices가 아니면 InvalidArgument.
inline Result<AssetId> MakeBakeTestTexture(EditorPackageSet& set, uint64 guidSeed,
                                           const BakeTestTextureSpec& spec) noexcept {
    using Out = Result<AssetId>;
    if (spec.texels.Size() != static_cast<usize>(spec.size) * spec.size * spec.slices) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = set.Registry().ObjectAllocator();
    const AssetId id{Guid{BakeTestTextureHigh + spec.variant, guidSeed}};
    auto path = ParseLogicalPath(allocator, spec.path);
    if (!path) {
        return Out::Failure(path.Error());
    }

    const TypeId type = spec.plainTexture2D ? GeneratedType<Texture2D>::Id()
                        : spec.cube         ? GeneratedType<TextureCube>::Id()
                                            : GeneratedType<TextureLightProfile>::Id();
    auto package = set.Create(path.Value(), type, id);
    if (!package) {
        return Out::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), "");
    if (!representative) {
        return Out::Failure(representative.Error());
    }

    const graphics::PixelFormat format =
        spec.cooked ? spec.cookedFormat : graphics::PixelFormat::RGBA32Float;
    Array<uint8> bytes(allocator);
    if (auto written = detail::TextureBytes(spec.texels, format, bytes); !written) {
        return Out::Failure(written.Error());
    }

    const uint64 byteSize = bytes.Size();
    auto staged = set.StageBulk(id, Move(bytes));
    if (!staged) {
        return Out::Failure(staged.Error());
    }

    auto borrowed = registry.ResolveForWrite<Texture>(access, representative.Value());
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto texture = borrowed.Value().Get();
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    Texture& value = *texture.Value();
    if (!spec.cube && !spec.plainTexture2D) {
        auto profile =
            registry.ResolveForWrite<TextureLightProfile>(access, representative.Value());
        if (!profile) {
            return Out::Failure(profile.Error());
        }

        auto profileValue = profile.Value().Get();
        if (!profileValue) {
            return Out::Failure(profileValue.Error());
        }

        profileValue.Value()->brightness = spec.iesBrightness;
        profileValue.Value()->textureMultiplier = spec.iesTextureMultiplier;
    }

    if (!spec.cooked) {
        value.compressionSettings = spec.compression;
        value.adjustBrightness = spec.adjustBrightness;
        value.lodBias = spec.lodBias;
        value.maxTextureSize = spec.maxTextureSize;
        value.source.format = TextureSourceFormat::RGBA32F;
        value.source.sizeX = spec.size;
        value.source.sizeY = spec.size;
        value.source.numSlices = spec.slices;
        value.source.numMips = 1;
        value.source.bulk = staged.Value();
        return Out::Success(id);
    }

    TexturePlatformData& data = value.platformData;
    data.dimension = spec.cube ? TextureDimension::TextureCube : TextureDimension::Texture2D;
    data.pixelFormat = static_cast<uint8>(graphics::PixelFormatNumber(format));
    data.srgb = false;
    data.sizeX = spec.size;
    data.sizeY = spec.size;
    data.sizeZ = 1;
    data.numMips = 1;
    data.numSlices = spec.slices;
    TextureMipData mip;
    mip.sizeX = spec.size;
    mip.sizeY = spec.size;
    mip.sizeZ = 1;
    mip.byteSize = byteSize;
    mip.bulk = staged.Value();
    if (auto pushed = data.mips.TryPushBack(mip); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(id);
}

// Cornell box 육면체 메시다(/Game/Ignis/CornellCube — 단위 정육면체, UV 0 면 매핑, 라이트맵 UV
// 생성 켬·좌표 번호 1, LOD 하나).
inline Result<AssetId> MakeCornellBoxMesh(EditorPackageSet& set, uint64 guidSeed) noexcept {
    return MakeBakeTestMesh(set, guidSeed, BakeTestMeshSpec{});
}

// level에 Cornell box를 짓는다(14.8.6절). 면 Actor의 Entity Guid는 (역할, guidSeed)에서 정해지므로
// 같은 seed면 만드는 순서(reverseOrder)가 달라도 굽기 키가 같다. 오류: Spawn·setter의 오류(만든
// 것은 남는다 — 시험이 World째 버린다).
inline Result<CornellBoxScene> BuildCornellBox(World& world, ObjectHandle level, AssetId mesh,
                                               const CornellBoxMaterials& materials,
                                               const CornellBoxOptions& options) noexcept {
    using Out = Result<CornellBoxScene>;
    CornellBoxScene scene;
    const usize partCount = options.divider ? CornellPartCount : CornellPartCount - 1;
    for (usize step = 0; step < partCount; ++step) {
        const usize index = options.reverseOrder ? partCount - 1 - step : step;
        if (auto spawned = detail::SpawnPart(world, level, mesh, materials, options,
                                             static_cast<CornellPart>(index), scene);
            !spawned) {
            return Out::Failure(spawned.Error());
        }
    }

    if (auto light = detail::SpawnLight(world, level, options, scene); !light) {
        return Out::Failure(light.Error());
    }

    if (options.skyLight) {
        if (auto sky = detail::SpawnSky(world, level, options, scene); !sky) {
            return Out::Failure(sky.Error());
        }
    }

    if (options.importanceVolume) {
        if (auto volume = detail::SpawnVolume(world, level, options, scene); !volume) {
            return Out::Failure(volume.Error());
        }
    }

    return Out::Success(scene);
}

} // namespace rocks::ignis_test
