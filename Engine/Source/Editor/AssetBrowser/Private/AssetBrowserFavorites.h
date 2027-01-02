#pragma once

#include "AssetBrowserLog.h"

#include <AssetBrowser/AssetBrowserFavoriteSettings.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::editor {

// Asset Browser의 즐겨 찾는 폴더다(Docs/Design/RocksStrata 22.5.2절). 설정 문맥이 붙지 않은
// 동안(시험·셸 밖)은 자기 목록을 쓴다.
//
// 사용 예:
//   (void)favorites.Attach(*context.settings, platform::PhysicalFileSystem());
//   (void)favorites.Set("/Game/Maps", true);
//   if (favorites.Contains("/Game/Maps")) { ... }
//
// 스레드: UI 스레드 전용이다.
class AssetBrowserFavorites final {
public:
    explicit AssetBrowserFavorites(Allocator& allocator) noexcept
        : allocator_(allocator), own_(allocator) {
    }

    AssetBrowserFavorites(const AssetBrowserFavorites&) = delete;
    AssetBrowserFavorites& operator=(const AssetBrowserFavorites&) = delete;

    // 폴더 경로다(더한 차례). 다음 Set·설정 Sync까지 쓴다.
    Span<const String> Folders() const noexcept;
    bool Contains(StringView folder) const noexcept;

    // folder를 더하거나 뺀다(이미 그러면 무동작). 붙었으면 사용자 층에 저장한다. 오류(로그에
    // 남는다): 할당 실패, UserSettingsWriter::Write의 오류.
    Result<void> Set(StringView folder, bool isFavorite) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 목록은 자기 목록으로 남는다(할당에 실패하면 비고 Warning이다).
    void Detach() noexcept;

private:
    Allocator& allocator_;
    // 붙지 않은 동안의 목록이다.
    Array<String> own_;
    UserSettingsWriter writer_{LogAssetBrowser, "Asset Browser favorites"};
    const AssetBrowserFavoriteSettings* attached_ = nullptr;
};

} // namespace rocks::editor
