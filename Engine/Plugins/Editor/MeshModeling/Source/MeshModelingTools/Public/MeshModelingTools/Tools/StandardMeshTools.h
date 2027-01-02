#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <MeshModelingTools/MeshToolToken.h>

namespace rocks::editor {

class MeshToolRegistry;

// 이 모듈이 갖춘 도구들의 등록이다(Docs/Design/MeshModeling 4.3절). registry보다 먼저 놓는다.
class ROCKS_MESHMODELINGTOOLS_API StandardMeshTools {
public:
    // 오류: 두 번째 호출 AlreadyExists, MeshToolRegistry::Register의 오류(아무것도 남지 않는다).
    Result<void> Register(MeshToolRegistry& registry, const ModuleLease& lease) noexcept;
    void Release() noexcept;

private:
    MeshToolToken smooth_{};
    MeshToolToken offset_{};
    MeshToolToken bindSkin_{};
    MeshToolToken editSkinWeights_{};
};

} // namespace rocks::editor
