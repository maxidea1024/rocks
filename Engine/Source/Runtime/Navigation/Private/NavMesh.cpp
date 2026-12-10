// NavMesh 수명과 읽기(Docs/Design/Navigation 3.1절). 질의는 NavMeshQueries.cpp.
#include <Navigation/NavMesh.h>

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

uint64 NavMesh::Version() const noexcept {
    return IsValid() ? state_->version : 0;
}

} // namespace rocks
