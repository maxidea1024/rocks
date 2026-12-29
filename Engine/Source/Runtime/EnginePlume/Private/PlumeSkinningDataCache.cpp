#include "PlumeSkinningDataCache.h"

#include "EnginePlumeLog.h"

#include <AnimationRuntime/SkinVertexCpu.h>
#include <AnimationRuntime/SkinningMatrices.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

// 공유 skinning 항목 목록이다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.5절 — UE FSkeletalMeshSkinningData RegisterUser 333·UnregisterUser 429·Tick 554,
// FNDI_SkeletalMesh_GeneratedData::Tick 664).
namespace rocks {

namespace {

// 컴포넌트 pose 읽기의 결과다.
enum class PoseRead : uint8 {
    Read,
    // 컴포넌트가 없거나 로드 사본이 항목 사본과 다르다(메시 교체 직후·사본 해제).
    Mismatch,
    // 뼈 길이가 뼈 목록과 다르다.
    Length,
};

// 컴포넌트의 component 공간 뼈 값을 componentSpace[side]에 복사한다(9.21.5절 tick 1·2·4). 길이는
// 항목을 만들 때 뼈 수로 잡았다.
PoseRead ReadPose(World& world, PlumeSkinningData& data, uint32 side) noexcept {
    PoseRead result = PoseRead::Mismatch;
    (void)world.With<SkinnedMeshComponent>(
        data.component, [&](SkinnedMeshComponent& component) noexcept {
            const SharedPtr<const SkinnedMeshShared>& copy = component.LoadedSkinnedMeshShared();
            if (copy.Get() != data.mesh.Get() || copy->generation != data.meshGeneration) {
                return;
            }

            const Span<const Transform3f> pose = component.ComponentSpaceTransforms();
            Array<Transform3f>& out = data.componentSpace[side];
            if (pose.Size() != out.Size()) {
                result = PoseRead::Length;
                return;
            }

            for (usize bone = 0; bone < pose.Size(); ++bone) {
                out[bone] = pose[bone];
            }

            result = PoseRead::Read;
        });
    return result;
}

template <class T>
void CopySide(Array<T> (&sides)[2], uint32 from) noexcept {
    const Array<T>& source = sides[from];
    Array<T>& target = sides[from ^ 1u];
    ROCKS_ASSERT(source.Size() == target.Size());
    for (usize index = 0; index < source.Size(); ++index) {
        target[index] = source[index];
    }
}

// LOD l의 행렬을 side 쪽 뼈 값으로 센다(사용자가 있을 때 — 길이는 등록이 잡았다).
void ComputeMatrices(PlumeSkinningData& data, usize l, uint32 side) noexcept {
    PlumeSkinningLod& lod = data.lods[l];
    ComputeSkinningMatrices(data.mesh->bones, data.componentSpace[side].View(),
                            data.mesh->inverseBindMatrices.View(),
                            data.mesh->lods[l].boneMap.View(), {}, lod.matrices[side].View());
}

// PreSkin LOD의 정점 전부를 side 쪽 행렬로 스키닝한다(9.21.7절 CPU skinning). World 호스트에 작업
// scheduler가 없어(VM도 한 스레드) 차례로 한다(24.160절).
void SkinLod(PlumeSkinningLod& lod, uint32 side) noexcept {
    const SkinnedMeshLodVertices& vertices = *lod.vertices;
    const Span<const SkinningMatrix> matrices = lod.matrices[side].View();
    PlumeSkinnedLod& out = lod.preSkinned;
    for (uint32 vertex = 0; vertex < vertices.VertexCount(); ++vertex) {
        out.positions[side][vertex] = SkinVertexPositionCpu(vertices, vertex, matrices);
        SkinVertexBasisCpu(vertices, vertex, matrices, out.tangentX[side][vertex],
                           out.tangentY[side][vertex], out.tangentZ[side][vertex]);
    }
}

void KeepPreSkin(PlumeSkinningLod& lod, uint32 side) noexcept {
    CopySide(lod.preSkinned.positions, side);
    CopySide(lod.preSkinned.tangentX, side);
    CopySide(lod.preSkinned.tangentY, side);
    CopySide(lod.preSkinned.tangentZ, side);
}

// 지금 쪽 뼈 값으로 사용자가 있는 LOD의 행렬·PreSkin을 다시 센다. 이어지지 않으면(continued 거짓)
// 이전 = 지금이다.
void Advance(PlumeSkinningData& data, bool continued) noexcept {
    const uint32 side = data.current;
    for (usize l = 0; l < data.lods.Size(); ++l) {
        PlumeSkinningLod& lod = data.lods[l];
        if (lod.matrixUsers == 0) {
            continue;
        }

        ComputeMatrices(data, l, side);
        if (lod.preSkinUsers != 0 && lod.vertices.HasValue()) {
            SkinLod(lod, side);
        }

        if (!continued) {
            CopySide(lod.matrices, side);
            if (lod.preSkinUsers != 0) {
                KeepPreSkin(lod, side);
            }
        }
    }

    if (!continued) {
        CopySide(data.componentSpace, side);
    }

    data.valid = true;
}

template <class T>
Result<void> SizeSides(Array<T> (&sides)[2], usize count) noexcept {
    for (Array<T>& side : sides) {
        if (auto sized = side.TryResize(count); !sized) {
            sides[0].Clear();
            sides[1].Clear();
            return sized;
        }
    }

    return Result<void>::Success();
}

void ClearPreSkin(PlumeSkinningLod& lod) noexcept {
    lod.vertices.Reset();
    lod.lease = AssetLease{};
    for (uint32 side = 0; side < 2; ++side) {
        lod.preSkinned.positions[side].Clear();
        lod.preSkinned.tangentX[side].Clear();
        lod.preSkinned.tangentY[side].Clear();
        lod.preSkinned.tangentZ[side].Clear();
    }
}

// PreSkin 정점 소스를 열고, 첫 PreSkin 사용자면 배열도 잡는다(9.21.5절 등록 2).
Result<void> OpenPreSkin(PlumeSkinningLod& lod, const PlumeSkinningRequest& request) noexcept {
    auto lease = request.manager->DuplicateLease(*request.lease);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const usize count = request.vertices->VertexCount();
    PlumeSkinnedLod& out = lod.preSkinned;
    if (lod.preSkinUsers != 0) {
        // 회수 뒤 다시 열기: 남은 사용자가 배열을 읽으므로 크기를 다시 잡지 않는다(같은 LOD라
        // 같다).
        ROCKS_ASSERT(out.positions[0].Size() == count);
        lod.lease = Move(lease.Value());
        lod.vertices.Emplace(*request.vertices);
        return Result<void>::Success();
    }

    Result<void> sized = SizeSides(out.positions, count);
    if (sized) {
        sized = SizeSides(out.tangentX, count);
    }

    if (sized) {
        sized = SizeSides(out.tangentY, count);
    }

    if (sized) {
        sized = SizeSides(out.tangentZ, count);
    }

    if (!sized) {
        ClearPreSkin(lod);
        return sized;
    }

    lod.lease = Move(lease.Value());
    lod.vertices.Emplace(*request.vertices);
    return Result<void>::Success();
}

} // namespace

PlumeSkinningDataCache::PlumeSkinningDataCache(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<SharedPtr<PlumeSkinningData>>
PlumeSkinningDataCache::Acquire(ObjectHandle component,
                                const SharedPtr<const SkinnedMeshShared>& copy) noexcept {
    using DataResult = Result<SharedPtr<PlumeSkinningData>>;
    ROCKS_ASSERT(copy);
    for (const WeakPtr<PlumeSkinningData>& weak : entries_) {
        SharedPtr<PlumeSkinningData> locked = weak.Lock();
        if (locked && locked->component == component && locked->mesh.Get() == copy.Get()) {
            return DataResult::Success(Move(locked));
        }
    }

    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return DataResult::Failure(reserved.Error());
    }

    auto made = SharedPtr<PlumeSkinningData>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return DataResult::Failure(made.Error());
    }

    PlumeSkinningData& data = *made.Value();
    data.component = component;
    data.mesh = copy;
    data.meshGeneration = copy->generation;
    if (auto sized = SizeSides(data.componentSpace, copy->bones.BoneCount()); !sized) {
        return DataResult::Failure(sized.Error());
    }

    if (auto reserved = data.lods.TryReserve(copy->lods.Size()); !reserved) {
        return DataResult::Failure(reserved.Error());
    }

    for (usize l = 0; l < copy->lods.Size(); ++l) {
        // 용량을 잡았으므로 실패하지 않는다.
        (void)data.lods.TryEmplaceBack(*allocator_);
    }

    // 용량을 잡았으므로 실패하지 않는다.
    (void)entries_.TryPushBack(WeakPtr<PlumeSkinningData>(made.Value()));
    return DataResult::Success(Move(made.Value()));
}

Result<bool> PlumeSkinningDataCache::Register(World& world, PlumeSkinningData& data,
                                              const PlumeSkinningRequest& request,
                                              PlumeSkinningUsage& usage) noexcept {
    usage = PlumeSkinningUsage{};
    // 1. 뼈 값 채우기(새 항목이거나 tick을 건너뛴 뒤).
    if (!data.valid) {
        if (ReadPose(world, data, data.current) != PoseRead::Read) {
            return Result<bool>::Success(false);
        }

        Advance(data, false);
    }

    if (request.lod < 0) {
        return Result<bool>::Success(true);
    }

    // 2·3. 사용자 셈(크기는 등록 때만 잡는다 — tick은 할당하지 않는다).
    const usize l = static_cast<usize>(request.lod);
    ROCKS_ASSERT(l < data.lods.Size());
    PlumeSkinningLod& lod = data.lods[l];
    const bool newMatrices = lod.matrixUsers == 0;
    if (newMatrices) {
        if (auto sized = SizeSides(lod.matrices, data.mesh->lods[l].boneMap.Size()); !sized) {
            return Result<bool>::Failure(sized.Error());
        }

        ComputeMatrices(data, l, data.current);
        CopySide(lod.matrices, data.current);
    }

    // 정점 창이 없으면 연다: 첫 PreSkin 사용자이거나, lease 회수로 창을 놓은 뒤 새 사용자가 올 때다
    // (배열은 남은 사용자가 읽으므로 그대로 두고 창만 다시 연다).
    if (request.preSkin && !lod.vertices.HasValue()) {
        ROCKS_ASSERT(request.vertices != nullptr && request.lease != nullptr &&
                     request.manager != nullptr);
        ROCKS_ASSERT(request.vertices->BoneMap().Size() == data.mesh->lods[l].boneMap.Size());
        if (auto opened = OpenPreSkin(lod, request); !opened) {
            if (newMatrices) {
                lod.matrices[0].Clear();
                lod.matrices[1].Clear();
            }

            return Result<bool>::Failure(opened.Error());
        }

        SkinLod(lod, data.current);
        KeepPreSkin(lod, data.current);
    }

    ++lod.matrixUsers;
    usage.lod = request.lod;
    usage.matrix = true;
    if (request.preSkin) {
        ++lod.preSkinUsers;
        usage.preSkin = true;
    }

    return Result<bool>::Success(true);
}

void PlumeSkinningDataCache::Unregister(PlumeSkinningData& data,
                                        PlumeSkinningUsage& usage) noexcept {
    if (usage.lod >= 0 && static_cast<usize>(usage.lod) < data.lods.Size()) {
        PlumeSkinningLod& lod = data.lods[static_cast<usize>(usage.lod)];
        if (usage.preSkin) {
            ROCKS_ASSERT(lod.preSkinUsers > 0);
            if (--lod.preSkinUsers == 0) {
                ClearPreSkin(lod);
            }
        }

        if (usage.matrix) {
            ROCKS_ASSERT(lod.matrixUsers > 0);
            if (--lod.matrixUsers == 0) {
                lod.matrices[0].Clear();
                lod.matrices[1].Clear();
            }
        }
    }

    usage = PlumeSkinningUsage{};
}

void PlumeSkinningDataCache::TickEntry(World& world, PlumeSkinningData& data,
                                       uint64 frame) noexcept {
    if (data.tickedFrame == frame) {
        return;
    }

    data.tickedFrame = frame;
    // 3. 회수된 lease는 상주를 붙잡지 않는다 — 그 LOD 정점 창을 놓는다(배열은 그대로).
    for (PlumeSkinningLod& lod : data.lods) {
        if (lod.vertices.HasValue() && !lod.lease.IsValid()) {
            lod.vertices.Reset();
            lod.lease = AssetLease{};
        }
    }

    // 1·2·4. 다음 쪽에 읽고 맞으면 바꾼다(건너뛰면 값은 그대로 — 옛 값, 길이 유지).
    const uint32 next = data.current ^ 1u;
    const PoseRead read = ReadPose(world, data, next);
    if (read != PoseRead::Read) {
        if (read == PoseRead::Length && !data.warnedLength) {
            data.warnedLength = true;
            Log::Warning(LogEnginePlume,
                         "Plume port SkeletalMeshPort could not read the pose of component "
                         "#{Component}; keeping the previous pose",
                         data.component.slot);
        }

        data.valid = false;
        return;
    }

    const bool continued = data.valid;
    data.current = next;
    Advance(data, continued);
}

void PlumeSkinningDataCache::TickEntriesInPhase(World& world, uint32 phase, uint64 frame) noexcept {
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (!entries_[index].IsExpired()) {
            if (kept != index) {
                entries_[kept] = Move(entries_[index]);
            }

            ++kept;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)entries_.TryResize(kept);

    for (usize index = 0; index < entries_.Size(); ++index) {
        SharedPtr<PlumeSkinningData> data = entries_[index].Lock();
        if (!data || data->tickedFrame == frame) {
            continue;
        }

        if (phase >= PlumePreRenderPhase || EntryPhase(world, data->component) <= phase) {
            TickEntry(world, *data, frame);
        }
    }
}

uint32 PlumeSkinningDataCache::EntryPhase(World& world, ObjectHandle component) noexcept {
    TickPhase prerequisite = TickPhase::PrePhysics;
    auto read = world.With<Component>(component, [&prerequisite](Component& value) noexcept {
        const TickSettings& settings = value.GetTickSettings();
        prerequisite = settings.phase;
        if (settings.lateTick &&
            static_cast<uint32>(TickPhase::LateUpdate) > static_cast<uint32>(prerequisite)) {
            prerequisite = TickPhase::LateUpdate;
        }
    });
    if (!read) {
        return PlumePreRenderPhase;
    }

    // physics 섞기는 pose 마무리를 EndPhysics로 미룬다(UE bBlendPhysics — 9.21.5절).
    auto blending =
        world.With<SkeletalMeshComponent>(component, [](SkeletalMeshComponent& mesh) noexcept {
            return mesh.IsPhysicsBlendingEnabled();
        });
    if (blending && blending.Value() &&
        static_cast<uint32>(TickPhase::Physics) > static_cast<uint32>(prerequisite)) {
        prerequisite = TickPhase::Physics;
    }

    return PlumeNextPhaseAfter(prerequisite);
}

void PlumeSkinningDataCache::Clear() noexcept {
    entries_.Clear();
}

usize PlumeSkinningDataCache::LiveCount() const noexcept {
    usize count = 0;
    for (const WeakPtr<PlumeSkinningData>& weak : entries_) {
        count += weak.IsExpired() ? 0 : 1;
    }

    return count;
}

} // namespace rocks
