// 절차 메시 컴포넌트의 그리기다(Docs/Design/DynamicMesh 4.4절 DM4c).
#include "ProceduralDrawVertices.h"
#include "ProceduralMeshLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <World/World.h>

namespace rocks {
namespace {

constexpr usize DrawTriangleIndices = 3;

// UE 절차 메시의 Wireframe 색이다(선형).
constexpr LinearColor ProceduralWireframeColor{0.0f, 0.5f, 1.0f, 1.0f};

} // namespace

SharedPtr<SceneMesh> ProceduralMeshComponent::RuntimeMesh() const noexcept {
    return drawMesh_;
}

Color ProceduralMeshComponent::WireframeColorForSceneProxy() const noexcept {
    return ProceduralWireframeColor.ToSRGB();
}

bool ProceduralMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || RuntimeCollisionMeshComponent::WantsSystemState(kind);
}

void ProceduralMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind == SystemStateKind::Render) {
        DestroyRenderPrimitive();
    } else {
        RuntimeCollisionMeshComponent::DestroySystemState(kind);
    }
}

Result<void> ProceduralMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    return kind == SystemStateKind::Render ? CreateRenderState()
                                           : RuntimeCollisionMeshComponent::CreateSystemState(kind);
}

Result<void> ProceduralMeshComponent::CreateRenderState() noexcept {
    if (!WantsRenderPrimitive()) {
        // 장면이 없거나 숨었다. 다시 그릴 때 지금 값으로 만든다.
        drawMesh_.Reset();
    } else if (!drawMesh_ || drawMeshStale_) {
        BuildDrawMesh();
    }

    return CreateRenderPrimitive(static_cast<bool>(drawMesh_));
}

bool ProceduralMeshComponent::IsDrawnSection(usize index) const noexcept {
    return IsSectionUsable(index) && !sections_[index].indices.IsEmpty();
}

void ProceduralMeshComponent::BuildDrawMesh() noexcept {
    drawMeshStale_ = false;
    auto made = MakeDrawMesh();
    if (made) {
        drawMesh_ = Move(made.Value());
        drawMeshFailed_ = false;
        return;
    }

    // 앞 메시는 지금 구간과 다르다. 옛 모양을 그리지 않는다.
    drawMesh_.Reset();
    if (!drawMeshFailed_) {
        drawMeshFailed_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Error(LogProceduralMesh,
                   "Procedural mesh component #{Slot} is not drawn: its render mesh could not be "
                   "built ({Error}). Changing its sections tries again",
                   Handle().slot, ErrorCodeName(made.Error()));
    }
}

Result<SharedPtr<SceneMesh>> ProceduralMeshComponent::MakeDrawMesh() noexcept {
    using Made = Result<SharedPtr<SceneMesh>>;
    usize vertexCount = 0;
    usize indexCount = 0;
    for (usize index = 0; index < sections_.Size(); ++index) {
        if (IsDrawnSection(index)) {
            vertexCount += sections_[index].vertices.Size();
            indexCount += sections_[index].indices.Size();
        }
    }

    if (indexCount == 0) {
        return Made::Success(nullptr);
    }
    if (vertexCount > NumericLimits<uint32>::Max() || indexCount > NumericLimits<uint32>::Max()) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = sections_.GetAllocator();
    detail::ProceduralDrawVertices drawn(allocator);
    Array<uint32> indices(allocator);
    Array<SceneMeshSection> parts(allocator);
    if (auto reserved = drawn.Reserve(vertexCount); !reserved) {
        return Made::Failure(reserved.Error());
    }
    if (auto reserved = indices.TryReserve(indexCount); !reserved) {
        return Made::Failure(reserved.Error());
    }
    if (auto reserved = parts.TryReserve(sections_.Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    // 자리를 모두 앞에서 잡았으므로 아래의 추가는 실패하지 않는다.
    for (usize index = 0; index < sections_.Size(); ++index) {
        // 그리지 않는 구간도 빈 구간으로 넣는다. 구간 번호가 머티리얼 슬롯이다.
        SceneMeshSection part{static_cast<uint32>(indices.Size()), 0};
        if (IsDrawnSection(index)) {
            const ProceduralMeshSection& section = sections_[index];
            const auto firstVertex = static_cast<uint32>(drawn.Vertices().Size());
            drawn.Append(section);
            for (const uint32 vertex : section.indices) {
                (void)indices.TryPushBack(firstVertex + vertex);
            }

            part.triangleCount = static_cast<uint32>(section.indices.Size() / DrawTriangleIndices);
        }

        (void)parts.TryPushBack(part);
    }

    SceneMeshDesc desc;
    desc.vertices = drawn.Vertices();
    for (usize channel = 0; channel < SceneMeshDesc::MaxExtraUvs; ++channel) {
        desc.extraUvs[channel] = drawn.ExtraUvs(channel);
    }

    desc.indices = indices.View();
    desc.sections = parts.View();
    auto made = SceneMesh::TryCreate(desc);
    if (!made) {
        return made;
    }

    for (usize index = 0; index < sections_.Size(); ++index) {
        // 번호가 구간 수 안이므로 실패하지 않는다.
        (void)made.Value()->SetSectionVisible(static_cast<uint32>(index), sections_[index].visible);
    }

    if (drawn.Repaired() == 0) {
        drawRepairReported_ = false;
    } else {
        ReportDrawRepair(drawn.Repaired());
    }
    return made;
}

void ProceduralMeshComponent::ReportDrawRepair(usize vertices) noexcept {
    if (drawRepairReported_) {
        return;
    }

    drawRepairReported_ = true;
    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogProceduralMesh,
                 "Procedural mesh component #{Slot} has {Count} vertices whose normal, tangent or "
                 "UV cannot be drawn (zero length or not finite); they are drawn with replacement "
                 "values",
                 Handle().slot, static_cast<uint64>(vertices));
}

void ProceduralMeshComponent::RebuildDrawMesh() noexcept {
    // 새 메시를 만들 때까지 앞 메시를 둔다. 장면이 둘을 한 번에 바꾼다.
    drawMeshStale_ = true;
    MarkRenderStateDirtyIfPresent();
}

void ProceduralMeshComponent::MoveDrawVertices(usize index) noexcept {
    if (drawMeshFailed_) {
        RebuildDrawMesh();
        return;
    }

    // 메시가 없거나 낡았으면 다음에 만들 때 지금 값을 읽는다.
    if (!drawMesh_ || drawMeshStale_ || !IsDrawnSection(index)) {
        return;
    }

    usize firstVertex = 0;
    for (usize before = 0; before < index; ++before) {
        firstVertex += IsDrawnSection(before) ? sections_[before].vertices.Size() : 0;
    }

    detail::ProceduralDrawVertices drawn(sections_.GetAllocator());
    if (!drawn.Reserve(sections_[index].vertices.Size())) {
        // 메시를 통째로 만들어 본다. 그것도 안 되면 그때 알린다.
        RebuildDrawMesh();
        return;
    }

    drawn.Append(sections_[index]);
    const Span<const Vec2> extraUvs[SceneMeshDesc::MaxExtraUvs] = {
        drawn.ExtraUvs(0), drawn.ExtraUvs(1), drawn.ExtraUvs(2)};
    if (!drawMesh_->UpdateVertices(static_cast<uint32>(firstVertex), drawn.Vertices(), extraUvs)) {
        RebuildDrawMesh();
        return;
    }

    if (drawn.Repaired() != 0) {
        ReportDrawRepair(drawn.Repaired());
    }
}

void ProceduralMeshComponent::ShowDrawSection(usize index) noexcept {
    if (drawMeshFailed_) {
        RebuildDrawMesh();
    } else if (drawMesh_ && !drawMeshStale_) {
        // 메시의 구간 수는 컴포넌트와 같으므로 실패하지 않는다.
        (void)drawMesh_->SetSectionVisible(static_cast<uint32>(index), sections_[index].visible);
    }
}

} // namespace rocks
