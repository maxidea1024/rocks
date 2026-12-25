#include "MaterialSceneMeshParticles.h"

#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <RenderBase/BuiltinResources.h>

using namespace rocks;

namespace sandbox {

namespace {

using namespace particle_scene;
using render::RenderMeshParticleAttribute;
using render::RenderMeshParticleFacing;
using render::RenderMeshParticleLodMode;
using render::RenderMeshParticleOffsetSpace;
using render::RenderMeshParticleSection;
using render::RenderMeshParticleSettings;
using render::RenderParticleBatch;

enum class MeshSceneObject : uint8 {
    MeshWorld,
    MeshLocal,
    Wall,
    Count
};

constexpr uint32 MeshSceneObjectCount = static_cast<uint32>(MeshSceneObject::Count);

// 한 프레임의 자세다. 위치와 속도는 world, 회전은 시뮬레이션 공간이다.
struct MeshPose {
    Vec3d position{};
    Quatd rotation;
    Vec3d scale = Vec3d(0.2, 0.2, 0.2);
    Vec3d velocity{};
    double cameraOffset = 0.0;
};

struct MeshCase {
    MeshPose pose;
    MeshPose previous;
    RenderMeshParticleSettings settings;
    Vec4 color{};
    // M_ParticleValues의 dynamic parameter 0·1이다.
    Vec4 select{};
    Vec4 subUvSelect{};
    float subImage = 0.0f;
    float age = 0.0f;
    float random = 0.0f;
    int32 meshIndex = 0;
};

// 값 배열의 성분 번호다.
constexpr uint32 PositionComponent = 0;
constexpr uint32 VelocityComponent = 3;
constexpr uint32 RotationComponent = 6;
constexpr uint32 ScaleComponent = 10;
constexpr uint32 ColorComponent = 13;
constexpr uint32 SubImageComponent = 17;
constexpr uint32 CameraOffsetComponent = 18;
constexpr uint32 AgeComponent = 19;
constexpr uint32 RandomComponent = 20;
constexpr uint32 SelectComponent = 21;
constexpr uint32 SubUvSelectComponent = 25;
constexpr uint32 PreviousPositionComponent = 29;
constexpr uint32 PreviousRotationComponent = 32;
constexpr uint32 PreviousScaleComponent = 36;
constexpr uint32 MeshFloatCount = 39;

// M_ParticleValues의 Tint를 덮어쓰는 단위다.
enum class MeshTint : uint8 {
    None,
    // 묶음 전체, 섹션마다, LOD마다다.
    Batch,
    Sections,
    Lods
};

// 묶음을 그리는 값이다.
struct MeshLook {
    render::RenderMaterialId material;
    MeshTint tint = MeshTint::None;
    uint32 tintParameter = 0;
    Vec4 tints[2] = {};
    // meshIndex가 같은 입자만 그린다.
    bool splitByIndex = false;
    int32 meshIndex = 0;
    bool castShadow = false;
    bool velocity = true;
    render::RenderParticleSortMode sort = render::RenderParticleSortMode::None;
};

// 두 LOD가 바뀌는 화면 크기다.
constexpr float LodScreenSize = 0.15f;

Vec3d Multiply(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

void WriteParticle(const MeshCase& test, const Mat4d& worldToSimulation,
                   float (&out)[MeshFloatCount]) noexcept {
    const auto write3 = [&out](uint32 component, const Vec3d& value) noexcept {
        out[component] = static_cast<float>(value.x);
        out[component + 1] = static_cast<float>(value.y);
        out[component + 2] = static_cast<float>(value.z);
    };
    const auto write4 = [&out](uint32 component, const Vec4& value) noexcept {
        out[component] = value.x;
        out[component + 1] = value.y;
        out[component + 2] = value.z;
        out[component + 3] = value.w;
    };
    const auto writeRotation = [&write4](uint32 component, const Quatd& value) noexcept {
        const Quat narrow(value);
        write4(component, Vec4(narrow.x, narrow.y, narrow.z, narrow.w));
    };
    write3(PositionComponent, worldToSimulation.TransformPoint(test.pose.position));
    write3(VelocityComponent, worldToSimulation.TransformVector(test.pose.velocity));
    writeRotation(RotationComponent, test.pose.rotation);
    write3(ScaleComponent, test.pose.scale);
    write4(ColorComponent, test.color);
    out[SubImageComponent] = test.subImage;
    out[CameraOffsetComponent] = static_cast<float>(test.pose.cameraOffset);
    out[AgeComponent] = test.age;
    out[RandomComponent] = test.random;
    write4(SelectComponent, test.select);
    write4(SubUvSelectComponent, test.subUvSelect);
    write3(PreviousPositionComponent, worldToSimulation.TransformPoint(test.previous.position));
    writeRotation(PreviousRotationComponent, test.previous.rotation);
    write3(PreviousScaleComponent, test.previous.scale);
}

void BindMesh(render::RenderMeshParticleAttributes& attributes) noexcept {
    attributes.Bind(RenderMeshParticleAttribute::Position, PositionComponent);
    attributes.Bind(RenderMeshParticleAttribute::Velocity, VelocityComponent);
    attributes.Bind(RenderMeshParticleAttribute::Rotation, RotationComponent);
    attributes.Bind(RenderMeshParticleAttribute::Scale, ScaleComponent);
    attributes.Bind(RenderMeshParticleAttribute::Color, ColorComponent);
    attributes.Bind(RenderMeshParticleAttribute::SubImage, SubImageComponent);
    attributes.Bind(RenderMeshParticleAttribute::CameraOffset, CameraOffsetComponent);
    attributes.Bind(RenderMeshParticleAttribute::NormalizedAge, AgeComponent);
    attributes.Bind(RenderMeshParticleAttribute::MaterialRandom, RandomComponent);
    attributes.Bind(RenderMeshParticleAttribute::DynamicParameter0, SelectComponent);
    attributes.Bind(RenderMeshParticleAttribute::DynamicParameter1, SubUvSelectComponent);
    attributes.Bind(RenderMeshParticleAttribute::PreviousPosition, PreviousPositionComponent);
    attributes.Bind(RenderMeshParticleAttribute::PreviousVelocity, VelocityComponent);
    attributes.Bind(RenderMeshParticleAttribute::PreviousRotation, PreviousRotationComponent);
    attributes.Bind(RenderMeshParticleAttribute::PreviousScale, PreviousScaleComponent);
}

// 덮어쓰기 하나를 더하고 섹션에 잇는다.
bool AddTint(ParticleSceneFrame& frame, const MeshLook& look, const Vec4& value,
             RenderMeshParticleSection& section) noexcept {
    section.firstOverride = static_cast<uint32>(frame.overrides.Size());
    section.overrideCount = 1;
    render::RenderParticleMaterialOverride tint;
    tint.parameter = look.tintParameter;
    tint.value = value;
    return frame.overrides.TryPushBack(tint).IsOk();
}

// 묶음의 LOD와 섹션을 채운다. 섹션마다 값이 다르면 둘로 나눈 cube를 그린다.
bool FillLods(ParticleSceneFrame& frame, const MeshLook& look, MeshSceneBatch& out) noexcept {
    const bool lods = look.tint == MeshTint::Lods;
    const bool split = look.tint == MeshTint::Sections;
    const uint32 lodCount = lods ? 2u : 1u;
    const uint32 sectionCount = split ? 2u : 1u;
    bool ok = true;
    for (uint32 lod = 0; lod < lodCount; ++lod) {
        for (uint32 index = 0; index < sectionCount; ++index) {
            RenderMeshParticleSection& section = out.sections[lod][index];
            section.section = index;
            section.material = look.material;
            section.castShadow = look.castShadow;
            if (look.tint != MeshTint::None) {
                ok = ok && AddTint(frame, look, look.tints[lods ? lod : index], section);
            }
        }

        out.lods[lod].mesh = split ? ParticleSceneSplitMesh : ParticleSceneCubeMesh;
        out.lods[lod].screenSize = lod == 0 ? 1.0f : LodScreenSize;
        out.lods[lod].sections =
            Span<const RenderMeshParticleSection>(out.sections[lod], sectionCount);
    }

    out.mesh.lods = Span<const render::RenderMeshParticleLod>(out.lods, lodCount);
    out.mesh.lodMode =
        lods ? RenderMeshParticleLodMode::PerParticle : RenderMeshParticleLodMode::Fixed;
    return ok;
}

// 묶음을 더한다. 설정은 첫 사례의 것이다. 끝에 빈 칸 하나를 둬 간격이 입자 수와 다르게 한다.
bool AppendMeshes(ParticleSceneFrame& frame, Span<const MeshCase> cases,
                  const MeshLook& look) noexcept {
    MeshSceneBatch* const data = frame.AddMesh();
    const uint32 count = static_cast<uint32>(cases.Size());
    const uint32 stride = count + 1;
    const bool localSpace = cases[0].settings.localSpace;
    const MeshSceneObject object =
        localSpace ? MeshSceneObject::MeshLocal : MeshSceneObject::MeshWorld;
    RenderParticleBatch batch;
    batch.object = render::RenderInstanceId{SlotHandle{static_cast<uint32>(object), 1}};
    batch.shape = render::RenderParticleShape::Mesh;
    batch.castShadow = look.castShadow;
    batch.velocity = look.velocity;
    batch.deltaSeconds = DeltaSeconds;
    batch.sort.mode = look.sort;
    batch.count = count;
    batch.firstValue = static_cast<uint32>(frame.values.Size());
    batch.floatStride = stride;
    batch.firstInt = static_cast<uint32>(frame.intValues.Size());
    batch.intStride = stride;
    if (data == nullptr ||
        !frame.values.TryResize(batch.firstValue + static_cast<usize>(stride) * MeshFloatCount) ||
        !frame.intValues.TryResize(batch.firstInt + stride)) {
        return false;
    }

    const Mat4d worldToSimulation =
        localSpace ? LocalTransform().TryInverse().Value() : Mat4d::Translation(WorldOrigin * -1.0);
    for (uint32 index = 0; index < stride; ++index) {
        float values[MeshFloatCount];
        const MeshCase& test = cases[index < count ? index : 0];
        WriteParticle(test, worldToSimulation, values);
        for (uint32 component = 0; component < MeshFloatCount; ++component) {
            frame.values[batch.firstValue + static_cast<usize>(component) * stride + index] =
                index < count ? values[component] : 1.0e6f;
        }

        frame.intValues[batch.firstInt + index] = test.meshIndex;
    }

    render::RenderMeshParticleBatch& mesh = data->mesh;
    BindMesh(mesh.attributes);
    mesh.settings = cases[0].settings;
    mesh.settings.worldOrigin = WorldOrigin;
    mesh.settings.dynamicParameterMask = 0x00FF;
    if (look.splitByIndex) {
        mesh.meshIndexAttribute = 0;
        mesh.meshIndex = look.meshIndex;
    }

    batch.mesh = &mesh;
    return FillLods(frame, look, *data) && frame.batches.TryPushBack(batch).IsOk();
}

// ---- 기준 모양(UE NiagaraMeshParticleUtils.ush) ----

struct MeshAxes {
    Vec3d x;
    Vec3d y;
    Vec3d z;
};

// facing이 정하는 world 기저다(카메라는 원점, 앞 +X·위 +Z).
MeshAxes FacingAxes(const MeshCase& test, const MeshPose& pose) noexcept {
    Vec3d facing(-1.0, 0.0, 0.0);
    if (test.settings.facing == RenderMeshParticleFacing::Velocity) {
        facing = SafeNormal(pose.velocity);
    } else if (test.settings.facing == RenderMeshParticleFacing::CameraPosition) {
        facing = SafeNormal(pose.position * -1.0);
    }

    MeshAxes axes;
    if (test.settings.lockAxis) {
        axes.z = SafeNormal(ToDouble(test.settings.lockedAxis));
        axes.y = SafeNormal(Cross(axes.z, facing));
        axes.x = Cross(axes.y, axes.z);
        return axes;
    }

    axes.x = facing;
    axes.y = SafeNormal(Cross(Vec3d(0.0, 0.0, 1.0), facing));
    axes.z = Cross(axes.x, axes.y);
    return axes;
}

// 배율을 곱한 메시 공간 벡터를 world로 돌린다.
Vec3d TurnToWorld(const MeshCase& test, const MeshPose& pose, const Vec3d& value) noexcept {
    const Vec3d turned =
        pose.rotation.RotateVector(Quatd(test.settings.meshRotation).RotateVector(value));
    if (test.settings.facing != RenderMeshParticleFacing::Default) {
        const MeshAxes axes = FacingAxes(test, pose);
        return axes.x * turned.x + axes.y * turned.y + axes.z * turned.z;
    }

    return test.settings.localSpace ? LocalTransform().TransformVector(turned) : turned;
}

Vec3d MeshToWorld(const MeshCase& test, const MeshPose& pose, const Vec3d& point) noexcept {
    const Vec3d offset = ToDouble(test.settings.meshOffset);
    const Vec3d worldOffset = test.settings.meshOffsetSpace == RenderMeshParticleOffsetSpace::Mesh
                                  ? TurnToWorld(test, pose, Multiply(offset, pose.scale))
                                  : offset;
    const Vec3d scale = Multiply(pose.scale, ToDouble(test.settings.meshScale));
    return pose.position + SafeNormal(pose.position * -1.0) * pose.cameraOffset + worldOffset +
           TurnToWorld(test, pose, Multiply(point, scale));
}

render::BuiltinMeshData CubeData() noexcept {
    return render::GetBuiltinMeshData(render::BuiltinMesh::Cube);
}

Vec3d CubePosition(uint32 vertex) noexcept {
    const float* const position = CubeData().vertices[vertex].position;
    return ToDouble(Vec3(position[0], position[1], position[2]));
}

// cube 여섯 면의 world 사각형이다. 합친 모양이 윤곽이다.
struct CubeQuads {
    static constexpr uint32 Faces = 6;

    WorldQuad quads[Faces];

    Span<const WorldQuad> View() const noexcept {
        return Span<const WorldQuad>(quads);
    }
};

CubeQuads QuadsOf(const MeshCase& test) noexcept {
    CubeQuads result;
    for (uint32 vertex = 0; vertex < CubeQuads::Faces * 4; ++vertex) {
        result.quads[vertex / 4].corners[vertex % 4] =
            MeshToWorld(test, test.pose, CubePosition(vertex));
    }

    return result;
}

// 화소를 지나는 시선이 처음 만나는 cube 표면이다.
struct CubeHit {
    bool hit = false;
    double distance = 0.0;
    uint32 firstIndex = 0;
    // 메시 공간 위치와 UV다.
    Vec3d point{};
    Vec2d uv{};
};

CubeHit HitCube(const MeshCase& test, const Vec2d& pixel) noexcept {
    const double half = ParticleSceneSize.x * 0.5;
    const Vec3d ray(1.0, (pixel.x - half) / half, (ParticleSceneSize.y * 0.5 - pixel.y) / half);
    const render::BuiltinMeshData data = CubeData();
    CubeHit result;
    for (uint32 index = 0; index + 2 < data.indices.Size(); index += 3) {
        const uint32 vertices[3] = {data.indices[index], data.indices[index + 1],
                                    data.indices[index + 2]};
        Vec3d corners[3];
        for (uint32 corner = 0; corner < 3; ++corner) {
            corners[corner] = MeshToWorld(test, test.pose, CubePosition(vertices[corner]));
        }

        const Vec3d first = corners[1] - corners[0];
        const Vec3d second = corners[2] - corners[0];
        const Vec3d p = Cross(ray, second);
        const double determinant = Dot(first, p);
        if (math::Abs(determinant) < 1.0e-12) {
            continue;
        }

        const Vec3d fromCorner = corners[0] * -1.0;
        const double b = Dot(fromCorner, p) / determinant;
        const Vec3d q = Cross(fromCorner, first);
        const double c = Dot(ray, q) / determinant;
        const double distance = Dot(second, q) / determinant;
        constexpr double Slack = 1.0e-9;
        if (b < -Slack || c < -Slack || b + c > 1.0 + Slack || distance <= 0.0 ||
            (result.hit && distance >= result.distance)) {
            continue;
        }

        const double weights[3] = {1.0 - b - c, b, c};
        result = CubeHit{true, distance, index, Vec3d(), Vec2d()};
        for (uint32 corner = 0; corner < 3; ++corner) {
            const render::BuiltinVertex& vertex = data.vertices[vertices[corner]];
            result.point = result.point + CubePosition(vertices[corner]) * weights[corner];
            result.uv.x += static_cast<double>(vertex.texCoord[0]) * weights[corner];
            result.uv.y += static_cast<double>(vertex.texCoord[1]) * weights[corner];
        }
    }

    return result;
}

// ---- 0줄: 윤곽 ----

constexpr uint32 ApproximateColumn = 0;
constexpr uint32 SilentColumn = 1;
constexpr uint32 AccurateColumn = 5;

Quatd RotationAbout(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(SafeNormal(axis), degrees * math::Pi<double> / 180.0);
}

MeshCase ShapeCase(uint32 column) noexcept {
    MeshCase result;
    MeshPose& pose = result.pose;
    RenderMeshParticleSettings& settings = result.settings;
    pose.position = CellCenter(column, 0);
    result.color = Vec4(0.9f - 0.1f * static_cast<float>(column), 0.5f,
                        0.2f + 0.1f * static_cast<float>(column % 4), 1.0f);
    switch (column) {
    case ApproximateColumn:
        pose.rotation = RotationAbout(Vec3d(0.3, 1.0, -0.4), 40.0);
        pose.scale = Vec3d(0.1, 0.2, 0.15);
        pose.velocity = Vec3d(0.0, 100.0, 100.0);
        settings.meshScale = Vec3(1.0f, 1.2f, 0.8f);
        settings.meshRotation = Quat(RotationAbout(Vec3d(1.0, 0.5, 0.0), 25.0));
        break;
    case SilentColumn:
        settings.facing = RenderMeshParticleFacing::Velocity;
        pose.velocity = Vec3d(-60.0, 100.0, 40.0);
        pose.scale = Vec3d(0.3, 0.1, 0.1);
        break;
    case 2:
        settings.facing = RenderMeshParticleFacing::CameraPosition;
        pose.scale = Vec3d(0.05, 0.3, 0.15);
        break;
    case 3:
        settings.facing = RenderMeshParticleFacing::CameraPlane;
        pose.rotation = RotationAbout(Vec3d(1.0, 0.0, 0.0), 30.0);
        pose.scale = Vec3d(0.1, 0.35, 0.1);
        break;
    case 4:
        settings.facing = RenderMeshParticleFacing::CameraPosition;
        settings.lockAxis = true;
        settings.lockedAxis = Vec3(0.0f, 0.4f, 1.0f);
        pose.scale = Vec3d(0.05, 0.15, 0.35);
        break;
    case AccurateColumn:
        pose.rotation = RotationAbout(Vec3d(0.0, 0.0, 1.0), 20.0);
        pose.scale = Vec3d(0.2, 0.15, 0.2);
        settings.meshOffset = Vec3(0.0f, 30.0f, 20.0f);
        settings.accurateMotion = true;
        break;
    case 6:
        settings.localSpace = true;
        pose.rotation = RotationAbout(Vec3d(0.0, 1.0, 0.2), 35.0);
        pose.scale = Vec3d(0.2, 0.25, 0.1);
        break;
    default:
        settings.meshOffset = Vec3(0.0f, -6.0f, 5.0f);
        settings.meshOffsetSpace = RenderMeshParticleOffsetSpace::World;
        pose.cameraOffset = 40.0;
        pose.scale = Vec3d(0.1, 0.2, 0.2);
        break;
    }

    result.previous = pose;
    if (column == AccurateColumn) {
        result.previous.position = pose.position + Vec3d(0.0, -4.0, 3.0);
        result.previous.rotation = RotationAbout(Vec3d(0.0, 0.0, 1.0), 5.0);
        result.previous.scale = Vec3d(0.2, 0.2, 0.12);
    }

    return result;
}

// ---- 1줄: 값, 섹션, LOD, 메시 번호 ----

constexpr float SubImage = 5.25f;
constexpr Vec2 SubImageSize(4.0f, 2.0f);
constexpr uint32 ValueColumnCount = 2;
constexpr uint32 SectionColumn = 2;
constexpr uint32 LodColumn = 4;
constexpr uint32 IndexColumn = 6;
constexpr Vec4 SectionColors[2] = {Vec4(0.8f, 0.3f, 0.1f, 0.0f), Vec4(0.1f, 0.4f, 0.8f, 0.0f)};
constexpr Vec4 LodColors[2] = {Vec4(0.6f, 0.7f, 0.1f, 0.0f), Vec4(0.2f, 0.7f, 0.6f, 0.0f)};
constexpr Vec4 IndexColors[2] = {Vec4(0.7f, 0.2f, 0.6f, 0.0f), Vec4(0.3f, 0.6f, 0.2f, 0.0f)};

// 카메라를 보는 얇은 cube다. 메시 +X 면이 보인다.
MeshCase PanelCase(uint32 column, uint32 row) noexcept {
    MeshCase result;
    result.pose.position = CellCenter(column, row);
    result.pose.scale = Vec3d(0.05, 0.4, 0.3);
    result.settings.facing = RenderMeshParticleFacing::CameraPosition;
    result.settings.subImageSize = SubImageSize;
    result.settings.subImageBlend = true;
    result.subImage = SubImage;
    result.previous = result.pose;
    return result;
}

MeshCase ValueCase(uint32 column) noexcept {
    MeshCase result = PanelCase(column, 1);
    result.pose.velocity = Vec3d(300.0, 0.0, 400.0);
    result.age = 0.25f;
    result.random = 0.6f;
    result.select = Vec4(column == 0 ? 1.0f : 0.0f, 0.0f, column == 1 ? 1.0f : 0.0f, 0.0f);
    result.subUvSelect = Vec4(0.0f, 0.0f, 0.0f, 0.75f);
    return result;
}

// 나이·난수·속력, 그리고 반지름(mesh는 1 cm)·SubUV 섞기·dynamic parameter 1의 alpha다.
constexpr Vec3d ValueColors[ValueColumnCount] = {Vec3d(0.25, 0.6, 0.5), Vec3d(0.01, 0.25, 0.75)};

// 앞 입자는 +X 면(섹션 0), 뒤 입자는 −Y 면(섹션 1)이 카메라를 본다.
MeshCase SectionCase(uint32 index) noexcept {
    MeshCase result = PanelCase(SectionColumn + index, 1);
    if (index == 1) {
        result.pose.rotation = RotationAbout(Vec3d(0.0, 0.0, 1.0), 90.0);
        result.pose.scale = Vec3d(0.4, 0.05, 0.3);
    }

    return result;
}

// 앞 입자의 화면 크기는 LodScreenSize 위, 뒤 입자는 아래다.
MeshCase LodCase(uint32 index) noexcept {
    MeshCase result = PanelCase(LodColumn + index, 1);
    result.pose.scale = index == 0 ? Vec3d(0.05, 0.4, 0.3) : Vec3d(0.05, 0.2, 0.2);
    return result;
}

MeshCase IndexCase(uint32 index) noexcept {
    MeshCase result = PanelCase(IndexColumn + index, 1);
    result.meshIndex = static_cast<int32>(index);
    return result;
}

// ---- 2줄: 정렬, UV ----

constexpr uint32 SortColumn = 3;
// 3줄 마스크 입자의 위쪽 끝이 닿지 않는 열이다.
constexpr uint32 MeshUvColumn = 4;
constexpr uint32 SubUvColumn = 5;
constexpr double SortOpacity = 0.5;
constexpr double NearDepthScale = 0.9;
// 가까운 입자, 먼 입자 순서다.
constexpr Vec3d SortColors[2] = {Vec3d(0.8, 0.2, 0.1), Vec3d(0.1, 0.3, 0.9)};

MeshCase SortCase(uint32 index) noexcept {
    MeshCase result = PanelCase(SortColumn, 2);
    result.pose.position = result.pose.position * (index == 0 ? NearDepthScale : 1.0);
    result.color = Vec4(ToFloat(SortColors[index]), static_cast<float>(SortOpacity));
    return result;
}

MeshCase UvCase(uint32 column) noexcept {
    MeshCase result = PanelCase(column, 2);
    result.select = Vec4(0.0f, 0.0f, 0.0f, column == MeshUvColumn ? 1.0f : 0.0f);
    result.subUvSelect = Vec4(column == SubUvColumn ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    return result;
}

Vec3d UvColor(uint32 column, const Vec2d& uv) noexcept {
    if (column == MeshUvColumn) {
        return Vec3d(uv.x, uv.y, 0.0);
    }

    // 5번 프레임은 둘째 줄 둘째 칸, 6번은 셋째 칸이다.
    return Vec3d((1.0 + uv.x) / 4.0, (1.0 + uv.y) / 2.0, (2.0 + uv.x) / 4.0);
}

// ---- 판정 ----

// 칸 하나를 cube 윤곽과 대조한다. colorOf는 화소의 표면(CubeHit)이 내는 색이다.
template <typename ColorOf>
bool MatchesCube(const Array<uint8>& image, const MeshCase& test, uint32 column, uint32 row,
                 const ColorOf& colorOf) noexcept {
    const CubeQuads quads = QuadsOf(test);
    const QuadMeasure measured =
        MeasureQuads(image, column, row, 1, quads.View(),
                     [&](const Vec2d& pixel) noexcept { return colorOf(HitCube(test, pixel)); });
    return measured.covered > 25 && measured.wrong == 0;
}

void CheckShapeRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    bool matches = true;
    for (uint32 column = 0; column < Columns; ++column) {
        const MeshCase test = ShapeCase(column);
        const Vec3d color = Rgb(test.color);
        const bool cell = MatchesCube(image, test, column, 0,
                                      [&color](const CubeHit&) noexcept { return color; });
        matches = matches && cell;
    }

    check(matches, "scene PX mesh outlines match every facing, rotation, scale and offset");
}

void CheckValueRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    bool values = true;
    for (uint32 column = 0; column < ValueColumnCount; ++column) {
        const Vec3d color = ValueColors[column];
        const bool cell = MatchesCube(image, ValueCase(column), column, 1,
                                      [&color](const CubeHit&) noexcept { return color; });
        values = values && cell;
    }

    check(values, "scene PX materials read the mesh particle values");

    const uint32 sectionIndices = static_cast<uint32>(CubeData().indices.Size()) / 2;
    bool sections = true;
    bool lods = true;
    bool indices = true;
    for (uint32 index = 0; index < 2; ++index) {
        const bool section =
            MatchesCube(image, SectionCase(index), SectionColumn + index, 1,
                        [sectionIndices](const CubeHit& hit) noexcept {
                            return Rgb(SectionColors[hit.firstIndex < sectionIndices ? 0 : 1]);
                        });
        const bool lod =
            MatchesCube(image, LodCase(index), LodColumn + index, 1,
                        [index](const CubeHit&) noexcept { return Rgb(LodColors[index]); });
        const bool mesh =
            MatchesCube(image, IndexCase(index), IndexColumn + index, 1,
                        [index](const CubeHit&) noexcept { return Rgb(IndexColors[index]); });
        sections = sections && section;
        lods = lods && lod;
        indices = indices && mesh;
    }

    // 두 사례가 서로 다른 섹션을 보여야 시험이 된다.
    const Vec2d first = PixelOf(CellCenter(SectionColumn, 1));
    const Vec2d second = PixelOf(CellCenter(SectionColumn + 1, 1));
    sections = sections && HitCube(SectionCase(0), first).firstIndex < sectionIndices &&
               HitCube(SectionCase(1), second).firstIndex >= sectionIndices;
    check(sections, "scene PX every mesh section draws with its own material values");
    check(lods, "scene PX particles pick the mesh LOD of their screen size");
    check(indices, "scene PX batches draw only the particles of their mesh");
}

void CheckOrderRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    const Vec3d expected =
        Blend(Blend(Vec3d(0.0, 0.0, 0.0), SortColors[1], SortOpacity), SortColors[0], SortOpacity);
    const Vec3d got = ColorAt(image, CellMiddle(SortColumn, 2));
    printf("    mesh sort: (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)\n", got.x, got.y, got.z,
           expected.x, expected.y, expected.z);
    check(ColorError(got, expected) <= ColorTolerance,
          "scene PX translucent mesh particles blend from far to near");

    bool matches = true;
    for (const uint32 column : {MeshUvColumn, SubUvColumn}) {
        const bool cell =
            MatchesCube(image, UvCase(column), column, 2,
                        [column](const CubeHit& hit) noexcept { return UvColor(column, hit.uv); });
        matches = matches && cell;
    }

    check(matches, "scene PX mesh UVs and SubUV frames reach the material");
}

// 칸 가운데 화소에 보이는 표면 점의 이동이다.
void CheckMeshVelocity(const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    const MeshCase moving = ShapeCase(ApproximateColumn);
    const CubeHit movingHit = HitCube(moving, PixelOf(CellCenter(ApproximateColumn, 0)));
    const Vec3d movingPoint = MeshToWorld(moving, moving.pose, movingHit.point);
    const Vec3d step = moving.pose.velocity * static_cast<double>(DeltaSeconds);
    check(movingHit.hit && VelocityError(velocity, ApproximateColumn, 0, movingPoint,
                                         movingPoint - step) <= VelocityTolerance,
          "scene PX mesh particle velocity moves back by its speed");

    const MeshCase accurate = ShapeCase(AccurateColumn);
    const CubeHit accurateHit = HitCube(accurate, PixelOf(CellCenter(AccurateColumn, 0)));
    const Vec3d current = MeshToWorld(accurate, accurate.pose, accurateHit.point);
    const Vec3d previous = MeshToWorld(accurate, accurate.previous, accurateHit.point);
    check(accurateHit.hit &&
              VelocityError(velocity, AccurateColumn, 0, current, previous) <= VelocityTolerance,
          "scene PX accurate mesh particle velocity uses the previous transform");
    check(!VelocityWritten(velocity, SilentColumn, 0),
          "scene PX a batch without motion vectors writes no velocity");
}

void CheckMeshScene(const Array<uint8> (&colors)[ParticleSceneFrames], const Array<uint8>& velocity,
                    ParticleSceneCheck check) noexcept {
    if (!CheckImageSizes(colors, velocity, check)) {
        return;
    }

    CheckShapeRow(colors[1], check);
    CheckValueRow(colors[1], check);
    CheckOrderRow(colors[1], check);
    CheckMaskedParticle(colors, check);
    CheckMeshVelocity(velocity, check);
}

// ---- 장면 ----

render::RenderInstanceDesc MeshSceneObjectDesc(uint32 index) noexcept {
    render::RenderInstanceDesc desc;
    switch (static_cast<MeshSceneObject>(index)) {
    case MeshSceneObject::MeshWorld:
        desc = ParticleObject(Vec3d(PlaneDistance, 0.0, 0.0), 400.0);
        break;
    case MeshSceneObject::MeshLocal:
        desc = ParticleObject(Vec3d(0.0, 0.0, 0.0), 200.0);
        desc.localToWorld = LocalTransform();
        break;
    default:
        desc = WallObject();
        break;
    }

    desc.actorWorldPosition = desc.localToWorld.GetTranslation();
    return desc;
}

bool BuildMeshFrame(uint32 step, const ParticleSceneMaterials& materials,
                    ParticleSceneFrame& frame) noexcept {
    MeshLook plain;
    plain.material = materials.values;
    plain.tintParameter = materials.tintParameter;
    bool ok = true;
    for (uint32 column = 0; column < Columns; ++column) {
        const MeshCase test = ShapeCase(column);
        MeshLook look = plain;
        look.velocity = column != SilentColumn;
        ok = ok && AppendMeshes(frame, Span<const MeshCase>(&test, 1), look);
    }

    const MeshCase values[] = {ValueCase(0), ValueCase(1)};
    ok = ok && AppendMeshes(frame, values, plain);

    MeshLook tinted = plain;
    const auto useTints = [&tinted](MeshTint tint, const Vec4(&tints)[2]) noexcept {
        tinted.tint = tint;
        tinted.tints[0] = tints[0];
        tinted.tints[1] = tints[1];
    };
    const MeshCase sections[] = {SectionCase(0), SectionCase(1)};
    useTints(MeshTint::Sections, SectionColors);
    ok = ok && AppendMeshes(frame, sections, tinted);
    const MeshCase lods[] = {LodCase(0), LodCase(1)};
    useTints(MeshTint::Lods, LodColors);
    ok = ok && AppendMeshes(frame, lods, tinted);

    // 같은 입자를 묶음 둘에 넘기고 메시 번호로 나눈다.
    const MeshCase indexed[] = {IndexCase(0), IndexCase(1)};
    for (uint32 index = 0; index < 2; ++index) {
        MeshLook look = plain;
        look.tint = MeshTint::Batch;
        look.tints[0] = IndexColors[index];
        look.splitByIndex = true;
        look.meshIndex = static_cast<int32>(index);
        ok = ok && AppendMeshes(frame, indexed, look);
    }

    MeshLook translucent = plain;
    translucent.material = materials.translucent;
    translucent.sort = render::RenderParticleSortMode::ViewDistance;
    const MeshCase sorted[] = {SortCase(0), SortCase(1)};
    const MeshCase uvs[] = {UvCase(MeshUvColumn), UvCase(SubUvColumn)};
    ok = ok && AppendMeshes(frame, sorted, translucent) && AppendMeshes(frame, uvs, plain);

    // +X 면이 카메라를 보고 U가 world +Y로 자라게 Y축으로 뒤집는다.
    MeshCase masked;
    masked.pose.position = MaskedPosition;
    masked.pose.rotation = RotationAbout(Vec3d(0.0, 1.0, 0.0), 180.0);
    masked.pose.scale = Vec3d(0.01, MaskedWidth / 100.0, MaskedHeight / 100.0);
    masked.previous = masked.pose;
    masked.color = MaskedColor;
    MeshLook maskedLook = plain;
    maskedLook.material = materials.masked;
    maskedLook.castShadow = step != 0;
    return ok && AppendMeshes(frame, Span<const MeshCase>(&masked, 1), maskedLook);
}

} // namespace

ParticleSceneCase MeshSceneCase() noexcept {
    ParticleSceneCase result;
    result.name = "PX (mesh particles)";
    result.id = render::RenderSceneId{69, 1, 0};
    result.objectCount = MeshSceneObjectCount;
    result.object = &MeshSceneObjectDesc;
    result.wall = static_cast<uint32>(MeshSceneObject::Wall);
    result.build = &BuildMeshFrame;
    result.check = &CheckMeshScene;
    return result;
}

} // namespace sandbox
