#pragma once

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks {

// 메시와 함께 읽은 이름을 로그에 쓸 글자로 바꾼다. 돌려준 값의 View()가 그 글자이고, 값이 살아 있는
// 동안만 유효하다. 메시에 이름 pool이 없거나 다른 pool의 이름이면 빈 글자다.
//
// 사용 예:
//   Log::Warning(LogMesh, "no bone {Bone}", MeshNameText(mesh, bone).View());
inline NameLease MeshNameText(const SkinnedMeshShared& mesh, Name name) noexcept {
    if (mesh.names != nullptr) {
        if (auto lease = mesh.names->Acquire(name); lease) {
            return Move(lease.Value());
        }
    }

    return NameLease();
}

} // namespace rocks
