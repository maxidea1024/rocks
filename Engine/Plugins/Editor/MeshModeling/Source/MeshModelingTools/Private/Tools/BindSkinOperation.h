#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <MeshOperations/BindSkin.h>
#include <MeshOperations/MeshOperation.h>

namespace rocks::editor {

// 본을 쥐고 BindSkin을 부르는 계산이다.
class BindSkinOperation final : public MeshOperation {
public:
    BindSkinOperation(Array<MeshBindBone>&& bones, const MeshBindSettings& settings) noexcept
        : bones_(Move(bones)), settings_(settings) {
    }

    Result<void> Run(DynamicMesh& mesh, const MeshOperationStop& stop) noexcept override {
        return BindSkin(mesh, bones_.View(), settings_, stop);
    }

private:
    Array<MeshBindBone> bones_;
    MeshBindSettings settings_;
};

} // namespace rocks::editor
