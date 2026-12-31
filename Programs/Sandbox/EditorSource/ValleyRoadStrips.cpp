#include "ValleyRoadStrips.h"

#include "ValleyFiles.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Platform/File.h>
#include <ReflectionText/TextDiagnostics.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainPackageSplineMeshBoxes.h>
#include <TerrainTools/Spline/TerrainSplineMeshOutcome.h>
#include <TerrainTools/Spline/TerrainSplineMeshUpdate.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr LogCategory LogValleyStrips{"Sandbox.Valley"};

// 땅에서 띄우는 높이(cm)다. 높이의 한 단계(3 cm)와 굽은 길에서 땅의 직선이 어긋나는 만큼(2–4 cm)을
// 덮는다.
constexpr double StripLift = 6.0;
// 여기부터는 그리지 않는다(cm). 재질이 그 전에 다 옅어진다(valley_materials.py m_track).
constexpr float StripDrawDistance = 35000.0f;
// 울타리는 재질이 옅어지지 않는다. 이 거리에서는 두 픽셀이 안 된다.
constexpr float FenceDrawDistance = 60000.0f;
constexpr StringView NoCollisionName = "NoCollision";

Result<void> Fail(const char* what, ErrorCode error) noexcept {
    Log::Error(LogValleyStrips, "The strips of the roads could not {What} ({Error})",
               StringView(what), ErrorCodeName(error));
    return Result<void>::Failure(error);
}

const char* IssueText(TerrainSplineMeshIssueKind kind) noexcept {
    switch (kind) {
    case TerrainSplineMeshIssueKind::UnreadableMesh:
        return "the mesh could not be read";
    case TerrainSplineMeshIssueKind::FlatMesh:
        return "the mesh has no length or no width";
    case TerrainSplineMeshIssueKind::BadPlacement:
        return "a segment has no usable place for it";
    }

    return "unknown";
}

// 에디터와 같은 호스트 프로파일이다. 메시의 상자를 쿠킹과 같은 방법으로 재는 데 쓴다. out이
// allocator의 메모리를 가져가므로 allocator는 out보다 오래 살아야 한다.
Result<void> ReadProfile(Allocator& allocator, World& world, EditorPackageSet& packages,
                         TargetProfile& out) noexcept {
    StringBuilder<512> config(allocator);
    if (auto made = config.TryAppendFormat("{}/Config", packages.Layout().EngineDirectory());
        !made) {
        return made;
    }

    TargetProfileContext context;
    context.allocator = &allocator;
    context.files = &platform::PhysicalFileSystem();
    context.registry = &packages.Registry();
    context.access = packages.Access();
    context.types = &world.Objects().Types();
    context.engineConfigDirectory = config.View();
    context.projectConfigDirectory = packages.Layout().ConfigDirectory();
    reflection_text::TextDiagnostics diagnostics(allocator);
    auto read = ReadHostTargetProfile(context, {}, out, diagnostics, nullptr);
    return read ? Result<void>::Success() : Fail("read the host target profile", read.Error());
}

// 구간이 놓을 메시의 설정이다: 배율 1, 땅에서 lift만큼 위, 충돌 없음. meshes 가운데 하나를 자리마다
// 고른다.
Result<TerrainSplineShared<TerrainSplineSegmentMeshes>>
SegmentMeshes(Span<const AssetId> meshes, double lift, bool castsShadow, float far) noexcept {
    using Shared = TerrainSplineShared<TerrainSplineSegmentMeshes>;
    TerrainSplineSegmentMeshes values;
    values.rendering.castShadow = castsShadow;
    values.rendering.maxDrawDistance = far;
    if (auto named = values.rendering.collision.profileName.TryAssign(NoCollisionName); !named) {
        return Result<Shared>::Failure(named.Error());
    }

    for (const AssetId& mesh : meshes) {
        TerrainSplineSegmentMesh strip(TerrainAllocator());
        strip.mesh.asset = mesh;
        strip.scalesToWidth = false;
        strip.centerAdjust = Vec2d(0.0, lift);
        if (auto added = values.meshes.TryPushBack(Move(strip)); !added) {
            return Result<Shared>::Failure(added.Error());
        }
    }

    return Shared::Make(Move(values));
}

// World에 놓인 메시를 out에 더한다.
Result<void> CollectStrips(World& world, Span<const AssetId> meshes,
                           Array<ValleyRoadStrip>& out) noexcept {
    const auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    if (terrains == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (const ObjectHandle handle : terrains->SplineMeshActors()) {
        auto listed = world.With<Actor>(handle, [&](Actor& actor) noexcept -> Result<void> {
            for (const ObjectHandle part : actor.Components()) {
                auto strip = world.With<SplineMeshComponent>(
                    part, [&](SplineMeshComponent& mesh) noexcept -> Result<ValleyRoadStrip> {
                        usize kind = 0;
                        while (kind < meshes.Size() &&
                               !(meshes[kind] == mesh.GetStaticMesh().asset)) {
                            ++kind;
                        }

                        if (kind == meshes.Size()) {
                            return Result<ValleyRoadStrip>::Failure(ErrorCode::InvalidArgument);
                        }

                        auto place = mesh.TryWorldTransform();
                        return place ? Result<ValleyRoadStrip>::Success(
                                           ValleyRoadStrip{static_cast<ValleyStripMesh>(kind),
                                                           place.Value(), mesh.GetSpline()})
                                     : Result<ValleyRoadStrip>::Failure(place.Error());
                    });
                // root는 휜 메시가 아니다.
                if (!strip && strip.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                if (!strip) {
                    return Result<void>::Failure(strip.Error());
                }

                if (auto added = out.TryPushBack(strip.Value()); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
        if (!listed) {
            return listed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<TerrainSplineShared<TerrainSplineSegmentMeshes>>
ValleyRoadMeshes(Span<const AssetId> meshes) noexcept {
    return SegmentMeshes(meshes.Slice(0, 1), StripLift, false, StripDrawDistance);
}

Result<TerrainSplineShared<TerrainSplineSegmentMeshes>>
ValleyFenceMeshes(Span<const AssetId> meshes) noexcept {
    return SegmentMeshes(meshes.Slice(1, meshes.Size() - 1), 0.0, true, FenceDrawDistance);
}

Result<void> PlaceValleyRoadStrips(World& world, const Guid& terrainGuid,
                                   EditorPackageSet& packages, Span<const AssetId> meshes,
                                   uint32 least, Array<ValleyRoadStrip>& out) noexcept {
    SystemAllocator allocator;
    TargetProfile profile(allocator);
    if (auto read = ReadProfile(allocator, world, packages, profile); !read) {
        return read;
    }

    TerrainPackageSplineMeshBoxes boxes(packages, profile);
    TerrainDiscardChangeSink sink;
    TerrainSplineMeshOutcome outcome;
    if (auto placed = TerrainSplineMeshUpdate::Process(world, terrainGuid, boxes, sink, outcome);
        !placed) {
        return Fail("be placed", placed.Error());
    }

    // 메시의 문제는 성공으로 끝나고 여기에만 적힌다.
    for (const TerrainSplineMeshIssue& issue : outcome.issues) {
        Log::Error(LogValleyStrips, "A strip of the roads was left out: {Reason} ({Error})",
                   StringView(IssueText(issue.kind)), ErrorCodeName(issue.error));
    }

    if (!outcome.issues.IsEmpty() || outcome.isWaiting || outcome.added < least) {
        return Fail("be placed on every segment", ErrorCode::InvalidArgument);
    }

    out.Clear();
    if (auto collected = CollectStrips(world, meshes, out); !collected) {
        return Fail("be read back", collected.Error());
    }

    if (out.Size() != outcome.added) {
        return Fail("be found again in the world", ErrorCode::InvalidArgument);
    }

    usize fences = 0;
    for (const ValleyRoadStrip& strip : out) {
        fences += strip.mesh != ValleyStripMesh::Track ? 1 : 0;
    }

    Log::Info(LogValleyStrips,
              "{Strips} strips and {Fences} pieces of the fence lie on {Segments} segments of the "
              "roads",
              out.Size() - fences, fences, least);
    return Result<void>::Success();
}

Result<void> SpawnValleyRoadStrips(World& world, Span<const AssetId> meshes,
                                   Span<const ValleyRoadStrip> strips) noexcept {
    SystemAllocator allocator;
    SoftObjectRef<StaticMesh> reference(allocator);
    for (const ValleyRoadStrip& strip : strips) {
        reference.asset = meshes[static_cast<usize>(strip.mesh)];
        const bool isFence = strip.mesh != ValleyStripMesh::Track;
        auto actor = world.SpawnActorDeferred<Actor>(SpawnParams::At(Transform::Identity()));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto component = world.AddComponent<SplineMeshComponent>(actor.Value());
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        auto set = world.With<SplineMeshComponent>(
            component.Value(), [&](SplineMeshComponent& value) noexcept -> Result<void> {
                value.SetMobility(ComponentMobility::Static);
                value.SetCastShadow(isFence);
                if (auto off = value.SetCollisionEnabled(CollisionEnabled::NoCollision); !off) {
                    return off;
                }

                if (auto far = value.SetDesiredMaxDrawDistance(isFence ? FenceDrawDistance
                                                                       : StripDrawDistance);
                    !far) {
                    return far;
                }

                if (auto placed = value.SetRelativeTransform(strip.place); !placed) {
                    return placed;
                }

                if (auto bent = value.SetSpline(strip.curve); !bent) {
                    return bent;
                }

                return value.SetStaticMesh(reference);
            });
        if (!set) {
            return set;
        }

        if (auto finished = world.FinishSpawning(actor.Value()); !finished) {
            return finished;
        }
    }

    return Result<void>::Success();
}

} // namespace sandbox
