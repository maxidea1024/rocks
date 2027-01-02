#pragma once

#include "AssetBrowserLog.h"

#include <AssetBrowser/AssetBrowserUserSettings.h>
#include <Core/Result.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::editor {

// Asset Browser가 쓰는 사용자 설정이다(Docs/Design/RocksStrata 52.4절 11). 설정 문맥이 붙지 않은
// 동안(시험·셸 밖)은 자기 값을 쓴다.
//
// 사용 예:
//   (void)preferences.Attach(*context.settings, platform::PhysicalFileSystem());
//   (void)preferences.SetThumbnailSize(AssetThumbnailSize::Large);
//
// 스레드: UI 스레드 전용이다.
class AssetBrowserPreferences final {
public:
    AssetBrowserPreferences() noexcept = default;

    AssetBrowserPreferences(const AssetBrowserPreferences&) = delete;
    AssetBrowserPreferences& operator=(const AssetBrowserPreferences&) = delete;

    // 지금 값이다. 참조의 내용은 다음 바꾸기·설정 Sync가 바꾼다.
    const AssetBrowserUserSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    // 값을 바꾸고 저장한다(같으면 무동작). 오류(로그에 남는다): UserSettingsWriter::Write의 오류.
    Result<void> SetViewMode(AssetBrowserViewMode mode) noexcept;
    Result<void> SetThumbnailSize(AssetThumbnailSize size) noexcept;
    Result<void> SetShowSources(bool show) noexcept;
    // 폭은 0보다 큰 유한수다(아니면 InvalidArgument).
    Result<void> SetSourcesWidth(float width) noexcept;
    Result<void> SetExpandProject(bool expand) noexcept;
    Result<void> SetShowFavorites(bool show) noexcept;
    Result<void> SetExpandFavorites(bool expand) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    Result<void> SetFlag(bool AssetBrowserUserSettings::* field, StringView target,
                         bool value) noexcept;

    AssetBrowserUserSettings own_{};
    UserSettingsWriter writer_{LogAssetBrowser, "Asset Browser"};
    const AssetBrowserUserSettings* attached_ = nullptr;
};

} // namespace rocks::editor
