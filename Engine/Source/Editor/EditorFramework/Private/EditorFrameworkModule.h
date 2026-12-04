#pragma once

#include <EditorShellApi/EditorShell.h>

namespace rocks::editor {

// EditorFramework 모듈의 수명 객체이자 셸 구현이다(Docs/Design/RocksStrata 16.2·16.3절).
class EditorFrameworkModule final : public EditorShell {
public:
    int32 RunShell(const EditorShellArgs& args) noexcept override;
};

} // namespace rocks::editor
