#pragma once

#include <Core/Memory/UniquePtr.h>
#include <EditorShellApi/EditorShell.h>
#include <ToolFontSet/ToolFontSet.h>

namespace rocks::editor {

// EditorFramework 모듈의 수명 객체이자 셸 구현이다(Docs/Design/RocksStrata 16.2·16.3절).
class EditorFrameworkModule final : public EditorShell {
public:
    int32 RunShell(const EditorShellArgs& args) noexcept override;

private:
    // 셸 글꼴 묶음이다. ICU 데이터를 쥐므로 텍스트 라이브러리를 쓰는 동안 — 이 모듈이 내려갈 때까지
    // — 산다(InitializeTextLibraries 계약, 16.4절).
    UniquePtr<ui::ToolFontSet> fonts_;
};

} // namespace rocks::editor
