// 절차 메시 컴포넌트의 구간·경계·재질이다(Docs/Design/DynamicMesh 4.1·4.2절). 충돌은
// ProceduralMeshCollision.cpp에 있다.
#include "MeshInputChecks.h"
#include "ProceduralCollisionShape.h"
#include "ProceduralMeshLog.h"
#include "ProceduralSectionCopy.h"
#include "SolidShapeChecks.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralSectionBuild.h>
#include <World/World.h>

namespace rocks {
namespace {

// 쓸 수 없는 값의 번호들을 수 하나로 모을 때 곱한다.
constexpr uint64 ProblemMultiplier = 1099511628211ull;

bool HasFinitePositions(const ProceduralMeshSection& section) noexcept {
    for (const ProceduralMeshVertex& vertex : section.vertices) {
        if (!vertex.position.IsFinite()) {
            return false;
        }
    }

    return true;
}

// 그리기(DM4)를 더하기 전까지 프로세스에서 한 번 알린다. 빈 화면의 까닭을 찾게 한다.
void WarnNotDrawnOnce() noexcept {
    static uint32 reported = 0;
    if (platform::AtomicExchange(&reported, 1u) == 0) {
        Log::Warning(LogProceduralMesh,
                     "Procedural mesh components collide but are not drawn yet; use a static mesh "
                     "for geometry that must be visible");
    }
}

} // namespace

ProceduralMeshComponent::ProceduralMeshComponent(Allocator& allocator) noexcept
    : MeshComponent(allocator), sections_(allocator), collisionConvexes_(allocator),
      sectionStates_(allocator) {
}

Result<void> ProceduralMeshComponent::CreateMeshSection(int32 index,
                                                        const ProceduralMeshStreams& streams,
                                                        Span<const uint32> indices,
                                                        bool collisionEnabled) noexcept {
    if (auto checked = CheckSectionEdit(index); !checked) {
        return checked;
    }

    ProceduralMeshSection section(sections_.GetAllocator());
    usize droppedTriangles = 0;
    if (auto built = BuildProceduralSection(streams, indices, section, droppedTriangles); !built) {
        return built;
    }

    section.collisionEnabled = collisionEnabled;
    if (auto placed = PlaceSection(index, Move(section)); !placed) {
        return placed;
    }

    if (droppedTriangles != 0) {
        Log::Warning(
            LogProceduralMesh,
            "Procedural mesh component #{Slot} section {Section} dropped {Count} triangles "
            "that use a vertex twice",
            Handle().slot, index, droppedTriangles);
    }
    return Result<void>::Success();
}

Result<void>
ProceduralMeshComponent::UpdateMeshSection(int32 index,
                                           const ProceduralMeshStreams& streams) noexcept {
    if (auto checked = CheckSectionEdit(index); !checked) {
        return checked;
    }
    if (!HasSection(index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto at = static_cast<usize>(index);
    if (auto updated = UpdateProceduralSection(streams, sections_[at]); !updated) {
        return updated;
    }

    if (streams.positions.IsEmpty()) {
        CommitSections(CollisionChange::None);
        return Result<void>::Success();
    }

    const bool collided = IsCollisionSection(at);
    if (at < sectionStates_.Size()) {
        sectionStates_[at] = MeasureSection(sections_[at]);
    }

    const bool collides = IsCollisionSection(at);
    CommitSections(collided != collides ? CollisionChange::Shape
                   : collides           ? CollisionChange::Vertices
                                        : CollisionChange::None);
    return Result<void>::Success();
}

Result<void> ProceduralMeshComponent::ClearMeshSection(int32 index) noexcept {
    if (auto checked = CheckSectionEdit(index); !checked) {
        return checked;
    }
    if (!HasSection(index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return PlaceSection(index, ProceduralMeshSection(sections_.GetAllocator()));
}

Result<void> ProceduralMeshComponent::ClearAllMeshSections() noexcept {
    if (sections_.IsEmpty()) {
        return Result<void>::Success();
    }
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    bool collided = false;
    for (usize index = 0; index < sections_.Size(); ++index) {
        collided = collided || IsCollisionSection(index);
    }

    sections_.Clear();
    sectionStates_.Clear();
    CommitSections(collided ? CollisionChange::Shape : CollisionChange::None);
    return Result<void>::Success();
}

Result<void> ProceduralMeshComponent::SetMeshSectionVisible(int32 index, bool visible) noexcept {
    if (auto checked = CheckSectionEdit(index); !checked) {
        return checked;
    }
    if (!HasSection(index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ProceduralMeshSection& section = sections_[static_cast<usize>(index)];
    if (section.visible != visible) {
        section.visible = visible;
        CommitSections(CollisionChange::None);
    }
    return Result<void>::Success();
}

bool ProceduralMeshComponent::IsMeshSectionVisible(int32 index) const noexcept {
    return HasSection(index) && sections_[static_cast<usize>(index)].visible;
}

const ProceduralMeshSection* ProceduralMeshComponent::MeshSection(int32 index) const noexcept {
    return HasSection(index) ? &sections_[static_cast<usize>(index)] : nullptr;
}

Result<void>
ProceduralMeshComponent::SetMeshSection(int32 index,
                                        const ProceduralMeshSection& section) noexcept {
    if (auto checked = CheckSectionEdit(index); !checked) {
        return checked;
    }
    if (!HasFinitePositions(section) ||
        !detail::AreTriangleIndices(section.indices.View(), section.vertices.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ProceduralMeshSection copy(sections_.GetAllocator());
    if (auto copied = detail::CopyMeshSection(section, copy); !copied) {
        return copied;
    }
    return PlaceSection(index, Move(copy));
}

Result<void>
ProceduralMeshComponent::ReplaceContents(Array<ProceduralMeshSection>&& sections,
                                         Array<ProceduralCollisionConvex>&& convexes) noexcept {
    if (sections.Size() > static_cast<usize>(MaxMaterialSlots) ||
        convexes.Size() > MaxCollisionConvexes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }
    if (auto reserved = sectionStates_.TryEnsureCapacity(sections.Size()); !reserved) {
        return reserved;
    }

    sections_ = Move(sections);
    collisionConvexes_ = Move(convexes);
    // 자리를 앞에서 잡았으므로 실패하지 않는다.
    (void)MeasureSections();
    if (IsRegistered()) {
        WarnNotDrawnIfNeeded();
    }

    CommitSections(CollisionChange::Shape);
    if (auto notified = NotifyChanged<&ProceduralMeshComponent::collisionConvexes_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
    return Result<void>::Success();
}

void ProceduralMeshComponent::WarnNotDrawnIfNeeded() const noexcept {
    for (const SectionState& state : sectionStates_) {
        if (state.usable) {
            WarnNotDrawnOnce();
            return;
        }
    }
}

Result<void> ProceduralMeshComponent::CheckSectionEdit(int32 index) const noexcept {
    if (index < 0 || index >= MaxMaterialSlots) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    return CheckNotifyAccess();
}

bool ProceduralMeshComponent::HasSection(int32 index) const noexcept {
    return index >= 0 && static_cast<usize>(index) < sections_.Size();
}

bool ProceduralMeshComponent::IsSectionUsable(usize index) const noexcept {
    return index < sectionStates_.Size() && sectionStates_[index].usable;
}

ProceduralMeshComponent::SectionState
ProceduralMeshComponent::MeasureSection(const ProceduralMeshSection& section) noexcept {
    SectionState state;
    if (section.vertices.IsEmpty() || !HasFinitePositions(section) ||
        !detail::AreTriangleIndices(section.indices.View(), section.vertices.Size())) {
        return state;
    }

    state.usable = true;
    state.hasSurface = detail::HasSurface(section);
    state.low = section.vertices[0].position;
    state.high = state.low;
    for (const ProceduralMeshVertex& vertex : section.vertices) {
        const Vec3& position = vertex.position;
        state.low = Vec3(math::Min(state.low.x, position.x), math::Min(state.low.y, position.y),
                         math::Min(state.low.z, position.z));
        state.high = Vec3(math::Max(state.high.x, position.x), math::Max(state.high.y, position.y),
                          math::Max(state.high.z, position.z));
    }

    return state;
}

bool ProceduralMeshComponent::IsSectionBroken(usize index) const noexcept {
    const ProceduralMeshSection& section = sections_[index];
    return !IsSectionUsable(index) && (!section.vertices.IsEmpty() || !section.indices.IsEmpty());
}

uint64 ProceduralMeshComponent::FindProblems() const noexcept {
    uint64 problems = 0;
    const auto add = [&](uint64 value) noexcept {
        problems = problems * ProblemMultiplier + value + 1;
    };
    for (usize index = 0; index < sections_.Size(); ++index) {
        if (IsSectionBroken(index)) {
            add(index * 2);
        }
    }
    for (usize index = 0; index < collisionConvexes_.Size(); ++index) {
        if (!detail::IsSolidConvex(collisionConvexes_[index].points.View())) {
            add(index * 2 + 1);
        }
    }

    return problems;
}

Result<void> ProceduralMeshComponent::MeasureSections() noexcept {
    sectionStates_.Clear();
    if (auto resized = sectionStates_.TryResize(sections_.Size()); !resized) {
        return resized;
    }
    for (usize index = 0; index < sections_.Size(); ++index) {
        sectionStates_[index] = MeasureSection(sections_[index]);
    }

    // 편집할 때마다 같은 것을 되풀이해 알리지 않는다.
    const uint64 problems = FindProblems();
    const bool report = problems != reportedProblems_;
    reportedProblems_ = problems;
    for (usize index = 0; report && index < sections_.Size(); ++index) {
        if (IsSectionBroken(index)) {
            Log::Error(
                LogProceduralMesh,
                "Procedural mesh component #{Slot} section {Section} is ignored: its indices "
                "do not name three vertices per triangle or a position is not finite",
                Handle().slot, index);
        }
    }

    for (usize index = 0; report && index < collisionConvexes_.Size(); ++index) {
        if (!detail::IsSolidConvex(collisionConvexes_[index].points.View())) {
            Log::Error(LogProceduralMesh,
                       "Procedural mesh component #{Slot} collision convex {Convex} is ignored: it "
                       "needs from {Minimum} to {Maximum} finite points that are not all on one "
                       "plane",
                       Handle().slot, index, detail::MinConvexPoints, detail::MaxConvexPoints);
        }
    }

    return Result<void>::Success();
}

Result<void> ProceduralMeshComponent::PlaceSection(int32 index,
                                                   ProceduralMeshSection&& section) noexcept {
    const auto at = static_cast<usize>(index);
    const usize count = math::Max(sections_.Size(), at + 1);
    if (auto reserved = sections_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }
    if (auto resized = sectionStates_.TryResize(count); !resized) {
        return resized;
    }

    while (sections_.Size() < count) {
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)sections_.TryPushBack(ProceduralMeshSection(sections_.GetAllocator()));
    }

    const bool collided = IsCollisionSection(at);
    sections_[at] = Move(section);
    sectionStates_[at] = MeasureSection(sections_[at]);
    if (IsRegistered() && IsSectionUsable(at)) {
        WarnNotDrawnOnce();
    }

    CommitSections(collided || IsCollisionSection(at) ? CollisionChange::Shape
                                                      : CollisionChange::None);
    return Result<void>::Success();
}

void ProceduralMeshComponent::CommitSections(CollisionChange collision) noexcept {
    ++contentRevision_;
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
    // 알림을 받은 코드가 광선을 쏴도 새 형상에 맞도록 충돌을 먼저 바꾼다.
    if (collision == CollisionChange::Shape) {
        RefreshCollision();
    } else if (collision == CollisionChange::Vertices) {
        MoveCollisionVertices();
    }

    if (auto notified = NotifyChanged<&ProceduralMeshComponent::sections_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
}

bool ProceduralMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    local = ComponentBounds{};
    bool found = false;
    Vec3d low;
    Vec3d high;
    for (const SectionState& state : sectionStates_) {
        if (!state.usable) {
            continue;
        }

        const Vec3d sectionLow(state.low);
        const Vec3d sectionHigh(state.high);
        low = found ? Vec3d(math::Min(low.x, sectionLow.x), math::Min(low.y, sectionLow.y),
                            math::Min(low.z, sectionLow.z))
                    : sectionLow;
        high = found ? Vec3d(math::Max(high.x, sectionHigh.x), math::Max(high.y, sectionHigh.y),
                             math::Max(high.z, sectionHigh.z))
                     : sectionHigh;
        found = true;
    }

    // boundsScale은 UE처럼 크기에만 곱한다.
    local.origin = (low + high) * 0.5;
    local.boxExtent = (high - low) * (0.5 * static_cast<double>(boundsScale_));
    local.sphereRadius = local.boxExtent.Length();
    return true;
}

BodyMaterial ProceduralMeshComponent::FallbackBodyMaterial() const noexcept {
    const BodyMaterial* material = OverrideSlotBodyMaterial(0);
    return material != nullptr ? *material : BodyMaterial{};
}

Result<void> ProceduralMeshComponent::OnRegister() noexcept {
    // 읽어 온 값은 함수를 거치지 않는다. 물리 상태를 만들기 전에 검사한다.
    if (auto measured = MeasureSections(); !measured) {
        return measured;
    }

    DropCollisionShape();
    bodyShapeStale_ = false;
    vertexMoveFailed_ = false;
    InvalidateBounds();
    WarnNotDrawnIfNeeded();
    return MeshComponent::OnRegister();
}

void ProceduralMeshComponent::OnUnregister() noexcept {
    DropCollisionShape();
    MeshComponent::OnUnregister();
    // 물리 상태를 지우는 동안 겹침 이벤트를 받은 코드가 메시를 바꾸면 작업을 다시 부탁할 수 있다.
    DropCollisionShape();
}

void ProceduralMeshComponent::OnConvexesAssigned() noexcept {
    ++contentRevision_;
    DropCollisionShape();
    OnPhysicsFieldAssigned();
}

void ProceduralMeshComponent::OnComplexAsSimpleAssigned() noexcept {
    // setter가 부르면 setter가 스스로 다시 만든다.
    if (DeferEditEffect(EditEffect::Rebuild)) {
        DropCollisionShape();
    }
}

void ProceduralMeshComponent::OnAsyncCookingAssigned() noexcept {
    // setter가 부르면 setter가 스스로 다시 만든다. 쥔 것을 남기면 알림을 받은 코드의 편집이 그것을
    // 쓴다.
    if (ConsumeEditEffectHold(EditEffect::Rebuild) || useAsyncCooking_ || !IsCollisionPending()) {
        return;
    }

    DropCollisionShape();
    (void)DeferEditEffect(EditEffect::Rebuild);
}

void ProceduralMeshComponent::OnSectionsAssigned() noexcept {
    ++contentRevision_;
    // 앞 구간의 요약으로 새 구간을 읽지 않게 한다.
    sectionStates_.Clear();
    DropCollisionShape();
    DeferEditEffect(EditEffect::Rebuild);
}

void ProceduralMeshComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        if (auto measured = MeasureSections(); !measured) {
            Log::Error(LogProceduralMesh,
                       "Procedural mesh component #{Slot} could not measure its edited sections "
                       "({Error}); they are ignored",
                       Handle().slot, ErrorCodeName(measured.Error()));
        }

        // 편집과 되돌리기는 작업을 기다리지 않고 바로 만든다.
        DropCollisionShape();
        bodyShapeStale_ = false;
        vertexMoveFailed_ = false;
        InvalidateBounds();
        MarkRenderStateDirtyIfPresent();
    }

    // 기반이 body를 새 형상으로 다시 만든다.
    MeshComponent::ApplyEditEffects(effects);
}

} // namespace rocks
