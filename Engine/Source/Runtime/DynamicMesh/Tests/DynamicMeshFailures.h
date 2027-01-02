#pragma once

#include "../Private/DynamicMeshAccess.h"
#include "DynamicMeshTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::dynamic_mesh_test {

// 저장소 셋의 빈자리를 없애 다음 편집이 꼭 할당하게 한다.
inline void MakeTight(DynamicMesh& mesh) noexcept {
    using Access = rocks::detail::DynamicMeshAccess;
    REQUIRE(Access::Vertices(mesh).TryShrink());
    REQUIRE(Access::Edges(mesh).TryShrink());
    REQUIRE(Access::Triangles(mesh).TryShrink());
    CHECK(Access::Vertices(mesh).Capacity() == mesh.VertexIdLimit());
    CHECK(Access::Edges(mesh).Capacity() == mesh.EdgeIdLimit());
    CHECK(Access::Triangles(mesh).Capacity() == mesh.TriangleIdLimit());
}

// build(mesh)로 만든 메시에 edit(mesh)를 하며 n번째 할당을 실패시킨다. edit는 ErrorCode를 준다.
// 실패하면 메시가 그대로여야 하고, 할당이 모두 되면 성공해야 한다. minimumFailures는 적어도 이만큼
// 다른 자리에서 할당한다는 뜻이다.
template <typename Build, typename Edit>
void CheckFailures(uint32 minimumFailures, Build&& build, Edit&& edit) noexcept {
    constexpr uint32 MaxAttempts = 128;
    SystemAllocator system;
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        DynamicMesh mesh(allocator);
        build(mesh);
        MakeTight(mesh);
        DynamicMesh before(system);
        REQUIRE(before.CopyFrom(mesh));
        const uint64 version = mesh.ShapeVersion();
        const uint64 topology = mesh.TopologyVersion();
        const uint64 attributes = mesh.AttributeVersion();
        allocator.FailOnAttempt(attempt);
        const ErrorCode error = edit(mesh);
        allocator.DisableFailure();
        if (error == ErrorCode::None) {
            finished = true;
            CHECK(mesh.ShapeVersion() != version || mesh.AttributeVersion() != attributes);
        } else {
            ++failures;
            CHECK(error == ErrorCode::OutOfMemory);
            CHECK(IsSameMesh(mesh, before) && IsSameAttributes(mesh, before));
            CHECK(mesh.ShapeVersion() == version && mesh.TopologyVersion() == topology);
            CHECK(mesh.AttributeVersion() == attributes);
        }

        CHECK(IsSound(mesh));
    }

    CHECK(finished);
    CHECK(failures >= minimumFailures);
}

} // namespace rocks::dynamic_mesh_test
