// NavMesh 수명과 읽기(Docs/Design/Navigation 3.1절). 질의는 NavMeshQueries.cpp.
#include <Navigation/NavMesh.h>

#include "NavCoordinates.h"
#include "NavMeshState.h"

#include <Core/Move.h>

namespace rocks {

NavMesh::NavMesh() noexcept = default;

NavMesh::NavMesh(UniquePtr<State> state) noexcept : state_(Move(state)) {
}

NavMesh::NavMesh(NavMesh&& other) noexcept = default;

NavMesh& NavMesh::operator=(NavMesh&& other) noexcept = default;

NavMesh::~NavMesh() = default;

bool NavMesh::IsValid() const noexcept {
    return state_.Get() != nullptr;
}

const NavAreaTable& NavMesh::Areas() const noexcept {
    static const NavAreaTable builtIn;
    return IsValid() ? state_->areas : builtIn;
}

Result<uint8> NavMesh::PolyArea(NavPolyRef poly) const noexcept {
    if (!IsValid()) {
        return Result<uint8>::Failure(ErrorCode::NotReady);
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* found = nullptr;
    if (dtStatusFailed(state_->mesh->getTileAndPolyByRef(poly, &tile, &found))) {
        return Result<uint8>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint8>::Success(found->getArea());
}

Result<Vec3d> NavMesh::PolyCenter(NavPolyRef poly) const noexcept {
    if (!IsValid()) {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* found = nullptr;
    if (dtStatusFailed(state_->mesh->getTileAndPolyByRef(poly, &tile, &found)) ||
        found->vertCount == 0) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    // UE는 Recast 좌표 정점을 더해 나눈다(같은 평균 — 좌표 변환은 선형이다).
    Vec3d sum{};
    for (unsigned int i = 0; i < found->vertCount; ++i) {
        sum += navigation::FromRecastPoint(&tile->verts[found->verts[i] * 3], state_->origin);
    }

    return Result<Vec3d>::Success(sum / static_cast<double>(found->vertCount));
}

Result<void> NavMesh::PolyVertices(NavPolyRef poly, Array<Vec3d>& vertices) const noexcept {
    vertices.Clear();
    if (!IsValid()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* found = nullptr;
    if (dtStatusFailed(state_->mesh->getTileAndPolyByRef(poly, &tile, &found))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (unsigned int i = 0; i < found->vertCount; ++i) {
        const Vec3d vertex =
            navigation::FromRecastPoint(&tile->verts[found->verts[i] * 3], state_->origin);
        if (auto added = vertices.TryPushBack(vertex); !added) {
            vertices.Clear();
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

bool NavMesh::LinkEndPoints(NavPolyRef poly, Vec3d& start, Vec3d& end) const noexcept {
    if (!IsValid()) {
        return false;
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* found = nullptr;
    if (dtStatusFailed(state_->mesh->getTileAndPolyByRef(poly, &tile, &found)) ||
        found->getType() != DT_POLYTYPE_OFFMESH_CONNECTION) {
        return false;
    }

    // 연결 다각형 정점 0·1이 연결 시작·끝점이다(dtCreateNavMeshData 배치).
    start = navigation::FromRecastPoint(&tile->verts[found->verts[0] * 3], state_->origin);
    end = navigation::FromRecastPoint(&tile->verts[found->verts[1] * 3], state_->origin);
    return true;
}

NavLinkId NavMesh::CustomLinkIdOf(NavPolyRef poly) const noexcept {
    if (!IsValid()) {
        return {};
    }

    // UE GetNavLinkUserId: off-mesh 다각형의 연결 userId.
    const dtOffMeshConnection* connection =
        state_->mesh->getOffMeshConnectionByRef(static_cast<dtPolyRef>(poly));
    return connection != nullptr ? NavLinkId{connection->userId} : NavLinkId{};
}

bool NavMesh::IsClosedLinkPoly(NavPolyRef poly) const noexcept {
    if (!IsValid()) {
        return false;
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* found = nullptr;
    return dtStatusSucceed(state_->mesh->getTileAndPolyByRef(poly, &tile, &found)) &&
           found->getType() == DT_POLYTYPE_OFFMESH_CONNECTION && found->flags == 0;
}

Result<uint16> NavMesh::PolyFlags(NavPolyRef poly) const noexcept {
    if (!IsValid()) {
        return Result<uint16>::Failure(ErrorCode::NotReady);
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* found = nullptr;
    if (dtStatusFailed(state_->mesh->getTileAndPolyByRef(poly, &tile, &found))) {
        return Result<uint16>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint16>::Success(found->flags);
}

Vec3d NavMesh::Origin() const noexcept {
    return IsValid() ? state_->origin : Vec3d{};
}

NavAgentSettings NavMesh::Agent() const noexcept {
    return IsValid() ? state_->agent : NavAgentSettings{};
}

NavMeshGenerationSettings NavMesh::Generation() const noexcept {
    return IsValid() ? state_->generation : NavMeshGenerationSettings{};
}

uint32 NavMesh::TileCount() const noexcept {
    return IsValid() ? state_->tileCount : 0;
}

uint32 NavMesh::TilePoolSize() const noexcept {
    return state_ ? state_->tilePoolSize : 0;
}

uint64 NavMesh::Version() const noexcept {
    return IsValid() ? state_->version : 0;
}

uint64 NavMesh::BuildSerial() const noexcept {
    return IsValid() ? state_->buildSerial : 0;
}

uint32 NavMesh::AgentIndex() const noexcept {
    return IsValid() ? state_->agentIndex : 0;
}

bool NavMesh::IsValidPolyRef(NavPolyRef ref) const noexcept {
    return IsValid() && state_->mesh->isValidPolyRef(static_cast<dtPolyRef>(ref));
}

Span<const NavDroppedLink> NavMesh::DroppedLinks() const noexcept {
    return IsValid() ? state_->droppedLinks.View() : Span<const NavDroppedLink>();
}

} // namespace rocks
