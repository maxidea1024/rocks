// 편집 메시 컴포넌트의 편집, 저장 값, 경계, 머티리얼이다(Docs/Design/DynamicMesh 6.2·6.3절).
// 그리기는 DynamicMeshComponentDrawing.cpp, 충돌은 DynamicMeshComponentCollision.cpp에 있다.
#include "DynamicMeshBlocks.h"
#include "DynamicMeshDrawing.h"
#include "DynamicMeshLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/MeshTransform.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <World/World.h>

namespace rocks {
#if ROCKS_WITH_EDITOR_DATA
namespace {

usize StoredMeshBytes(Span<const DynamicMeshBlock> blocks) noexcept {
    usize total = 0;
    for (const DynamicMeshBlock& block : blocks) {
        total += block.bytes.Size();
    }

    return total;
}

} // namespace
#endif

DynamicMeshComponent::DynamicMeshComponent(Allocator& allocator) noexcept
    : RuntimeCollisionMeshComponent(allocator), blocks_(allocator), simpleCollision_(allocator),
      mesh_(allocator) {
}

DynamicMeshComponent::~DynamicMeshComponent() noexcept = default;

const DynamicMesh& DynamicMeshComponent::GetMesh() const noexcept {
    // 편집 중에는 내준 메시가 지금 값이다.
    if (meshStale_ && !editing_) {
        // 실패는 ReadStorage가 알린다.
        (void)ReadStorage();
    }

    return mesh_;
}

Result<void> DynamicMeshComponent::SetMesh(DynamicMesh&& mesh) noexcept {
    return EditMesh([&](DynamicMesh& target) noexcept -> Result<void> {
        if (&mesh.GetAllocator() != &target.GetAllocator()) {
            return target.CopyFrom(mesh);
        }

        target = Move(mesh);
        return Result<void>::Success();
    });
}

Result<void> DynamicMeshComponent::SetStoresMesh(bool stores) noexcept {
    if (stores == storesMesh_) {
        return Result<void>::Success();
    }

    // 저장 값이 mesh_보다 새것이면 먼저 읽는다.
    if (auto begun = BeginEdit(); !begun) {
        return begun;
    }

    editing_ = false;
    storesMesh_ = stores;
    if (stores) {
        StoreEditedMesh();
    } else {
        blocks_.Reset();
        storageStale_ = false;
        writeFailed_ = false;
    }

    if (auto notified = NotifyChanged<&DynamicMeshComponent::blocks_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }

    return Result<void>::Success();
}

Result<void> DynamicMeshComponent::ApplyChange(const MeshChange& change) noexcept {
    return EditMesh([&](DynamicMesh& mesh) noexcept { return change.Apply(mesh); });
}

Result<void> DynamicMeshComponent::RevertChange(const MeshChange& change) noexcept {
    return EditMesh([&](DynamicMesh& mesh) noexcept { return change.Revert(mesh); });
}

Result<void> DynamicMeshComponent::TransformMesh(const Transform& transform) noexcept {
    return EditMesh(
        [&](DynamicMesh& mesh) noexcept { return rocks::TransformMesh(mesh, transform); });
}

Result<void> DynamicMeshComponent::InverseTransformMesh(const Transform& transform) noexcept {
    return EditMesh(
        [&](DynamicMesh& mesh) noexcept { return rocks::InverseTransformMesh(mesh, transform); });
}

Result<void> DynamicMeshComponent::BeginEdit() noexcept {
    // 그리는 중에 부른 함수가 메시를 바꾸면 만들던 정점이 어긋난다.
    if (editing_ || preparingDrawing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    if (meshStale_) {
        // 깨진 값이면 빈 메시부터 고친다. 메모리가 모자라 읽지 못한 값은 덮어쓰지 않는다.
        if (auto read = ReadStorage(); !read && meshStale_) {
            return read;
        }
    }

    editing_ = true;
    editShapeVersion_ = mesh_.ShapeVersion();
    editTopologyVersion_ = mesh_.TopologyVersion();
    editAttributeVersion_ = mesh_.AttributeVersion();
    return Result<void>::Success();
}

void DynamicMeshComponent::FinishEdit() noexcept {
    editing_ = false;
    // 앞서 메모리가 모자라 비어 보이던 메시를 이제 읽었으면 모두 바뀐 것이다.
    const bool relinked = readRecovered_ || mesh_.TopologyVersion() != editTopologyVersion_;
    readRecovered_ = false;
    const bool moved = relinked || mesh_.ShapeVersion() != editShapeVersion_;
    if (!moved && mesh_.AttributeVersion() == editAttributeVersion_) {
        if (storageStale_) {
            StoreEditedMesh();
        }

        return;
    }

    // edit 안에서 누가 필드에 넣은 값보다 고친 메시가 나중이다.
    meshStale_ = false;
    readError_ = ErrorCode::None;
    NoteMeshChanged();
    if (storesMesh_) {
        StoreEditedMesh();
    }

    if (moved) {
        InvalidateBounds();
    }

    UpdateDrawing();
    NoteCollisionChange(relinked ? CollisionDue::Topology
                        : moved  ? CollisionDue::Positions
                                 : CollisionDue::Attributes);
    if (!storesMesh_) {
        return;
    }

    if (auto notified = NotifyChanged<&DynamicMeshComponent::blocks_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
}

Result<void> DynamicMeshComponent::ReadStorage() const noexcept {
    auto read = detail::ReadMeshBlocks(blocks_.View(), mesh_);
    if (read) {
        meshStale_ = false;
        readRecovered_ = readRecovered_ || readError_ != ErrorCode::None;
        readError_ = ErrorCode::None;
        return read;
    }

    // 앞 메시를 지금 값으로 내주지 않는다.
    mesh_ = DynamicMesh(blocks_.GetAllocator());
    // 깨진 byte는 다시 읽어도 같다.
    meshStale_ = read.Error() == ErrorCode::OutOfMemory;
    const bool reported = readError_ != ErrorCode::None;
    readError_ = read.Error();
    if (!reported) {
        Log::Error(LogDynamicMesh,
                   "Dynamic mesh component #{Slot} could not read its stored mesh ({Error}); it is "
                   "treated as empty",
                   Handle().slot, ErrorCodeName(read.Error()));
    }

    return read;
}

void DynamicMeshComponent::StoreEditedMesh() noexcept {
    const auto written = WriteStorage();
    if (written || writeFailed_) {
        return;
    }

    writeFailed_ = true;
    Log::Error(LogDynamicMesh,
               "Dynamic mesh component #{Slot} could not store its edited mesh ({Error}); the next "
               "edit or level save tries again. If the mesh has many removed elements, compact it",
               Handle().slot, ErrorCodeName(written.Error()));
}

Result<void> DynamicMeshComponent::WriteStorage() noexcept {
    auto written = detail::WriteMeshBlocks(mesh_, blocks_);
    storageStale_ = !written;
    if (written) {
        writeFailed_ = false;
    }

    return written;
}

void DynamicMeshComponent::NoteMeshChanged() noexcept {
    ++contentRevision_;
    summaryKnown_ = false;
}

const DynamicMeshComponent::Summary& DynamicMeshComponent::MeshSummary() const noexcept {
    if (!summaryKnown_) {
        const DynamicMesh& mesh = GetMesh();
        const MeshTriangleLayer* const materials = mesh.Attributes().MaterialIds();
        summary_.bounds = mesh.VertexCount() == 0 ? Box<double>() : mesh.Bounds();
        summary_.usedMaterials = mesh.TriangleCount() == 0 ? 0 : 1;
        if (materials != nullptr) {
            for (const uint32 triangle : mesh.Triangles()) {
                summary_.usedMaterials =
                    math::Max(summary_.usedMaterials, usize{materials->Get(triangle)} + 1);
            }
        }

        // 메모리가 모자라 읽지 못한 메시는 다음에 다시 센다.
        summaryKnown_ = !meshStale_;
    }

    return summary_;
}

usize DynamicMeshComponent::NumMaterials() const noexcept {
    return math::Max(NumOverrideMaterials(),
                     math::Min(MeshSummary().usedMaterials, static_cast<usize>(MaxMaterialSlots)));
}

Result<void> DynamicMeshComponent::ConfigureMaterials(
    Span<const SoftObjectRef<MaterialBase>> materials) noexcept {
    if (materials.Size() > static_cast<usize>(MaxMaterialSlots)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < materials.Size(); ++slot) {
        if (auto set = SetMaterial(static_cast<int32>(slot), materials[slot]); !set) {
            return set;
        }
    }

    return TruncateOverrideMaterials(materials.Size());
}

Result<void> DynamicMeshComponent::FitMaterialSlots() noexcept {
    // 읽지 못해 빈 메시를 기준으로 슬롯을 없애지 않는다.
    (void)GetMesh();
    if (readError_ != ErrorCode::None) {
        return Result<void>::Failure(readError_);
    }

    return TruncateOverrideMaterials(math::Max(MeshSummary().usedMaterials, usize{1}));
}

bool DynamicMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    const Box<double>& bounds = MeshSummary().bounds;
    local = ComponentBounds{};
    local.origin = bounds.Center();
    // boundsScale은 UE처럼 크기에만 곱한다.
    local.boxExtent = bounds.HalfExtents() * static_cast<double>(boundsScale_);
    local.sphereRadius = local.boxExtent.Length();
    return true;
}

Result<void> DynamicMeshComponent::OnRegister() noexcept {
    // 등록 밖에서 바뀐 값을 그린다. body도 지금 값으로 만든다.
    drawStale_ = true;
    collisionDue_ = CollisionDue::None;
    InvalidateBounds();
    return RuntimeCollisionMeshComponent::OnRegister();
}

void DynamicMeshComponent::OnUnregister() noexcept {
    RuntimeCollisionMeshComponent::OnUnregister();
    drawing_.Reset();
}

void DynamicMeshComponent::OnMeshAssigned() noexcept {
    meshStale_ = true;
    storageStale_ = false;
    readError_ = ErrorCode::None;
    readRecovered_ = false;
    writeFailed_ = false;
    NoteMeshChanged();
    drawStale_ = true;
    DropCollisionShape();
    (void)DeferEditEffect(EditEffect::Rebuild);
}

void DynamicMeshComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        InvalidateBounds();
        RebuildDrawing();
        // 기반이 body를 지금 값으로 다시 만든다.
        collisionDue_ = CollisionDue::None;
    }

    RuntimeCollisionMeshComponent::ApplyEditEffects(effects);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> DynamicMeshComponent::OnLevelSaving() noexcept {
    if (storageStale_) {
        if (auto written = WriteStorage(); !written) {
            return written;
        }
    }

    if (const usize bytes = StoredMeshBytes(blocks_.View()); bytes > detail::MaxLevelMeshBytes) {
        Log::Error(LogDynamicMesh,
                   "Dynamic mesh component #{Slot} is too large for a level: its mesh takes "
                   "{Bytes} bytes and the limit is {Limit}. Convert it to a static mesh asset",
                   Handle().slot, static_cast<uint64>(bytes),
                   static_cast<uint64>(detail::MaxLevelMeshBytes));
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return RuntimeCollisionMeshComponent::OnLevelSaving();
}
#endif

} // namespace rocks
