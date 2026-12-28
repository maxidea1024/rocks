#pragma once

#include "MeshBatchPrompts.h"

namespace rocks::editor {

class ShellExtensions;

// 셸의 경로 대화상자를 쓰는 구현이다. extensions는 셸 모듈이 이 객체보다 오래 쥔다.
class ShellMeshBatchPrompts final : public MeshBatchPrompts {
public:
    explicit ShellMeshBatchPrompts(ShellExtensions& extensions) noexcept;

    // 오류: 셸이 실행 중이 아님 NotReady, 그 밖은 ShellAssetBrowsing::OpenPathDialog의 오류.
    Result<void> AskPath(const ui::Element& from, const ShellPathDialogArgs& args,
                         PathDialogCallback&& done) noexcept override;

private:
    ShellExtensions& extensions_;
};

} // namespace rocks::editor
