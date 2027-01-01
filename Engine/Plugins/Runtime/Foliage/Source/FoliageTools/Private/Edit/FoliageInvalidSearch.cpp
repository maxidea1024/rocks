// 바닥을 잃은 식생 찾기(Docs/Design/Foliage 11.5절). UE의 식은 FoliageEdMode.cpp의
// SelectInvalidInstances에 있다.
#include <FoliageTools/Edit/FoliageInvalidSearch.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Surface/FoliageMeshPlacements.h"
#include "../Surface/FoliageMeshTriangles.h"

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageConsoleValues.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <MeshRepresentation/TriangleBvh.h>
#include <World/World.h>

namespace rocks {

namespace {

// 바닥 메시의 삼각형이다. 광선이 닿지 않는 바닥에만 만든다.
struct FoliageGroundMesh {
    // 정점을 읽지 못한 메시면 거짓이다.
    bool isReadable = false;
    // 메시를 놓은 곳마다 월드에서 메시 공간으로 가는 변환이다. 납작해서 뒤집을 수 없는 곳은 뺀다.
    Array<Mat4d> toMesh{FoliageAllocator()};
    TriangleBvh search{FoliageAllocator()};
};

// 한 컴포넌트의 면만 받는다.
class FoliageGroundVisitor final : public FoliageSurfaceVisitor {
public:
    explicit FoliageGroundVisitor(ObjectHandle ground) noexcept : ground_(ground) {
    }

    FoliageSurfaceVerdict Visit(const FoliageSurfaceHit& hit) noexcept override {
        return hit.surface.component == ground_ ? FoliageSurfaceVerdict::Accept
                                                : FoliageSurfaceVerdict::Skip;
    }

private:
    ObjectHandle ground_;
};

enum class FoliageGroundVerdict : uint8 {
    Touches,
    Misses,
    Unknown
};

} // namespace

struct FoliageInvalidSearch::State {
    explicit State(World& ownerWorld) noexcept : world(ownerWorld), tracer(ownerWorld) {
    }

    // 칸의 묶음 하나에서 afterId보다 큰 번호를 most개까지 복사한다.
    Result<void> ReadBlock(ObjectHandle cell, uint32 block, usize most) noexcept;
    // 칸의 바닥 표의 number가 가리키는 컴포넌트다. 찾지 못하면 null이다.
    Result<ObjectHandle> GroundOf(ObjectHandle cell, uint32 number) noexcept;
    Result<FoliageGroundVerdict> Check(const FoliageInstance& instance, const Transform& cell,
                                       ObjectHandle ground, const FoliageInstanceKey& key,
                                       double threshold) noexcept;
    // component의 삼각형을 찾고, 처음이면 읽는다.
    Result<const FoliageGroundMesh*> MeshOf(ObjectHandle component) noexcept;

    World& world;
    FoliageSurfaceTracer tracer;
    Array<ObjectHandle> cells{FoliageAllocator()};
    // 다음에 볼 자리다.
    usize cell = 0;
    uint32 block = 0;
    uint32 afterId = 0;
    // ReadBlock의 답이다.
    Array<FoliageInstance> batch{FoliageAllocator()};
    Transform place;
    // 지금 칸의 바닥이다. 칸이 바뀌면 비운다.
    HashMap<uint32, ObjectHandle> grounds{FoliageAllocator()};
    HashMap<ObjectHandle, UniquePtr<FoliageGroundMesh>> meshes{FoliageAllocator()};
    Array<FoliageInstanceKey> found{FoliageAllocator()};
    usize checked = 0;
    usize undecided = 0;
};

FoliageInvalidSearch::FoliageInvalidSearch(UniquePtr<State>&& state) noexcept
    : state_(Move(state)) {
}

FoliageInvalidSearch::FoliageInvalidSearch(FoliageInvalidSearch&& other) noexcept = default;

FoliageInvalidSearch::~FoliageInvalidSearch() noexcept = default;

Result<FoliageInvalidSearch> FoliageInvalidSearch::Begin(World& world) noexcept {
    using Out = Result<FoliageInvalidSearch>;
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Out::Failure(ErrorCode::DependencyFailed);
    }

    auto made = UniquePtr<State>::TryMake(FoliageAllocator(), world);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto listed = foliage->AppendCells(made.Value()->cells); !listed) {
        return Out::Failure(listed.Error());
    }

    return Out::Success(FoliageInvalidSearch(Move(made.Value())));
}

usize FoliageInvalidSearch::Checked() const noexcept {
    return state_->checked;
}

Span<const FoliageInstanceKey> FoliageInvalidSearch::Found() const noexcept {
    return state_->found.View();
}

usize FoliageInvalidSearch::Undecided() const noexcept {
    return state_->undecided;
}

Result<bool> FoliageInvalidSearch::Step(Span<const FoliagePaintType* const> types,
                                        usize most) noexcept {
    using Out = Result<bool>;
    if (most == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    State& state = *state_;
    const double threshold =
        static_cast<double>(FoliageConsoleValues::Current().offGroundThreshold);
    usize left = most;
    while (left != 0 && state.cell < state.cells.Size()) {
        const ObjectHandle cell = state.cells[state.cell];
        const FoliagePaintType* type = nullptr;
        bool isPastEnd = true;
        // 그사이 지워진 칸이면 다음 칸으로 간다.
        (void)state.world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept {
                isPastEnd = state.block >= component.Types().Size();
                for (const FoliagePaintType* candidate : types) {
                    if (!isPastEnd && candidate->Type() == component.Types()[state.block]) {
                        type = candidate;
                    }
                }
            });
        if (isPastEnd) {
            ++state.cell;
            state.block = 0;
            state.afterId = 0;
            state.grounds.Clear();
            continue;
        }

        state.batch.Clear();
        if (type != nullptr) {
            if (auto read = state.ReadBlock(cell, state.block, left); !read) {
                return Out::Failure(read.Error());
            }
        }

        if (state.batch.IsEmpty()) {
            ++state.block;
            state.afterId = 0;
            continue;
        }

        for (const FoliageInstance& instance : state.batch) {
            const FoliageInstanceKey key{cell, state.block, instance.id};
            const bool hasBase = instance.base != FoliageInstance::NoBase;
            bool isInvalid = hasBase != type->KeepsBase();
            if (hasBase && !isInvalid) {
                auto ground = state.GroundOf(cell, instance.base);
                if (!ground) {
                    return Out::Failure(ground.Error());
                }

                auto verdict =
                    ground.Value().IsNull()
                        ? Result<FoliageGroundVerdict>::Success(FoliageGroundVerdict::Misses)
                        : state.Check(instance, state.place, ground.Value(), key, threshold);
                if (!verdict) {
                    return Out::Failure(verdict.Error());
                }

                isInvalid = verdict.Value() == FoliageGroundVerdict::Misses;
                state.undecided += verdict.Value() == FoliageGroundVerdict::Unknown ? 1 : 0;
            }

            if (isInvalid) {
                if (auto pushed = state.found.TryPushBack(key); !pushed) {
                    return Out::Failure(pushed.Error());
                }
            }

            state.afterId = instance.id;
            ++state.checked;
            --left;
        }
    }

    return Out::Success(state.cell >= state.cells.Size());
}

Result<void> FoliageInvalidSearch::State::ReadBlock(ObjectHandle component, uint32 index,
                                                    usize most) noexcept {
    return world.With<FoliageCellComponent>(
        component, [&](const FoliageCellComponent& value) noexcept -> Result<void> {
            place = value.WorldTransformOrComponents();
            // 번호 순이라, 도중에 지우거나 더해도 이어서 볼 수 있다.
            const Array<FoliageInstance>& instances = value.Blocks()[index].instances;
            usize first = 0;
            usize last = instances.Size();
            while (first < last) {
                const usize middle = first + (last - first) / 2;
                if (instances[middle].id <= afterId) {
                    first = middle + 1;
                } else {
                    last = middle;
                }
            }

            const usize count = instances.Size() - first < most ? instances.Size() - first : most;
            return batch.TryAppend(instances.View().Slice(first, count));
        });
}

Result<ObjectHandle> FoliageInvalidSearch::State::GroundOf(ObjectHandle component,
                                                           uint32 number) noexcept {
    using Out = Result<ObjectHandle>;
    if (const ObjectHandle* known = grounds.Find(number)) {
        return Out::Success(*known);
    }

    EntityRef entity(FoliageAllocator());
    ObjectHandle owner;
    auto read = world.With<FoliageCellComponent>(
        component, [&](const FoliageCellComponent& value) noexcept -> Result<void> {
            owner = value.GetOwner();
            if (number >= value.Bases().Size()) {
                return Result<void>::Success();
            }

            auto ref = value.Bases()[number].component.ToRef(FoliageAllocator());
            if (!ref) {
                return Result<void>::Failure(ref.Error());
            }

            entity = Move(ref.Value());
            return Result<void>::Success();
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    auto level = world.GetActorLevel(owner);
    const ObjectHandle ground = level ? world.Resolve(entity, level.Value()) : ObjectHandle{};
    if (auto added = grounds.Insert(number, ground); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(ground);
}

Result<FoliageGroundVerdict> FoliageInvalidSearch::State::Check(const FoliageInstance& instance,
                                                                const Transform& cellPlace,
                                                                ObjectHandle ground,
                                                                const FoliageInstanceKey& key,
                                                                double threshold) noexcept {
    using Out = Result<FoliageGroundVerdict>;
    const Transform pose(Quatd(instance.rotation), Vec3d(instance.position), Vec3d(instance.scale));
    const Vec3d foot = cellPlace.TransformPoint(
        pose.TransformPoint(Vec3d(0.0, 0.0, -static_cast<double>(instance.zOffset))));
    const Vec3d up =
        cellPlace.TransformDirection(Quatd(instance.rotation).RotateVector(Vec3d(0.0, 0.0, 1.0)));
    // 문턱 안의 면만 묻는다. 길게 찾으면 바닥이 여러 층인 메시에서 위층에 먼저 닿는다.
    FoliageSurfaceQuery query;
    query.segment.start = foot + up * threshold;
    query.segment.end = foot - up * threshold;
    query.self = key;
    FoliageGroundVisitor sameGround(ground);
    auto traced = tracer.Trace(query, &sameGround);
    if (!traced) {
        return Out::Failure(traced.Error());
    }

    if (traced.Value()) {
        return Out::Success(FoliageGroundVerdict::Touches);
    }

    // 채우기는 충돌이 없는 메시에도 놓는다.
    auto mesh = MeshOf(ground);
    if (!mesh) {
        return Out::Failure(mesh.Error());
    }

    if (mesh.Value() == nullptr) {
        return Out::Success(FoliageGroundVerdict::Misses);
    }

    if (!mesh.Value()->isReadable) {
        return Out::Success(FoliageGroundVerdict::Unknown);
    }

    for (const Mat4d& toMesh : mesh.Value()->toMesh) {
        const Vec3d start = toMesh.TransformPoint(query.segment.start);
        const Vec3d along = toMesh.TransformPoint(query.segment.end) - start;
        if (mesh.Value()->search.ClosestHit(start, along).triangle != TriangleBvhNoTriangle) {
            return Out::Success(FoliageGroundVerdict::Touches);
        }
    }

    return Out::Success(FoliageGroundVerdict::Misses);
}

Result<const FoliageGroundMesh*>
FoliageInvalidSearch::State::MeshOf(ObjectHandle component) noexcept {
    using Out = Result<const FoliageGroundMesh*>;
    if (const UniquePtr<FoliageGroundMesh>* known = meshes.Find(component)) {
        return Out::Success(known->Get());
    }

    // null이면 정적 메시가 아닌 바닥이다. 광선의 답이 맞다.
    UniquePtr<FoliageGroundMesh> mesh;
    auto kind = tracer.KindOf(component);
    if (!kind) {
        return Out::Failure(kind.Error());
    }

    Array<FoliageMeshPlacement> placements(FoliageAllocator());
    auto listed = Result<void>::Failure(ErrorCode::TypeMismatch);
    if (kind.Value() == FoliageSurfaceKind::Mesh) {
        listed = ListFoliagePlacements(world, component, placements);
        if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(listed.Error());
        }
    }

    if (listed) {
        auto made = UniquePtr<FoliageGroundMesh>::TryMake(FoliageAllocator());
        if (!made) {
            return Out::Failure(made.Error());
        }

        mesh = Move(made.Value());
        FoliageMeshTriangles triangles;
        auto read = ReadFoliageMeshTriangles(world, component, FoliageMeshRead::Always, triangles);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(read.Error());
        }

        mesh->isReadable = read.IsOk();
        if (read) {
            if (auto built =
                    mesh->search.Build(triangles.positions.View(), triangles.indices.View());
                !built) {
                return Out::Failure(built.Error());
            }
        }

        for (const FoliageMeshPlacement& placement : placements) {
            auto toMesh = placement.toWorld.TryInverse();
            if (!toMesh) {
                continue;
            }

            if (auto pushed = mesh->toMesh.TryPushBack(toMesh.Value()); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }
    }

    const FoliageGroundMesh* answer = mesh.Get();
    auto added = meshes.Insert(component, Move(mesh));
    return added ? Out::Success(answer) : Out::Failure(added.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
