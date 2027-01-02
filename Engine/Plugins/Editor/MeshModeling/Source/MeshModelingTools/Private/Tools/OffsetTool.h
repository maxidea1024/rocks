#pragma once

#include <MeshModelingTools/MeshOperationTool.h>

namespace rocks::editor {

// 메시를 법선 쪽으로 미는 도구다(Docs/Design/MeshModeling 4.3절 — UE UOffsetMeshTool). 설정은
// OffsetToolSettings다.
class OffsetTool final : public MeshOperationTool {
public:
    explicit OffsetTool(Allocator& allocator) noexcept
        : MeshOperationTool(allocator, "Offset Mesh") {
    }

private:
    Result<UniquePtr<MeshOperation>> MakeOperation(MeshToolContext& context) noexcept override;
};

} // namespace rocks::editor
