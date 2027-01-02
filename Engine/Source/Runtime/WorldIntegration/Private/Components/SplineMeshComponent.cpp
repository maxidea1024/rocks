#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/CookedLevelData.h>
#include <World/ComponentValueChecks.h>
#include <World/World.h>
#include <WorldIntegration/Components/SplineMeshCollision.h>
#include <WorldIntegration/Components/SplineMeshCookedCollision.h>
#include <WorldIntegration/Components/SplineMeshPolyteValues.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>

#include "../Physics/SimpleCollisionElements.h"

// 휘는 메시 컴포넌트다(Docs/Design/EngineRuntime 46장 — UE SplineMeshComponent.cpp).
namespace rocks {

namespace {

constexpr LogCategory LogSplineMesh{"WorldIntegration.SplineMesh"};
constexpr char DiagSplineMeshValue[] = "SplineMeshValue";
constexpr char DiagSplineMeshCollisionNotCooked[] = "SplineMeshCollisionNotCooked";
constexpr float MinPolyteClusterBoundsScale = 1.0f;
// 저장한 up 방향을 단위 벡터로 보는 허용치다. 그 안이면 고치지 않아 값이 되풀이해 바뀌지 않는다.
constexpr double SplineUpUnitTolerance = 1.0e-6;

// 곡선 값의 한도다. 렌더러는 이 값들을 float로 계산하므로 더 큰 값은 무한대가 된다.
constexpr double MaxSplineValue = 1.0e30;

// 유한하고 한도 안인가다(NaN은 거짓).
bool ValidSplineValue(double value) noexcept {
    return math::Abs(value) <= MaxSplineValue;
}

bool ValidSplineVector(const Vec2d& value) noexcept {
    return ValidSplineValue(value.x) && ValidSplineValue(value.y);
}

bool ValidSplineVector(const Vec3d& value) noexcept {
    return ValidSplineValue(value.x) && ValidSplineValue(value.y) && ValidSplineValue(value.z);
}

// 잘못된 필드마다 report(이름)를 부르고, 그 필드만 기본값으로 바꾼 값을 돌려준다.
template <class Report>
SplineMeshParams RepairedSplineParams(const SplineMeshParams& params,
                                      const Report& report) noexcept {
    const SplineMeshParams defaults;
    SplineMeshParams repaired = params;
    const auto check = [&](bool valid, const char* name, auto& field, const auto& fallback) {
        if (!valid) {
            field = fallback;
            report(name);
        }
    };
    check(ValidSplineVector(params.startPos), "startPos", repaired.startPos, defaults.startPos);
    check(ValidSplineVector(params.startTangent), "startTangent", repaired.startTangent,
          defaults.startTangent);
    check(ValidSplineVector(params.startScale), "startScale", repaired.startScale,
          defaults.startScale);
    check(ValidSplineValue(params.startRoll), "startRoll", repaired.startRoll, defaults.startRoll);
    check(ValidSplineVector(params.startOffset), "startOffset", repaired.startOffset,
          defaults.startOffset);
    check(ValidSplineVector(params.endPos), "endPos", repaired.endPos, defaults.endPos);
    check(ValidSplineVector(params.endTangent), "endTangent", repaired.endTangent,
          defaults.endTangent);
    check(ValidSplineVector(params.endScale), "endScale", repaired.endScale, defaults.endScale);
    check(ValidSplineValue(params.endRoll), "endRoll", repaired.endRoll, defaults.endRoll);
    check(ValidSplineVector(params.endOffset), "endOffset", repaired.endOffset, defaults.endOffset);
    check(component_checks::AtLeast(params.polyteClusterBoundsScale, MinPolyteClusterBoundsScale),
          "polyteClusterBoundsScale", repaired.polyteClusterBoundsScale,
          defaults.polyteClusterBoundsScale);
    return repaired;
}

// 곡선 필드의 저장 값이다(RepairedSplineFields).
struct SplineMeshFields {
    SplineMeshParams params;
    Vec3d upDir;
    float boundaryMin = 0.0f;
    float boundaryMax = 0.0f;
    SplineMeshAxis axis = SplineMeshAxis::X;
};

// 잘못된 필드를 기본값으로, up 방향을 단위 벡터로 바꾼 값이다. 바꾼 필드마다 report(이름)를
// 부른다(up 방향을 단위 벡터로 만드는 것은 알리지 않는다).
template <class Report>
SplineMeshFields RepairedSplineFields(const SplineMeshFields& fields,
                                      const Report& report) noexcept {
    SplineMeshFields repaired = fields;
    repaired.params = RepairedSplineParams(fields.params, report);
    const Vec3d unit = component_checks::FiniteVector(fields.upDir)
                           ? component_checks::SafeNormal(fields.upDir)
                           : Vec3d::Zero();
    if (unit == Vec3d::Zero()) {
        report("splineUpDir");
        repaired.upDir = Vec3d::UnitZ();
    } else if (!fields.upDir.IsNormalized(SplineUpUnitTolerance)) {
        repaired.upDir = unit;
    }

    if (!ValidSplineValue(fields.boundaryMin) || !ValidSplineValue(fields.boundaryMax)) {
        report("splineBoundary");
        repaired.boundaryMin = 0.0f;
        repaired.boundaryMax = 0.0f;
    }

    if (static_cast<uint8>(fields.axis) > static_cast<uint8>(SplineMeshAxis::Z)) {
        report("forwardAxis");
        repaired.axis = SplineMeshAxis::X;
    }

    return repaired;
}

} // namespace

SplineMeshComponent::SplineMeshComponent(Allocator& allocator) noexcept
    : StaticMeshComponent(allocator), bentElements_(allocator) {
    // UE 생성자(SplineMeshComponent.cpp:214): Static이다.
    SetMobility(ComponentMobility::Static);
}

// --- 곡선 ---

Result<void> SplineMeshComponent::SetSpline(const SplineMeshParams& params,
                                            SplineMeshUpdate update) noexcept {
    bool valid = true;
    (void)RepairedSplineParams(params, [&](const char*) noexcept { valid = false; });
    if (!valid) {
        return component_checks::Invalid();
    }

    ChangeSplineField(&SplineMeshComponent::AssignSplineParams, params);
    NoteChange(update);
    return Result<void>::Success();
}

Result<void> SplineMeshComponent::SetStartPosition(const Vec3d& position,
                                                   SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.startPos = position;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetStartTangent(const Vec3d& tangent,
                                                  SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.startTangent = tangent;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetEndPosition(const Vec3d& position,
                                                 SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.endPos = position;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetEndTangent(const Vec3d& tangent,
                                                SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.endTangent = tangent;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetStartAndEnd(const Vec3d& startPosition,
                                                 const Vec3d& startTangent,
                                                 const Vec3d& endPosition, const Vec3d& endTangent,
                                                 SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.startPos = startPosition;
    params.startTangent = startTangent;
    params.endPos = endPosition;
    params.endTangent = endTangent;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetStartScale(const Vec2d& scale,
                                                SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.startScale = scale;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetEndScale(const Vec2d& scale,
                                              SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.endScale = scale;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetStartRoll(double radians, SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.startRoll = radians;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetEndRoll(double radians, SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.endRoll = radians;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetStartOffset(const Vec2d& offset,
                                                 SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.startOffset = offset;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetEndOffset(const Vec2d& offset,
                                               SplineMeshUpdate update) noexcept {
    SplineMeshParams params = splineParams_;
    params.endOffset = offset;
    return SetSpline(params, update);
}

Result<void> SplineMeshComponent::SetSplineUpDir(const Vec3d& upDir,
                                                 SplineMeshUpdate update) noexcept {
    const Vec3d unit = component_checks::SafeNormal(upDir);
    if (!component_checks::FiniteVector(upDir) || unit == Vec3d::Zero()) {
        return component_checks::Invalid();
    }

    ChangeSplineField(&SplineMeshComponent::AssignSplineUpDir, unit);
    NoteChange(update);
    return Result<void>::Success();
}

void SplineMeshComponent::SetForwardAxis(SplineMeshAxis axis, SplineMeshUpdate update) noexcept {
    ChangeSplineField(&SplineMeshComponent::AssignForwardAxis, axis);
    NoteChange(update);
}

Result<void> SplineMeshComponent::SetSplineBoundaries(float minimum, float maximum,
                                                      SplineMeshUpdate update) noexcept {
    if (!ValidSplineValue(minimum) || !ValidSplineValue(maximum)) {
        return component_checks::Invalid();
    }

    ChangeSplineField(&SplineMeshComponent::AssignSplineBoundaryMin, minimum);
    ChangeSplineField(&SplineMeshComponent::AssignSplineBoundaryMax, maximum);
    NoteChange(update);
    return Result<void>::Success();
}

void SplineMeshComponent::SetSmoothInterpRollScale(bool smooth, SplineMeshUpdate update) noexcept {
    ChangeSplineField(&SplineMeshComponent::AssignSmoothInterpRollScale, smooth);
    NoteChange(update);
}

void SplineMeshComponent::NoteChange(SplineMeshUpdate update) noexcept {
    if (update == SplineMeshUpdate::Now) {
        UpdateMesh();
    }
}

void SplineMeshComponent::UpdateMesh() noexcept {
    if (!isUpdatePending_) {
        return;
    }

    isUpdatePending_ = false;
    ClearShapes();
    // 메시가 없으면 bounds는 위치의 점이고 상태도 없다. 사본이 들어올 때 새 값으로 만든다.
    if (!HasLoadedMeshInfo()) {
        return;
    }

    // 장면에 있는 메시는 곡선만 바꾼다(UE UpdateRenderStateAndCollision). 인스턴스를 다시 만들지
    // 않아 휘는 움직임이 velocity에 담긴다(Docs/Design/Renderer 56.4절).
    const bool isInScene = HasSystemState(SystemStateKind::Render);
    if (isInScene) {
        MarkRenderPrimitiveSplineMeshDirty();
    }

    OnLoadedMeshChanged(isInScene ? LoadedMeshRenderChange::InPlace
                                  : LoadedMeshRenderChange::Recreate);
}

SplineMeshCurve SplineMeshComponent::Curve() const noexcept {
    const bool loaded = HasLoadedMeshInfo();
    const ComponentBounds none;
    return CurveFor(loaded ? LoadedMeshInfo().bounds : none,
                    loaded ? LoadedMeshInfo().sourceBounds : none);
}

render::RenderSplineMeshDesc SplineMeshComponent::RenderDesc() const noexcept {
    const SplineMeshCurve curve = Curve();
    render::RenderSplineMeshDesc desc = SplineMeshRenderDesc(curve);
    if (HasLoadedMeshInfo() && LoadedMeshInfo().hasPolyte) {
        SetSplineMeshPolyteValues(curve, LoadedMeshInfo().sourceBounds, desc);
    }

    return desc;
}

Transform SplineMeshComponent::PlaceSocket(const Transform& socket) const noexcept {
    const SplineMeshCurve curve = Curve();
    Transform section = socket;
    double distance = 0.0;
    switch (curve.ForwardAxis()) {
    case SplineMeshAxis::X:
        distance = section.translation.x;
        section.translation.x = 0.0;
        break;
    case SplineMeshAxis::Y:
        distance = section.translation.y;
        section.translation.y = 0.0;
        break;
    case SplineMeshAxis::Z:
        distance = section.translation.z;
        section.translation.z = 0.0;
        break;
    }

    return Transform3d::MultiplyDiscardShear(section.ToTransform3d(),
                                             curve.SliceAt(distance).ToTransform().ToTransform3d())
        .ToTransform();
}

SplineMeshCurve SplineMeshComponent::CurveFor(const ComponentBounds& meshBounds,
                                              const ComponentBounds& sourceBounds) const noexcept {
    const SplineMeshFields fields = RepairedSplineFields(
        {splineParams_, splineUpDir_, splineBoundaryMin_, splineBoundaryMax_, forwardAxis_},
        [](const char*) noexcept {});
    return SplineMeshCurve(fields.params, fields.upDir, fields.axis, smoothInterpRollScale_,
                           static_cast<double>(fields.boundaryMin),
                           static_cast<double>(fields.boundaryMax), meshBounds, sourceBounds);
}

// --- 필드 직접 변경 ---

void SplineMeshComponent::OnSplineAssigned() noexcept {
    isUpdatePending_ = true;
    if (isSettingSpline_) {
        // 부른 setter가 값을 이미 검사했고 끝에서 다시 만든다(NoteChange).
        return;
    }

    RepairFields();
    UpdateMesh();
}

void SplineMeshComponent::RepairFields() noexcept {
    const auto report = [this](const char* field) noexcept {
        Log::Warning(LogSplineMesh,
                     "Spline mesh component #{Slot} has an invalid {Field}; using the default "
                     "({Code})",
                     Handle().slot, field, DiagSplineMeshValue);
    };
    const SplineMeshFields fields = RepairedSplineFields(
        {splineParams_, splineUpDir_, splineBoundaryMin_, splineBoundaryMax_, forwardAxis_},
        report);
    splineParams_ = fields.params;
    splineUpDir_ = fields.upDir;
    splineBoundaryMin_ = fields.boundaryMin;
    splineBoundaryMax_ = fields.boundaryMax;
    forwardAxis_ = fields.axis;
}

Result<void> SplineMeshComponent::OnRegister() noexcept {
    // 저장 데이터는 setter를 거치지 않는다. 기반 등록이 메시를 요청하기 전에 고친다.
    RepairFields();
    isUpdatePending_ = false;
    ClearShapes();
    return StaticMeshComponent::OnRegister();
}

// --- bounds·상태 ---

bool SplineMeshComponent::TryLocalMeshBounds(const ComponentBounds& mesh,
                                             ComponentBounds& local) const noexcept {
    const double scale = static_cast<double>(BoundsScale());
    local =
        CurveFor(mesh, HasLoadedMeshInfo() ? LoadedMeshInfo().sourceBounds : mesh).DeformBounds();
    local.boxExtent = local.boxExtent * scale;
    local.sphereRadius = local.sphereRadius * scale;
    return true;
}

void SplineMeshComponent::OnMeshInfoChanged() noexcept {
    // 다시 읽은 메시는 빠지는 형상이 다를 수 있어 다시 알린다.
    hasReportedMissingShapes_ = false;
    ClearShapes();
}

// --- 휜 형상 ---

void SplineMeshComponent::ClearShapes() const noexcept {
    hasShapes_ = false;
    bentElements_.Clear();
    bentTriangles_.Reset();
    bentCookedTriangles_.Reset();
    bentTriangleUvs_.Reset();
    bentCloth_.Reset();
}

Result<void> SplineMeshComponent::EnsureShapes() const noexcept {
    if (hasShapes_) {
        return Result<void>::Success();
    }

    const SplineMeshCurve curve = Curve();
    const Result<bool> cooked = UseCookedShapes(curve);
    ErrorCode error = cooked ? ErrorCode::None : cooked.Error();
    if (cooked && !cooked.Value()) {
        const Result<void> bent = BendShapes(curve);
        error = bent ? ErrorCode::None : bent.Error();
    }

    if (error != ErrorCode::None) {
        ClearShapes();
        return Result<void>::Failure(error);
    }

    hasShapes_ = true;
    return Result<void>::Success();
}

Result<bool> SplineMeshComponent::UseCookedShapes(const SplineMeshCurve& curve) const noexcept {
    if (!cookedCollision_ ||
        cookedCollision_->key != SplineMeshCookedCollision::KeyOf(curve, GetStaticMesh().asset)) {
        return Result<bool>::Success(false);
    }

    const StaticMeshLoadInfo& mesh = LoadedMeshInfo();
    const Array<BodyShapeElement>& cooked = cookedCollision_->elements;
    Allocator& allocator = bentElements_.GetAllocator();
    // 실행 중에 껍질을 만드는 구성은 휜 점을 함께 붙인다. 구운 형상의 형식이 이 빌드와 다르면
    // 물리가 그 점으로 다시 만든다.
    Array<BodyShapeElement> sources(allocator);
    if constexpr (RuntimeConvexHulls) {
        usize skipped = 0;
        if (auto bent =
                BendCollisionElements(curve, mesh.collisionElements.View(), true, sources, skipped);
            !bent) {
            return Result<bool>::Failure(bent.Error());
        }
    }

    if (auto reserved = bentElements_.TryReserve(cooked.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    // 점이 없는 convex가 있으면 차례가 어긋나므로 붙이지 않는다.
    const bool hasSources = sources.Size() == cooked.Size();
    for (usize index = 0; index < cooked.Size(); ++index) {
        BodyShapeElement element = cooked[index];
        if (element.kind == BodyGeometryKind::Convex) {
            // 물리가 거부한 껍질이다. 쿠킹이 이미 알렸다. 점을 붙여 다시 만들게 하면 body 전체가
            // 실패한다.
            if (!element.cooked) {
                continue;
            }

            if (hasSources) {
                element.convex = sources[index].convex;
            }
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)bentElements_.TryPushBack(Move(element));
    }

    if (mesh.triangles) {
        auto bent = BendTriangleMesh(curve, *mesh.triangles, allocator);
        if (!bent) {
            return Result<bool>::Failure(bent.Error());
        }

        bentTriangles_ = Move(bent.Value());
    }

    bentCookedTriangles_ = cookedCollision_->triangles;
    auto uvs =
        BendTriangleUvs(mesh.triangleUvs, cookedCollision_->mirroredTriangles.View(), allocator);
    if (!uvs) {
        return Result<bool>::Failure(uvs.Error());
    }

    bentTriangleUvs_ = Move(uvs.Value());
    return Result<bool>::Success(true);
}

Result<void> SplineMeshComponent::BendShapes(const SplineMeshCurve& curve) const noexcept {
    const StaticMeshLoadInfo& mesh = LoadedMeshInfo();
    usize skipped = 0;
    if (auto bent = BendCollisionElements(curve, mesh.collisionElements.View(), RuntimeConvexHulls,
                                          bentElements_, skipped);
        !bent) {
        return bent;
    }

    if (mesh.triangles) {
        auto bent = BendTriangleMesh(curve, *mesh.triangles, bentElements_.GetAllocator());
        if (!bent) {
            return Result<void>::Failure(bent.Error());
        }

        bentTriangles_ = Move(bent.Value());
        skipped += bentTriangles_ ? 0u : 1u;
        if (auto uvs = BendSourceUvs(curve, mesh); !uvs) {
            return uvs;
        }
    } else if (mesh.cookedTriangles) {
        // 구운 형상만 있으면 정점을 알 수 없다.
        ++skipped;
    }

    // 쿠킹하지 않기로 고른 컴포넌트는 알리지 않는다.
    if (skipped != 0 && !hasReportedMissingShapes_ && !neverNeedsCookedCollisionData_) {
        hasReportedMissingShapes_ = true;
        Log::Warning(LogSplineMesh,
                     "Spline mesh component #{Slot} collision skips {Count} shapes of mesh {Mesh} "
                     "that this build cannot bend at run time ({Code})",
                     Handle().slot, static_cast<uint64>(skipped), GetStaticMesh().asset,
                     DiagSplineMeshCollisionNotCooked);
    }

    return Result<void>::Success();
}

Result<void> SplineMeshComponent::BendSourceUvs(const SplineMeshCurve& curve,
                                                const StaticMeshLoadInfo& mesh) const noexcept {
    if (!mesh.triangleUvs || !bentTriangles_) {
        return Result<void>::Success();
    }

    Allocator& allocator = bentElements_.GetAllocator();
    Array<uint32> mirrored(allocator);
    if (auto found = FindMirroredTriangles(curve, *mesh.triangles, mirrored); !found) {
        return found;
    }

    auto uvs = BendTriangleUvs(mesh.triangleUvs, mirrored.View(), allocator);
    if (!uvs) {
        return Result<void>::Failure(uvs.Error());
    }

    bentTriangleUvs_ = Move(uvs.Value());
    return Result<void>::Success();
}

Result<void> SplineMeshComponent::ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
    ClearShapes();
    cookedCollision_.Reset();
    auto read = SplineMeshCookedCollision::TryRead(in.Bytes(), bentElements_.GetAllocator());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    cookedCollision_ = Move(read.Value());
    return Result<void>::Success();
}

Result<StaticMeshCollisionShapes> SplineMeshComponent::CollisionShapes() const noexcept {
    StaticMeshCollisionShapes shapes;
    if (!HasLoadedMeshInfo()) {
        return Result<StaticMeshCollisionShapes>::Success(Move(shapes));
    }

    if (auto ensured = EnsureShapes(); !ensured) {
        return Result<StaticMeshCollisionShapes>::Failure(ensured.Error());
    }

    shapes.elements = bentElements_.View();
    shapes.triangles = bentTriangles_;
    shapes.cookedTriangles = bentCookedTriangles_;
    shapes.triangleUvs = bentTriangleUvs_;
    return Result<StaticMeshCollisionShapes>::Success(Move(shapes));
}

Result<void>
SplineMeshComponent::SetVirtualTextureMainPassMaxDrawDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return AssignVirtualTextureMainPassMaxDrawDistance(distance);
}

const ClothEnvironmentGeometry* SplineMeshComponent::ClothEnvironment() const noexcept {
    const ClothEnvironmentGeometry* source = StaticMeshComponent::ClothEnvironment();
    if (source == nullptr || bentCloth_) {
        return bentCloth_.Get();
    }

    auto bent = BendClothEnvironment(Curve(), *source, bentElements_.GetAllocator());
    if (!bent) {
        Log::Error(LogSplineMesh,
                   "Spline mesh component #{Slot} cannot collide with cloth: {Error}",
                   Handle().slot, ErrorCodeName(bent.Error()));
        return nullptr;
    }

    bentCloth_ = Move(bent.Value());
    return bentCloth_.Get();
}

} // namespace rocks
