#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetOpenRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorShellApi/EditorShell.h>
#include <ToolFontSet/ToolFontSet.h>

namespace rocks::editor {

// EditorFramework 모듈의 수명 객체이자 셸 구현이다(Docs/Design/RocksStrata 16.2·16.3절).
class EditorFrameworkModule final : public EditorShell {
public:
    EditorFrameworkModule() noexcept;

    int32 RunShell(const EditorShellArgs& args) noexcept override;

    ShellExtensions& Extensions() noexcept override {
        return extensions_;
    }

    AssetOpenRegistry& AssetOpeners() noexcept override {
        return openers_;
    }

    MenuRegistry& Menus() noexcept override {
        return menus_;
    }

private:
    // 셸 글꼴 묶음이다. ICU 데이터를 쥐므로 텍스트 라이브러리를 쓰는 동안 — 이 모듈이 내려갈 때까지
    // — 산다(InitializeTextLibraries 계약, 16.4절).
    UniquePtr<ui::ToolFontSet> fonts_;
    // 확장 등록부의 allocator다(모듈 수명 — 셸 실행 전에 등록된다).
    SystemAllocator allocator_;
    // 기능 모듈의 패널 확장 등록부다(22.2절 STD46 — 기능 모듈이 이 모듈 시작 뒤 Startup에서
    // 등록하고 이 모듈보다 먼저 내려가며 놓는다).
    ShellExtensions extensions_;
    // 에셋 여는 쪽 등록부다(24장 STD62 — 셸 실행이 LevelAsset을 등록하고 끝날 때 놓는다, 기능
    // 모듈은 Startup에서 등록하고 Shutdown에서 놓는다).
    AssetOpenRegistry openers_;
    // 메뉴 등록부다(25장 — 셸 실행이 주 메뉴를 등록하고 끝날 때 놓는다, 기능 모듈은 Startup에서
    // 더하고 Shutdown에서 놓는다).
    MenuRegistry menus_;
};

} // namespace rocks::editor
