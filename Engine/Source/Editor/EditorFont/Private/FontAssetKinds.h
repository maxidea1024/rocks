#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetKindToken.h>

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class ShellExtensions;

// 글꼴 에셋의 종류 둘이다(Docs/Design/Font 17.3절). 빈 Font는 새로 만들 수 있고(UE UFontFactory),
// FontFace는 글꼴 파일을 가져와야 생긴다.
//
// 사용 예:
//   if (auto added = kinds_.Register(shell.kinds, shell.extensions, notifications, lease);
//       !added) { return added; }
//
// 수명: 셸 확장과 알림은 Release까지 산다. 소유 스레드 전용이다.
class FontAssetKinds final {
public:
    explicit FontAssetKinds(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~FontAssetKinds() noexcept {
        Release();
    }

    FontAssetKinds(const FontAssetKinds&) = delete;
    FontAssetKinds& operator=(const FontAssetKinds&) = delete;

    // notifications가 null이면 만들지 못한 까닭은 로그에만 남는다. 오류: 그 타입의 종류가 이미 있음
    // AlreadyExists, 할당 실패(올린 것은 놓는다).
    Result<void> Register(AssetKindRegistry& kinds, ShellExtensions& extensions,
                          EditorNotifications* notifications, const ModuleLease& lease) noexcept;
    void Release() noexcept;

private:
    Allocator& allocator_;
    AssetKindToken font_;
    AssetKindToken face_;
};

} // namespace rocks::editor
