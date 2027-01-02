#pragma once

#include <MeshModelingTools/MeshOperationTool.h>

namespace rocks::editor {

// 메시를 매끈하게 하는 도구다(Docs/Design/MeshModeling 4.3절 — UE USmoothMeshTool). 설정은
// SmoothToolSettings다.
class SmoothTool final : public MeshOperationTool {
public:
    explicit SmoothTool(Allocator& allocator) noexcept
        : MeshOperationTool(allocator, "Smooth Mesh") {
    }

private:
    Result<UniquePtr<MeshOperation>> MakeOperation(MeshToolContext& context) noexcept override;
};

} // namespace rocks::editor
