#include <MeshComponentCook/SplineMeshCollisionCooker.h>

#include "SplineMeshCollisionSource.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Collision/CollisionProfileTable.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/CookedShapeFormatKey.h>
#include <MeshTools/StaticMeshCook.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsShapeCook.h>
#include <WorldIntegration/Components/SplineMeshCollision.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshCookedCollision.h>
#include <WorldIntegration/Physics/SimpleCollisionShapes.h>

// 휘는 메시 충돌 쿠커(Docs/Design/EngineRuntime 46.6절).
namespace rocks {

namespace {

constexpr LogCategory LogSplineMeshCook{"SplineMeshCook"};
constexpr StringView SplineNoCollisionProfile = "NoCollision";

// 진단이 가리키는 쿠킹하는 레벨이다.
AssetId CookedSplineLevel(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->id : AssetId{};
}

// 컴포넌트에서 읽는, 행을 낼지 정하는 값이다.
struct SplineComponentValues {
    explicit SplineComponentValues(Allocator& allocator) noexcept : profile(allocator) {
    }

    AssetId mesh{};
    // 에셋 안의 다른 객체를 가리키면 컴포넌트가 메시를 읽지 않는다.
    bool hasObjectPath = false;
    bool neverNeedsCookedData = false;
    bool alwaysCreatesPhysics = false;
    // 충돌이 꺼져 있어도 navmesh에 형상을 낸다(Docs/Design/Navigation 13.4절).
    bool alwaysExportsNavigation = false;
    bool usesMeshCollision = false;
    CollisionEnabled enabled = CollisionEnabled::QueryAndPhysics;
    String profile;
};

Result<SplineComponentValues> ReadSplineComponent(const LevelComponentCookInput& input,
                                                  Allocator& allocator) noexcept {
    using ValuesResult = Result<SplineComponentValues>;
    auto borrowed = input.registry->Resolve<SplineMeshComponent>(input.access, input.node);
    auto found =
        borrowed ? borrowed.Value().Get() : Result<SplineMeshComponent*>::Failure(borrowed.Error());
    if (!found) {
        return ValuesResult::Failure(found.Error());
    }

    const SplineMeshComponent& component = *found.Value();
    SplineComponentValues values(allocator);
    values.mesh = component.GetStaticMesh().asset;
    values.hasObjectPath = component.GetStaticMesh().objectPath.ByteCount() != 0;
    values.neverNeedsCookedData = component.NeverNeedsCookedCollisionData();
    values.alwaysCreatesPhysics = component.AlwaysCreatesPhysicsState();
    values.alwaysExportsNavigation =
        component.CanEverAffectNavigation() &&
        component.NavigationGeometryExport() == NavigationGeometryExport::Always;
    values.usesMeshCollision = component.UsesDefaultCollision();
    values.enabled = component.GetBodySettings().collisionEnabled;
    if (auto assigned = values.profile.TryAssign(component.CollisionProfileName()); !assigned) {
        return ValuesResult::Failure(assigned.Error());
    }

    return ValuesResult::Success(Move(values));
}

// 저장 값을 고친 곡선이다. box는 휘기 전 메시의 상자다.
Result<SplineMeshCurve> ReadSplineCurve(const LevelComponentCookInput& input,
                                        const ComponentBounds& box) noexcept {
    auto borrowed = input.registry->Resolve<SplineMeshComponent>(input.access, input.node);
    auto found =
        borrowed ? borrowed.Value().Get() : Result<SplineMeshComponent*>::Failure(borrowed.Error());
    // bounds 확장은 단면 상자에만 쓰고 충돌을 바꾸지 않는다.
    return found ? Result<SplineMeshCurve>::Success(found.Value()->CurveFor(box, box))
                 : Result<SplineMeshCurve>::Failure(found.Error());
}

// 쿠킹이 확실히 아는 꺼진 충돌이다. 프로젝트가 정한 다른 profile은 켜진 것으로 본다.
bool IsSplineCollisionOff(StringView profile, CollisionEnabled enabled) noexcept {
    return EqualsIgnoringAsciiCase(profile, SplineNoCollisionProfile) ||
           (EqualsIgnoringAsciiCase(profile, CustomCollisionProfileName) &&
            enabled == CollisionEnabled::NoCollision);
}

// 충돌이 꺼져 있어도 형상을 쓰는지다.
bool KeepsSplineShapes(const SplineComponentValues& values) noexcept {
    return values.alwaysCreatesPhysics || values.alwaysExportsNavigation;
}

// 메시를 읽지 않고도 행이 없음을 아는지다.
bool SkipsSplineCollision(const SplineComponentValues& values) noexcept {
    return values.mesh.IsNull() || values.hasObjectPath || values.neverNeedsCookedData ||
           (!KeepsSplineShapes(values) && !values.usesMeshCollision &&
            IsSplineCollisionOff(values.profile.View(), values.enabled));
}

// 에셋 하나의 지문을 쓴다. 색인에 없으면 그 사실을 쓴다(나중에 생기면 키가 바뀐다).
const AssetIndexEntry* WriteSplineAssetKey(NuggetKeyWriter& writer, const AssetIndex& index,
                                           const AssetId& asset) noexcept {
    writer.WriteGuid(asset.value);
    auto entry = index.FindById(asset);
    writer.WriteBool(entry.IsOk());
    if (!entry) {
        return nullptr;
    }

    writer.WriteDigest(entry.Value()->fingerprint.digest);
    return entry.Value();
}

// 충돌을 정하는 메시와, 그 메시를 만들 때 원본을 읽는 에셋을 끝까지 따라간 지문이다: 복잡 충돌
// 메시, 조립 메시의 부품, 메시를 미는 높이 그림. 실패는 할당 실패뿐이다.
Result<void> WriteSplineMeshKey(NuggetKeyWriter& writer, const AssetIndex& index,
                                const AssetId& mesh, Allocator& allocator) noexcept {
    Array<AssetId> assets(allocator);
    if (auto pushed = assets.TryPushBack(mesh); !pushed) {
        return pushed;
    }

    for (usize at = 0; at < assets.Size(); ++at) {
        const AssetIndexEntry* entry = WriteSplineAssetKey(writer, index, assets[at]);
        if (entry == nullptr) {
            continue;
        }

        for (const PackageDependencyEntry& dependency : entry->dependencies) {
            auto target = index.FindById(dependency.asset);
            const bool isMesh = target && target.Value()->type == GeneratedType<StaticMesh>::Id();
            if ((!isMesh && dependency.kind != PackageDependencyKind::Build) ||
                assets.Contains(dependency.asset)) {
                continue;
            }

            if (auto pushed = assets.TryPushBack(dependency.asset); !pushed) {
                return pushed;
            }
        }
    }

    writer.WriteNone();
    return Result<void>::Success();
}

// 빠진 형상을 쿠킹 경고로 둔다. setting은 원소 번호, StaticMeshCookedTriangleWarningSetting,
// SplineMeshSkippedWarningSetting이다.
Result<void> PushSplineWarning(CookContext& context, const AssetId& mesh, uint32 setting) noexcept {
    const AssetId level = CookedSplineLevel(context);
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.code = AssetDiagnosticCode::InvalidSource;
    warning.warning = true;
    warning.asset = level;
    warning.related = mesh;
    warning.setting = setting;
    return context.warnings->TryPushBack(warning);
}

// 물리가 거부한 형상을 알린다.
Result<void> WarnRefusedSplineShape(CookContext& context, const AssetId& mesh,
                                    uint32 setting) noexcept {
    Log::Warning(LogSplineMeshCook,
                 "Level {Level} has a spline mesh of mesh {Mesh} whose bent collision shape "
                 "{Shape} physics refused; that shape will not collide in a cooked game",
                 CookedSplineLevel(context), mesh, setting);
    return PushSplineWarning(context, mesh, setting);
}

// 형상 하나를 굽는다. 물리가 거부하면(InvalidArgument) 빈 포인터다. 알리는 것은 ReportCooked다. 그
// 밖의 오류는 실패다. cook은 CookedShape&를 받아 Result<void>를 준다.
template <class Cook>
Result<SharedPtr<CookedShape>> CookSplineShape(CookContext& context, const Cook& cook) noexcept {
    using ShapeResult = Result<SharedPtr<CookedShape>>;
    auto shape = SharedPtr<CookedShape>::TryMake(*context.allocator, *context.allocator);
    if (!shape) {
        return ShapeResult::Failure(shape.Error());
    }

    auto cooked = cook(*shape.Value());
    if (cooked) {
        return ShapeResult::Success(Move(shape.Value()));
    }

    if (cooked.Error() != ErrorCode::InvalidArgument) {
        return ShapeResult::Failure(cooked.Error());
    }

    return ShapeResult::Success(SharedPtr<CookedShape>());
}

// 휜 convex 원소를 굽고 점을 놓는다.
Result<void> CookSplineHulls(CookContext& context, const PhysicsSettings& physics,
                             Array<BodyShapeElement>& elements) noexcept {
    for (BodyShapeElement& element : elements) {
        if (element.kind != BodyGeometryKind::Convex) {
            continue;
        }

        auto cooked = CookSplineShape(context, [&](CookedShape& shape) noexcept {
            return CookConvexShape(element.convex->points.View(), physics, shape);
        });
        if (!cooked) {
            return Result<void>::Failure(cooked.Error());
        }

        element.cooked = Move(cooked.Value());
        element.convex.Reset();
    }

    return Result<void>::Success();
}

Result<void> CookSplineTriangles(CookContext& context, const PhysicsSettings& physics,
                                 const SplineMeshCurve& curve, const TriangleMeshData& triangles,
                                 SplineMeshCookedCollision& out) noexcept {
    auto bent = BendTriangleMesh(curve, triangles, *context.allocator);
    if (!bent) {
        return Result<void>::Failure(bent.Error());
    }

    // 스플라인 값이 너무 커서 물리가 쓸 수 없는 크기다.
    if (!bent.Value()) {
        out.hasRefusedTriangles = true;
        return Result<void>::Success();
    }

    const TriangleMeshData& data = *bent.Value();
    auto cooked = CookSplineShape(context, [&](CookedShape& shape) noexcept {
        return CookTriangleMeshShape(data.vertices.View(), data.indices.View(), physics, shape,
                                     data.materialSlots.View());
    });
    if (!cooked) {
        return Result<void>::Failure(cooked.Error());
    }

    out.triangles = Move(cooked.Value());
    out.hasRefusedTriangles = !out.triangles;
    return out.triangles ? FindMirroredTriangles(curve, triangles, out.mirroredTriangles)
                         : Result<void>::Success();
}

bool HasSplineHull(Span<const BodyShapeElement> elements) noexcept {
    for (const BodyShapeElement& element : elements) {
        if (element.kind == BodyGeometryKind::Convex) {
            return true;
        }
    }

    return false;
}

} // namespace

SplineMeshCollisionCooker::SplineMeshCollisionCooker(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

SplineMeshCollisionCooker::~SplineMeshCollisionCooker() = default;

Result<void>
SplineMeshCollisionCooker::SetPhysicsSettings(const PhysicsSettings& settings) noexcept {
    if (auto valid = PhysicsSettings::Validate(settings); !valid) {
        return valid;
    }

    physics_ = settings;
    return Result<void>::Success();
}

Result<void> SplineMeshCollisionCooker::WriteLevelKey(NuggetKeyWriter& writer,
                                                      const AssetIndexEntry&,
                                                      const AssetIndex&) const noexcept {
    writer.WriteU32(SplineMeshCookedCollision::Version);
    WriteCookedShapeFormatKey(writer, physics_);
    WriteStaticMeshCollisionBuildKey(writer);
    return writer.Error();
}

Result<void>
SplineMeshCollisionCooker::WriteEmbeddedLevelKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& embedded,
                                                 const AssetIndex& index) const noexcept {
    // 본문 타입 태그로는 이 컴포넌트에서 갈라진 타입을 알 수 없으므로 정적 메시를 모두 쓴다.
    for (const PackageDependencyEntry& dependency : embedded.dependencies) {
        auto target = index.FindById(dependency.asset);
        if (target && target.Value()->type == GeneratedType<StaticMesh>::Id()) {
            if (auto written = WriteSplineMeshKey(writer, index, dependency.asset, allocator_);
                !written) {
                return written;
            }
        }
    }

    return writer.Error();
}

Result<void>
SplineMeshCollisionCooker::WriteComponentKey(NuggetKeyWriter& writer,
                                             const LevelComponentCookInput& input) const noexcept {
    auto read = ReadSplineComponent(input, allocator_);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const SplineComponentValues& values = read.Value();
    writer.WriteBool(values.hasObjectPath);
    writer.WriteBool(values.neverNeedsCookedData);
    writer.WriteBool(values.alwaysCreatesPhysics);
    writer.WriteBool(values.alwaysExportsNavigation);
    writer.WriteBool(values.usesMeshCollision);
    writer.WriteU32(static_cast<uint32>(values.enabled));
    writer.WriteString(values.profile.View());
    // 상자는 메시의 지문이 정한다. 상자 없는 곡선의 해시는 나머지 값을 모두 담는다.
    auto curve = ReadSplineCurve(input, ComponentBounds{});
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    writer.WriteDigest(SplineMeshCookedCollision::KeyOf(curve.Value(), values.mesh));
    if (!SkipsSplineCollision(values)) {
        if (auto written = WriteSplineMeshKey(writer, *input.index, values.mesh, allocator_);
            !written) {
            return written;
        }
    }

    return writer.Error();
}

Result<const SplineMeshCollisionSource*>
SplineMeshCollisionCooker::Source(CookContext& context, const AssetIndex& index,
                                  const AssetId& mesh) const noexcept {
    using SourceResult = Result<const SplineMeshCollisionSource*>;
    // 프로파일은 쓸 소스 LOD를 바꾼다.
    NuggetKeyWriter writer;
    writer.WriteDigest(context.profileSettings);
    if (auto written = WriteSplineMeshKey(writer, index, mesh, allocator_); !written) {
        return SourceResult::Failure(written.Error());
    }

    auto key = writer.Finish();
    if (!key) {
        return SourceResult::Failure(key.Error());
    }

    if (source_ && source_->key == key.Value()) {
        return SourceResult::Success(source_.Get());
    }

    source_.Reset();
    auto made = UniquePtr<SplineMeshCollisionSource>::TryMake(allocator_, allocator_);
    if (!made) {
        return SourceResult::Failure(made.Error());
    }

    SplineMeshCollisionSource& source = *made.Value();
    ++sourceBuilds_;
    if (auto built = BuildStaticMeshCollision(context, mesh, source.build); !built) {
        return SourceResult::Failure(built.Error());
    }

    if (auto added = AppendPrimitiveCollisionShapes(source.build.simpleCollision, source.elements);
        !added) {
        return SourceResult::Failure(added.Error());
    }

    if (auto added = AppendConvexCollisionShapes(source.build.simpleCollision,
                                                 source.build.convexes.View(), source.elements);
        !added) {
        return SourceResult::Failure(added.Error());
    }

    source.key = key.Value();
    source_ = Move(made.Value());
    return SourceResult::Success(source_.Get());
}

Result<void> SplineMeshCollisionCooker::CookComponent(CookContext& context,
                                                      const LevelComponentCookInput& input,
                                                      Array<uint8>& out) const noexcept {
    auto read = ReadSplineComponent(input, *context.allocator);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const SplineComponentValues& values = read.Value();
    if (SkipsSplineCollision(values)) {
        return Result<void>::Success();
    }

    auto found = Source(context, *input.index, values.mesh);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const SplineMeshCollisionSource& source = *found.Value();
    const BodyCollisionDefaults& meshCollision = source.build.defaultCollision;
    if (values.usesMeshCollision && !KeepsSplineShapes(values) &&
        IsSplineCollisionOff(EffectiveProfileName(meshCollision), meshCollision.collisionEnabled)) {
        return Result<void>::Success();
    }

    auto curve = ReadSplineCurve(
        input, StaticMeshComponentBounds(source.build.box, source.build.sphereRadius));
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    SplineMeshCookedCollision cooked(*context.allocator);
    usize skipped = 0;
    if (auto bent = BendCollisionElements(curve.Value(), source.elements.View(), true,
                                          cooked.elements, skipped);
        !bent) {
        return bent;
    }

    // 구와 캡슐은 실행 중에 휜다. 빠진 원소가 있으면 알리려고 행을 남긴다.
    cooked.skippedElements = static_cast<uint32>(skipped);
    if (skipped == 0 && !HasSplineHull(cooked.elements.View()) && !source.build.triangles) {
        return Result<void>::Success();
    }

    if (auto hulls = CookSplineHulls(context, physics_, cooked.elements); !hulls) {
        return hulls;
    }

    if (source.build.triangles) {
        if (auto triangles = CookSplineTriangles(context, physics_, curve.Value(),
                                                 *source.build.triangles, cooked);
            !triangles) {
            return triangles;
        }
    }

    cooked.key = SplineMeshCookedCollision::KeyOf(curve.Value(), values.mesh);
    return cooked.TryWrite(out);
}

Result<void> SplineMeshCollisionCooker::ReportCooked(CookContext& context,
                                                     const LevelComponentCookInput& input,
                                                     Span<const uint8> bytes) const noexcept {
    auto read = SplineMeshCookedCollision::TryRead(bytes, *context.allocator);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    auto values = ReadSplineComponent(input, *context.allocator);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    const SplineMeshCookedCollision& cooked = *read.Value();
    const AssetId& mesh = values.Value().mesh;
    for (usize index = 0; index < cooked.elements.Size(); ++index) {
        const BodyShapeElement& element = cooked.elements[index];
        if (element.kind != BodyGeometryKind::Convex || element.cooked) {
            continue;
        }

        if (auto warned = WarnRefusedSplineShape(context, mesh, static_cast<uint32>(index));
            !warned) {
            return warned;
        }
    }

    if (cooked.hasRefusedTriangles) {
        if (auto warned =
                WarnRefusedSplineShape(context, mesh, StaticMeshCookedTriangleWarningSetting);
            !warned) {
            return warned;
        }
    }

    if (cooked.skippedElements == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogSplineMeshCook,
                 "Level {Level} has a spline mesh of mesh {Mesh} whose spline values are too large "
                 "for {Count} collision shapes; they will not collide",
                 CookedSplineLevel(context), mesh, cooked.skippedElements);
    return PushSplineWarning(context, mesh, SplineMeshSkippedWarningSetting);
}

} // namespace rocks
