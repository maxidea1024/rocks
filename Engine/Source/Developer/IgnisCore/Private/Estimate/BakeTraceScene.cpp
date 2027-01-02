#include <IgnisCore/Estimate/BakeTraceScene.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Scene/BakeSurfaceSample.h>

#include "../Scene/BakeMeshBoxes.h"

namespace rocks::ignis {

namespace BakeTraceScene_cpp {

constexpr usize Corners = 3;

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

    if (auto measured = out.MeasureMaxDistance(allocator); !measured) {
        return Result<BakeTraceScene>::Failure(measured.Error());
    }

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

    for (const BakeInstance& instance : scene_->instances) {
        if (instance.surfaceInstance == BakeOwnSurface) {
            continue;
        }

        const uint32 lender = scene_->instances[instance.surfaceInstance].firstMaterial;
        const usize sections = scene_->meshes[instance.mesh].sections.Size();
        for (usize section = 0; section < sections; ++section) {
            surfaces_[instance.firstMaterial + section].instance =
                surfaces_[lender + section].instance;
        }
    }

    return Result<void>::Success();
}

Result<void> BakeTraceScene::MeasureMaxDistance(Allocator& allocator) noexcept {
    if (scene_->settings.maxRayDistance > 0.0f) {
        maxDistance_ = scene_->settings.maxRayDistance;
        return Result<void>::Success();
    }

    BakeMeshBoxes boxes(*scene_, allocator);
    if (const ErrorCode error = boxes.Prepare(); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    BakeBox scene;
    for (const BakeInstance& instance : scene_->instances) {
        const BakeBox box = boxes.InstanceBox(instance);
        if (!box.isEmpty) {
            scene.Add(box.low);
            scene.Add(box.high);
        }
    }

    const Vec3d size = scene.high - scene.low;
    maxDistance_ = static_cast<float>(math::Sqrt(Dot(size, size)));
    return Result<void>::Success();
}

uint32 BakeTraceScene::SlotOf(uint32 instance, uint32 triangle) const noexcept {
    const BakeInstance& owner = scene_->instances[instance];
    const Array<BakeMeshSection>& sections = scene_->meshes[owner.mesh].sections;
    // section은 몇 개뿐이라 차례로 본다.
    for (usize index = 0; index < sections.Size(); ++index) {
        const uint32 first =
            sections[index].firstIndex / static_cast<uint32>(BakeTraceScene_cpp::Corners);
        if (triangle >= first && triangle - first < sections[index].triangleCount) {
            return owner.firstMaterial + static_cast<uint32>(index);
        }
    }

    return NoSlot;
}

BakeTraceScene::Surface BakeTraceScene::SurfaceOf(uint32 instance, uint32 triangle) const noexcept {
    const uint32 slot = SlotOf(instance, triangle);
    return slot != NoSlot ? surfaces_[slot] : Surface{};
}

uint32 BakeTraceScene::ComboOf(uint32 instance, uint32 triangle) const noexcept {
    return scene_->instanceMaterials[SlotOf(instance, triangle)];
}

bool BakeTraceScene::IsTwoSided(uint32 instance, uint32 triangle) const noexcept {
    const Surface surface = SurfaceOf(instance, triangle);
    return HasBakeInstanceFlag(scene_->instances[instance],
                               BakeInstanceFlags::UseTwoSidedLighting) ||
           (surface.material != nullptr && surface.material->twoSided);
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
    const bool isSkyCapture = kind == BakeRayKind::SkyCapture;
    if (!HasBakeInstanceFlag(instance, isSkyCapture ? BakeInstanceFlags::SkyCapture
                                                    : BakeInstanceFlags::CastShadow)) {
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
        // 광선이 막히고 앞면으로 들어온 광선이 지나간다. 빛에서 출발한 광선은 반대다.
        const bool isTwoSided =
            surface.material->twoSided ||
            HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadowAsTwoSided);
        const Vec3d toLight(ray.isFromLight ? -ray.direction : ray.direction);
        if (!isTwoSided && Dot(FrontOf(candidate.instance, candidate.triangle), toLight) < 0.0) {
            return BakeRayAction::Pass;
        }
    }

    // 화면은 한면 표면의 뒷면을 그리지 않는다.
    if (isSkyCapture && !surface.material->twoSided &&
        Dot(FrontOf(candidate.instance, candidate.triangle), Vec3d(ray.direction)) >= 0.0) {
        return BakeRayAction::Pass;
    }

    const bool isTranslucent = IsTranslucentBakeBlend(surface.material->blendMode);
    if (isTranslucent && !(isDirect && surface.material->castShadowAsMasked)) {
        return isSkyCapture ? BakeRayAction::Block : BakeRayAction::Transmit;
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
    // 채널마다 공간이 다르다. 인스턴스 표면에 없는 채널은 재질 공간에 있다(14.9.11절).
    const bool isInstance =
        surface.instance != nullptr && (surface.instance->channels.*channel).IsPresent();
    if (isInstance && surface.instance->sampling == BakeSurfaceSampling::Vertex) {
        return SampleBakeSurfaceVertices(surface.instance->channels.*channel, vertices, at.weightB,
                                         at.weightC);
    }

    const Array<Vec2>& uvs = isInstance ? mesh.lightmapUvs : mesh.uv0;
    const Vec2 uv = uvs[vertices[0]] * (1.0f - at.weightB - at.weightC) +
                    uvs[vertices[1]] * at.weightB + uvs[vertices[2]] * at.weightC;
    return isInstance ? SampleBakeSurfaceClamp(surface.instance->channels.*channel, uv)
                      : SampleBakeSurfaceWrap(surface.material->channels.*channel, uv);
}

Vec3 BakeTraceScene::SampleEmission(const Surface& surface, const BakeRayCandidate& at,
                                    BakeSurfaceView view) const noexcept {
    if (view == BakeSurfaceView::Visible) {
        return SampleChannel(surface, &BakeSurfaceChannels::emissive, at);
    }

    const BakeInstance& instance = scene_->instances[at.instance];
    if (!HasBakeInstanceFlag(instance, BakeInstanceFlags::UseEmissiveForStaticLighting)) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    return SampleChannel(surface, &BakeSurfaceChannels::emissive, at) *
           (instance.emissiveBoost * surface.material->emissiveBoost);
}

Vec3 BakeTraceScene::LayerTransmittance(const BakeRayCandidate& candidate) const noexcept {
    return SampleChannel(SurfaceOf(candidate.instance, candidate.triangle),
                         &BakeSurfaceChannels::transmission, candidate);
}

Vec3 BakeTraceScene::LayerEmission(const BakeRayCandidate& candidate) const noexcept {
    return SampleEmission(SurfaceOf(candidate.instance, candidate.triangle), candidate,
                          BakeSurfaceView::Baked);
}

BakeVisibleLayer BakeTraceScene::VisibleLayer(const BakeRayCandidate& candidate) const noexcept {
    const Surface surface = SurfaceOf(candidate.instance, candidate.triangle);
    const BakeBlendMode mode = surface.material->blendMode;
    BakeVisibleLayer out;
    if (mode == BakeBlendMode::Modulate) {
        out.background = SampleChannel(surface, &BakeSurfaceChannels::transmission, candidate);
        return out;
    }

    const float opacity =
        math::Clamp(SampleChannel(surface, &BakeSurfaceChannels::opacity, candidate).x, 0.0f, 1.0f);
    const float remaining = mode == BakeBlendMode::Additive ? 1.0f : 1.0f - opacity;
    out.background = Vec3(remaining, remaining, remaining);
    if (mode == BakeBlendMode::AlphaHoldout) {
        return out;
    }

    // AlphaComposite의 색은 이미 opacity를 곱한 값이다.
    const Vec3 emission = SampleEmission(surface, candidate, BakeSurfaceView::Visible);
    out.emission = mode == BakeBlendMode::AlphaComposite ? emission : emission * opacity;
    out.coverage = mode == BakeBlendMode::Additive ? 0.0f : opacity;
    return out;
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

BakeSurfacePoint BakeTraceScene::EvaluateHit(const BakeRayHit& hit, const Vec3& direction,
                                             BakeSurfaceView view) const noexcept {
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
    const float diffuseBoost = view == BakeSurfaceView::Baked
                                   ? instance.diffuseBoost * surface.material->diffuseBoost
                                   : 1.0f;
    out.albedo = SampleChannel(surface, &BakeSurfaceChannels::albedo, at) * diffuseBoost;
    const float luminance = LinearColor(out.albedo.x, out.albedo.y, out.albedo.z).Luminance();
    if (luminance > 1.0f) {
        out.albedo = out.albedo * (1.0f / luminance);
    }

    out.emissive = SampleEmission(surface, at, view);
    return out;
}

} // namespace rocks::ignis
