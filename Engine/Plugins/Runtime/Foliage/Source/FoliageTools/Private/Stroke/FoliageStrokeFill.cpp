// 액터의 표면 채우기(Docs/Design/Foliage 9.8절). UE의 식은 FoliageEdMode.cpp의
// ApplyPaintBucket_Add에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Surface/FoliageMeshTriangles.h"
#include "FoliageStrokeState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageFill{"FoliageFill"};
// 후보를 이만큼 모으면 놓고 비운다. 큰 메시의 후보를 한꺼번에 들고 있지 않는다.
constexpr usize FoliageFillBatch = 16384;
constexpr double FoliageFillPadding = 1.0;

// 메시 하나를 놓은 곳 하나다. 인스턴스 컴포넌트면 인스턴스마다 하나다.
struct FoliageFillPlacement {
    FoliageSurfaceItem item;
    Mat4d toWorld;
};

// 월드로 옮긴 삼각형이다.
struct FoliageFillTriangle {
    FoliageFillTriangle(const Mat4d& toWorld, const FoliageMeshTriangles& mesh, usize index,
                        bool isMirrored) noexcept {
        origin = toWorld.TransformPoint(mesh.Corner(index, 0));
        toSecond = toWorld.TransformPoint(mesh.Corner(index, 1)) - origin;
        toThird = toWorld.TransformPoint(mesh.Corner(index, 2)) - origin;
        // 뒤집힌 변환은 꼭짓점의 도는 방향도 뒤집는다.
        const Vec3d scaled = isMirrored ? Cross(toSecond, toThird) : Cross(toThird, toSecond);
        const double size = scaled.Length();
        area = size * 0.5;
        normal = size > 0.0 ? scaled * (1.0 / size) : Vec3d(0.0, 0.0, 1.0);
    }

    Vec3d origin{};
    Vec3d toSecond{};
    Vec3d toThird{};
    Vec3d normal{};
    double area = 0.0;
};

// component가 메시를 놓은 곳을 out에 담는다.
Result<void> ListFoliagePlacements(World& world, ObjectHandle component,
                                   Array<FoliageFillPlacement>& out) noexcept {
    out.Clear();
    auto listed = Result<void>::Success();
    auto instanced = world.With<InstancedStaticMeshComponent>(
        component, [&](const InstancedStaticMeshComponent& mesh) noexcept {
            listed = out.TryReserve(static_cast<usize>(mesh.GetInstanceCount()));
            for (int32 index = 0; listed && index < mesh.GetInstanceCount(); ++index) {
                FoliageFillPlacement placement;
                placement.item.component = component;
                placement.item.item = index;
                auto place = mesh.GetInstanceTransform(index, true);
                if (!place) {
                    listed = Result<void>::Failure(place.Error());
                    return;
                }

                placement.toWorld = place.Value().ToMatrix();
                (void)out.TryPushBack(placement);
            }
        });
    if (instanced) {
        return listed;
    }

    FoliageFillPlacement placement;
    placement.item.component = component;
    auto placed = world.With<StaticMeshComponent>(
        component, [&placement](const StaticMeshComponent& mesh) noexcept {
            placement.toWorld = mesh.WorldMatrix();
        });
    return placed ? out.TryPushBack(placement) : Move(placed);
}

// actor의 정적 메시 가운데 filter가 받는 것마다 use(component, triangles)를 부른다. 오류: actor가
// 이 World에 없음, 메시를 아직 읽는 중 NotReady, use의 오류, 할당 실패.
template <class Use>
Result<void> VisitFoliageFillMeshes(World& world, ObjectHandle actor,
                                    const FoliageSurfaceFilter& filter,
                                    FoliageSurfaceTracer& tracer, bool warns, Use use) noexcept {
    using Out = Result<void>;
    auto count = world.GetComponents(actor, {});
    if (!count) {
        return Out::Failure(count.Error());
    }

    Array<ObjectHandle> components(FoliageAllocator());
    if (auto sized = components.TryResize(count.Value()); !sized) {
        return sized;
    }

    if (auto listed = world.GetComponents(actor, components.View()); !listed) {
        return Out::Failure(listed.Error());
    }

    for (const ObjectHandle component : components) {
        AssetId asset;
        auto isMesh = world.With<StaticMeshComponent>(
            component, [&asset](const StaticMeshComponent& mesh) noexcept {
                asset = mesh.GetStaticMesh().asset;
            });
        if (!isMesh || asset.IsNull()) {
            continue;
        }

        // 놓은 식생과 지형이 만든 메시는 채우지 않는다.
        auto kind = tracer.KindOf(component);
        auto accepted = kind && kind.Value() == FoliageSurfaceKind::Mesh
                            ? tracer.Accepts(component, filter)
                            : Result<bool>::Success(false);
        if (!kind || !accepted) {
            return Out::Failure(kind ? accepted.Error() : kind.Error());
        }

        if (!accepted.Value()) {
            continue;
        }

        FoliageMeshTriangles triangles;
        auto read = ReadFoliageMeshTriangles(world, component, FoliageMeshRead::Always, triangles);
        if (!read && read.Error() == ErrorCode::Unsupported) {
            if (warns) {
                Log::Warning(LogFoliageFill,
                             "Foliage cannot fill static mesh {Asset}: its LOD 0 vertices are not "
                             "in memory",
                             asset);
            }

            continue;
        }

        if (read) {
            read = use(component, triangles);
        }

        if (!read) {
            return read;
        }
    }

    return Out::Success();
}

} // namespace

Result<uint64> FoliageStroke::State::EstimateFill(const FoliagePaintType& type,
                                                  ObjectHandle actor) noexcept {
    const FoliagePlacementRules& rules = type.Rules();
    double expected = 0.0;
    Array<FoliageFillPlacement> placements(FoliageAllocator());
    auto visited = VisitFoliageFillMeshes(
        world, actor, settings.filter, tracer, false,
        [&](ObjectHandle component, const FoliageMeshTriangles& mesh) noexcept -> Result<void> {
            if (auto listed = ListFoliagePlacements(world, component, placements); !listed) {
                return listed;
            }

            for (const FoliageFillPlacement& placement : placements) {
                const bool isMirrored = placement.toWorld.Determinant() < 0.0;
                for (usize index = 0; index < mesh.Count(); ++index) {
                    const FoliageFillTriangle triangle(placement.toWorld, mesh, index, isMirrored);
                    if (rules.AcceptsSlope(triangle.normal.z)) {
                        expected += rules.ExpectedCount(triangle.area, settings.paintDensity);
                    }
                }
            }

            return Result<void>::Success();
        });
    if (!visited) {
        return Result<uint64>::Failure(visited.Error());
    }

    // 이보다 크면 어차피 채울 수 없다.
    constexpr double Most = 1.0e18;
    return Result<uint64>::Success(static_cast<uint64>(math::Ceil(math::Min(expected, Most))));
}

Result<FoliageStrokeOutcome> FoliageStroke::State::FillActor(const FoliagePaintType& type,
                                                             ObjectHandle actor) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    auto estimated = EstimateFill(type, actor);
    if (!estimated) {
        return Out::Failure(estimated.Error());
    }

    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    const uint32 limit =
        scene != nullptr ? math::Min(scene->MaxSceneInstances(), FoliageStroke::MaxFillInstances)
                         : FoliageStroke::MaxFillInstances;
    if (estimated.Value() > limit) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    const FoliagePlacementRules& rules = type.Rules();
    const double spacing = static_cast<double>(rules.Radius(false));
    FoliageStrokeOutcome outcome;
    CandidateSpacing others;
    bool hasOrigin = false;
    Array<Candidate> candidates(FoliageAllocator());
    Array<FoliageFillPlacement> placements(FoliageAllocator());
    const auto flush = [&]() noexcept {
        auto placed = Place(type, candidates.View(), outcome);
        candidates.Clear();
        return placed;
    };
    const auto fillPlacement = [&](const FoliageFillPlacement& placement,
                                   const FoliageMeshTriangles& mesh) noexcept -> Result<void> {
        using Filled = Result<void>;
        auto surface = tracer.Describe(placement.item);
        if (!surface) {
            return Filled::Failure(surface.Error());
        }

        Candidate candidate;
        candidate.hit = surface.Value();
        candidate.level = LevelFor(candidate.hit);
        candidate.bucket = FoliagePlacementRules::WeightBucketCount - 1;
        const bool canEdit = sink.CanEdit(world, candidate.level);
        if (spacing > 0.0) {
            Vec3d low;
            Vec3d high;
            for (usize index = 0; index < mesh.positions.Size(); ++index) {
                const Vec3d at = placement.toWorld.TransformPoint(Vec3d(mesh.positions[index]));
                low = index == 0 ? at
                                 : Vec3d(math::Min(low.x, at.x), math::Min(low.y, at.y),
                                         math::Min(low.z, at.z));
                high = index == 0 ? at
                                  : Vec3d(math::Max(high.x, at.x), math::Max(high.y, at.y),
                                          math::Max(high.z, at.z));
            }

            const Vec3d center = (low + high) * 0.5;
            if (!hasOrigin) {
                others.origin = center;
                hasOrigin = true;
            }

            const double reach = (high - low).Length() * 0.5 + spacing + FoliageFillPadding;
            if (auto focused = search.Focus(type.Type(), center, reach); !focused) {
                return focused;
            }
        }

        const bool isMirrored = placement.toWorld.Determinant() < 0.0;
        for (usize index = 0; index < mesh.Count(); ++index) {
            const FoliageFillTriangle triangle(placement.toWorld, mesh, index, isMirrored);
            if (!rules.AcceptsSlope(triangle.normal.z)) {
                continue;
            }

            const uint32 count = rules.PieceCount(triangle.area, settings.paintDensity, random);
            for (uint32 one = 0; one < count; ++one) {
                // 평행사변형에서 뽑고, 삼각형 밖이면 맞은편으로 접는다.
                double second = random.NextDouble01();
                double third = random.NextDouble01();
                if (second + third > 1.0) {
                    second = 1.0 - second;
                    third = 1.0 - third;
                }

                const Vec3d position =
                    triangle.origin + triangle.toSecond * second + triangle.toThird * third;
                // 색이 없는 메시는 흰색으로 본다(UE와 같다).
                if ((rules.UsesVertexColor() &&
                     !rules.AcceptsVertexColor(
                         mesh.ColorAt(index, Vec3d(1.0 - second - third, second, third)))) ||
                    !rules.AcceptsHeight(position.z)) {
                    continue;
                }

                if (spacing > 0.0) {
                    auto taken = TakeSpace(position, spacing, others);
                    if (!taken) {
                        return Filled::Failure(taken.Error());
                    }

                    if (!taken.Value()) {
                        continue;
                    }
                }

                if (!canEdit) {
                    ++outcome.refusedByLevel;
                    continue;
                }

                candidate.hit.position = position;
                candidate.hit.normal = triangle.normal;
                candidate.normal = triangle.normal;
                if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
                    return pushed;
                }

                if (candidates.Size() >= FoliageFillBatch) {
                    if (auto placed = flush(); !placed) {
                        return placed;
                    }
                }
            }
        }

        return Filled::Success();
    };
    auto visited = VisitFoliageFillMeshes(
        world, actor, settings.filter, tracer, true,
        [&](ObjectHandle component, const FoliageMeshTriangles& mesh) noexcept -> Result<void> {
            if (auto listed = ListFoliagePlacements(world, component, placements); !listed) {
                return listed;
            }

            for (const FoliageFillPlacement& placement : placements) {
                if (auto filled = fillPlacement(placement, mesh); !filled) {
                    return filled;
                }
            }

            return Result<void>::Success();
        });
    if (visited) {
        visited = flush();
    }

    return visited ? Out::Success(outcome) : Out::Failure(visited.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
