#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/ShellExtensions.h>

namespace rocks::editor {

// 이 모듈이 그리는 에셋 종류를 셸 확장에 올린다(Docs/Design/RocksStrata 52.4절 12–15·17).
//
// 사용 예(모듈 Startup):
//   if (auto registered = registration_.Register(shell->Extensions(), context.Lease());
//       !registered) { return registered; }
class EditorThumbnailsRegistration {
public:
    // 모두 올린다. extensions는 Release까지 산다. 오류: 이미 올림·다른 곳이 같은 타입을 올림
    // AlreadyExists, 할당 실패. 실패하면 아무것도 남지 않는다.
    Result<void> Register(ShellExtensions& extensions, const ModuleLease& lease) noexcept;
    // 올린 것을 놓는다(없으면 무동작).
    void Release() noexcept;

private:
    ShellExtensionToken curves_;
    ShellExtensionToken sounds_;
    ShellExtensionToken skeletons_;
    ShellExtensionToken clips_;
    ShellExtensionToken prefabs_;
    ShellExtensionToken masks_;
};

} // namespace rocks::editor
