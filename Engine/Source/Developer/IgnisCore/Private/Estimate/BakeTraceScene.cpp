#include <IgnisCore/Estimate/BakeTraceScene.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Scene/BakeSurfaceSample.h>

namespace rocks::ignis {

namespace BakeTraceScene_cpp {

constexpr usize Corners = 3;
constexpr uint32 BoxCorners = 8;

bool IsTranslucent(BakeBlendMode mode) noexcept {
    return mode != BakeBlendMode::Opaque && mode != BakeBlendMode::Masked;
}

// 장면을 감싸는 상자다.
struct Bounds {
    void Add(const Vec3d& point) noexcept {
        low = isEmpty ? point
                      : Vec3d(math::Min(low.x, point.x), math::Min(low.y, point.y),
                              math::Min(low.z, point.z));
        high = isEmpty ? point
                       : Vec3d(math::Max(high.x, point.x), math::Max(high.y, point.y),
                               math::Max(high.z, point.z));
        isEmpty = false;
    }

    Vec3d low;
    Vec3d high;
    bool isEmpty = true;
};

// 무게중심 좌표가 이보다 작으면 그 꼭짓점의 맞은편 변 위다. 변을 정확히 지난 교차는 0이거나
// 나눗셈 반올림(몇 ulp)만큼 벗어난다.
constexpr float EdgeWeight = 1.0e-6f;

// 후보가 놓인 자리를 정하는 꼭짓점이다: 안쪽이면 셋, 변이면 둘, 꼭짓점이면 하나다.
struct CrossedCorners {
    bool Has(const Vec3& position) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (positions[index] == position) {
                return true;
            }
        }

        return false;
    }

    Vec3 positions[Corners];
    uint32 count = 0;
};

CrossedCorners CrossedCornersOf(const BakeMesh& mesh, const BakeRayCandidate& at) noexcept {
    const float weights[Corners] = {1.0f - at.weightB - at.weightC, at.weightB, at.weightC};
    const usize first = static_cast<usize>(at.triangle) * Corners;
    CrossedCorners out;
    for (usize corner = 0; corner < Corners; ++corner) {
        if (weights[corner] > EdgeWeight) {
            out.positions[out.count] = mesh.positions[mesh.indices[first + corner]];
            ++out.count;
        }
    }

    return out;
}

} // namespace BakeTraceScene_cpp

Result<BakeTraceScene> BakeTraceScene::TryMake(const BakeScene& scene,
                                               Allocator& allocator) noexcept {
    BakeTraceScene out(scene, allocator);
    if (auto built = out.BuildComponents(); !built) {
        return Result<BakeTraceScene>::Failure(built.Error());
    }

    if (auto built = out.BuildSurfaces(); !built) {
        return Result<BakeTraceScene>::Failure(built.Error());
    }

    out.maxDistance_ = scene.settings.maxRayDistance > 0.0f ? scene.settings.maxRayDistance
                                                            : out.MeasureDiagonal();
    return Result<BakeTraceScene>::Success(static_cast<BakeTraceScene&&>(out));
}

Result<void> BakeTraceScene::BuildComponents() noexcept {
    const Array<BakeInstance>& instances = scene_->instances;
    if (!components_.TryResize(instances.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 인스턴스는 (key, subIndex, lod) 순서라 같은 컴포넌트가 이어진다.
    for (usize index = 1; index < instances.Size(); ++index) {
        const bool isSame = instances[index].key == instances[index - 1].key &&
                            instances[index].subIndex == instances[index - 1].subIndex;
        components_[index] = components_[index - 1] + (isSame ? 0u : 1u);
    }

    return Result<void>::Success();
}

Result<void> BakeTraceScene::BuildSurfaces() noexcept {
    if (!surfaces_.TryResize(scene_->instanceMaterials.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < surfaces_.Size(); ++index) {
        surfaces_[index].material = &scene_->materialSurfaces[scene_->instanceMaterials[index]];
    }

    for (const BakeInstanceSurface& surface : scene_->instanceSurfaces) {
        const uint32 first = scene_->instances[surface.instance].firstMaterial;
        surfaces_[first + surface.section].instance = &surface;
    }

    return Result<void>::Success();
}

float BakeTraceScene::MeasureDiagonal() const noexcept {
    using namespace BakeTraceScene_cpp;
    Bounds scene;
    for (const BakeInstance& instance : scene_->instances) {
        Bounds mesh;
        for (const Vec3& position : scene_->meshes[instance.mesh].positions) {
            mesh.Add(Vec3d(position));
        }

        for (uint32 corner = 0; corner < BoxCorners && !mesh.isEmpty; ++corner) {
            const Vec3 local(static_cast<float>((corner & 1u) != 0 ? mesh.high.x : mesh.low.x),
                             static_cast<float>((corner & 2u) != 0 ? mesh.high.y : mesh.low.y),
                             static_cast<float>((corner & 4u) != 0 ? mesh.high.z : mesh.low.z));
            scene.Add(Vec3d(TransformBakePoint(instance.localToWorld, local)));
        }
    }

    const Vec3d size = scene.high - scene.low;
    return static_cast<float>(math::Sqrt(Dot(size, size)));
}

BakeTraceScene::Surface BakeTraceScene::SurfaceOf(uint32 instance, uint32 triangle) const noexcept {
    const BakeInstance& owner = scene_->instances[instance];
    const Array<BakeMeshSection>& sections = scene_->meshes[owner.mesh].sections;
    // section은 몇 개뿐이라 차례로 본다.
    for (usize index = 0; index < sections.Size(); ++index) {
        const uint32 first =
            sections[index].firstIndex / static_cast<uint32>(BakeTraceScene_cpp::Corners);
        if (triangle >= first && triangle - first < sections[index].triangleCount) {
            return surfaces_[owner.firstMaterial + index];
        }
    }

    return Surface{};
}

Vec3d BakeTraceScene::FrontOf(uint32 instance, uint32 triangle) const noexcept {
    const BakeInstance& owner = scene_->instances[instance];
    const BakeMesh& mesh = scene_->meshes[owner.mesh];
    const usize first = static_cast<usize>(triangle) * BakeTraceScene_cpp::Corners;
    const Vec3 a = TransformBakePoint(owner.localToWorld, mesh.positions[mesh.indices[first]]);
    const Vec3 b = TransformBakePoint(owner.localToWorld, mesh.positions[mesh.indices[first + 1]]);
    const Vec3 c = TransformBakePoint(owner.localToWorld, mesh.positions[mesh.indices[first + 2]]);
    return BakeTriangleFront(a, b, c,
                             HasBakeInstanceFlag(owner, BakeInstanceFlags::NegativeDeterminant));
}

bool BakeTraceScene::IsSameCrossing(const BakeRayCandidate& a,
                                    const BakeRayCandidate& b) const noexcept {
    using namespace BakeTraceScene_cpp;
    if (a.instance != b.instance || a.triangle == b.triangle) {
        return a.instance == b.instance;
    }

    const BakeMesh& mesh = scene_->meshes[scene_->instances[a.instance].mesh];
    const CrossedCorners left = CrossedCornersOf(mesh, a);
    const CrossedCorners right = CrossedCornersOf(mesh, b);
    if (left.count != right.count || left.count == Corners) {
        return false;
    }

    for (uint32 index = 0; index < left.count; ++index) {
        if (!right.Has(left.positions[index])) {
            return false;
        }
    }

    return true;
}

BakeRayAction BakeTraceScene::Classify(const BakeRay& ray, const BakeRayCandidate& candidate,
                                       BakeRayKind kind) const noexcept {
    using namespace BakeTraceScene_cpp;
    const BakeInstance& instance = scene_->instances[candidate.instance];
    if (!HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow)) {
        return BakeRayAction::Pass;
    }

    // LOD를 따로 굽는 컴포넌트는 자기 LOD끼리, 다른 컴포넌트에는 LOD 0으로 보인다.
    const uint32 visibleLod = components_[candidate.instance] == ray.component ? ray.lod : 0;
    if (instance.lod != visibleLod) {
        return BakeRayAction::Pass;
    }

    const Surface surface = SurfaceOf(candidate.instance, candidate.triangle);
    if (surface.material == nullptr) {
        return BakeRayAction::Pass;
    }

    const bool isDirect = kind == BakeRayKind::DirectShadow;
    if (isDirect) {
        if (HasBakeInstanceFlag(instance, BakeInstanceFlags::ShadowIndirectOnly)) {
            return BakeRayAction::Pass;
        }

        // 한면 표면은 앞면이 빛을 볼 때만 가린다. 광선이 표본점에서 빛으로 가므로 뒷면으로 들어온
        // 광선이 막히고 앞면으로 들어온 광선이 지나간다.
        const bool isTwoSided =
            surface.material->twoSided ||
            HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadowAsTwoSided);
        if (!isTwoSided &&
            Dot(FrontOf(candidate.instance, candidate.triangle), Vec3d(ray.direction)) < 0.0) {
            return BakeRayAction::Pass;
        }
    }

    const bool isTranslucent = IsTranslucent(surface.material->blendMode);
    if (isTranslucent && !(isDirect && surface.material->castShadowAsMasked)) {
        return BakeRayAction::Transmit;
    }

    if (surface.material->blendMode == BakeBlendMode::Opaque) {
        return BakeRayAction::Block;
    }

    const float opacity = SampleChannel(surface, &BakeSurfaceChannels::opacity, candidate).x;
    return opacity < surface.material->opacityClip ? BakeRayAction::Pass : BakeRayAction::Block;
}

Vec3 BakeTraceScene::SampleChannel(const Surface& surface,
                                   BakeSurfaceImage BakeSurfaceChannels::* channel,
                                   const BakeRayCandidate& at) const noexcept {
    const BakeMesh& mesh = scene_->meshes[scene_->instances[at.instance].mesh];
    const usize first = static_cast<usize>(at.triangle) * BakeTraceScene_cpp::Corners;
    const uint32 vertices[] = {mesh.indices[first], mesh.indices[first + 1],
                               mesh.indices[first + 2]};
    if (surface.instance != nullptr && surface.instance->sampling == BakeSurfaceSampling::Vertex) {
        return SampleBakeSurfaceVertices(surface.instance->channels.*channel, vertices, at.weightB,
                                         at.weightC);
    }

    const bool isGrid = surface.instance != nullptr;
    const Array<Vec2>& uvs = isGrid ? mesh.lightmapUvs : mesh.uv0;
    const Vec2 uv = uvs[vertices[0]] * (1.0f - at.weightB - at.weightC) +
                    uvs[vertices[1]] * at.weightB + uvs[vertices[2]] * at.weightC;
    return isGrid ? SampleBakeSurfaceClamp(surface.instance->channels.*channel, uv)
                  : SampleBakeSurfaceWrap(surface.material->channels.*channel, uv);
}

Vec3 BakeTraceScene::SampleEmission(const Surface& surface,
                                    const BakeRayCandidate& at) const noexcept {
    const BakeInstance& instance = scene_->instances[at.instance];
    if (!HasBakeInstanceFlag(instance, BakeInstanceFlags::UseEmissiveForStaticLighting)) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    return SampleChannel(surface, &BakeSurfaceChannels::emissive, at) * instance.emissiveBoost;
}

Vec3 BakeTraceScene::LayerTransmittance(const BakeRayCandidate& candidate) const noexcept {
    return SampleChannel(SurfaceOf(candidate.instance, candidate.triangle),
                         &BakeSurfaceChannels::transmission, candidate);
}

Vec3 BakeTraceScene::LayerEmission(const BakeRayCandidate& candidate) const noexcept {
    return SampleEmission(SurfaceOf(candidate.instance, candidate.triangle), candidate);
}

Vec3 BakeTraceScene::MapNormal(const Surface& surface, const BakeRayCandidate& at,
                               const Vec3& normal) const noexcept {
    const Vec3 mapped = SampleChannel(surface, &BakeSurfaceChannels::normal, at);
    const BakeInstance& instance = scene_->instances[at.instance];
    const BakeMesh& mesh = scene_->meshes[instance.mesh];
    const usize first = static_cast<usize>(at.triangle) * BakeTraceScene_cpp::Corners;
    const Vec4 a = mesh.tangents[mesh.indices[first]];
    const Vec4 b = mesh.tangents[mesh.indices[first + 1]];
    const Vec4 c = mesh.tangents[mesh.indices[first + 2]];
    const Vec3 local = BlendBakeTriangle(Vec3(a.x, a.y, a.z), Vec3(b.x, b.y, b.z),
                                         Vec3(c.x, c.y, c.z), at.weightB, at.weightC);
    const BakeTransform& transform = instance.localToWorld;
    const Vec3 world =
        transform.axisX * local.x + transform.axisY * local.y + transform.axisZ * local.z;
    const Vec3 zero(0.0f, 0.0f, 0.0f);
    const Vec3 tangent = (world - normal * Dot(world, normal)).NormalizedOr(zero);
    // 쌍법선 부호는 UE처럼 보간하고, 음수 행렬식 변환은 부호를 뒤집는다.
    const float blended =
        a.w * (1.0f - at.weightB - at.weightC) + b.w * at.weightB + c.w * at.weightC;
    const bool isMirrored = HasBakeInstanceFlag(instance, BakeInstanceFlags::NegativeDeterminant);
    const Vec3 bitangent = Cross(normal, tangent) * (isMirrored ? -blended : blended);
    return (tangent * mapped.x + bitangent * mapped.y + normal * mapped.z).NormalizedOr(normal);
}

BakeSurfacePoint BakeTraceScene::EvaluateHit(const BakeRayHit& hit,
                                             const Vec3& direction) const noexcept {
    const BakeRayCandidate at{hit.distance, hit.instance, hit.triangle, hit.weightB, hit.weightC};
    const Surface surface = SurfaceOf(hit.instance, hit.triangle);
    const Vec3d front = FrontOf(hit.instance, hit.triangle);
    const bool isBack = Dot(front, Vec3d(direction)) >= 0.0;
    BakeSurfacePoint out;
    if (isBack && !surface.material->twoSided) {
        out.isInvalidBackface = true;
        return out;
    }

    const BakeInstance& instance = scene_->instances[hit.instance];
    const BakeMesh& mesh = scene_->meshes[instance.mesh];
    const usize first = static_cast<usize>(hit.triangle) * BakeTraceScene_cpp::Corners;
    const BakeTransform& transform = instance.localToWorld;
    out.position =
        BlendBakeTriangle(TransformBakePoint(transform, mesh.positions[mesh.indices[first]]),
                          TransformBakePoint(transform, mesh.positions[mesh.indices[first + 1]]),
                          TransformBakePoint(transform, mesh.positions[mesh.indices[first + 2]]),
                          hit.weightB, hit.weightC);
    const Vec3 geometric(front.NormalizedOr(-Vec3d(direction)));
    const Vec3 smooth =
        BakeShadingNormal(mesh, instance, hit.triangle, hit.weightB, hit.weightC, geometric);
    const Vec3 shading = MapNormal(surface, at, smooth);
    out.geometricNormal = isBack ? -geometric : geometric;
    out.shadingNormal = isBack ? -shading : shading;
    out.albedo = SampleChannel(surface, &BakeSurfaceChannels::albedo, at) * instance.diffuseBoost;
    const float luminance = LinearColor(out.albedo.x, out.albedo.y, out.albedo.z).Luminance();
    if (luminance > 1.0f) {
        out.albedo = out.albedo * (1.0f / luminance);
    }

    out.emissive = SampleEmission(surface, at);
    return out;
}

} // namespace rocks::ignis
