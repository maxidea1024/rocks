#pragma once

#include "EditorMaterialLog.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <EditorMaterial/MaterialFavoriteSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 머티리얼 편집기 창들이 나눠 쓰는 즐겨 찾는 노드 종류다(Docs/Design/MaterialEditor 13.4절 MED69).
// 설정 문맥이 붙지 않은 동안(시험·셸 밖)은 자기 목록을 쓴다. 바뀌면 Revision이 달라지고 창은
// 프레임마다 그것을 본다.
//
// 사용 예:
//   (void)favorites.Attach(*args.preview.settings, platform::PhysicalFileSystem());
//   (void)favorites.Set("Material.Multiply", true);
//   if (favorites.Contains("Material.Multiply")) { ... }
//
// 스레드: UI 스레드 전용이다.
class MaterialNodeFavorites final {
public:
    explicit MaterialNodeFavorites(Allocator& allocator) noexcept
        : allocator_(allocator), own_(allocator) {
    }

    MaterialNodeFavorites(const MaterialNodeFavorites&) = delete;
    MaterialNodeFavorites& operator=(const MaterialNodeFavorites&) = delete;

    // 노드 종류 이름이다(더한 차례). 다음 Set·설정 Sync까지 쓴다.
    Span<const String> Types() const noexcept;
    bool Contains(StringView type) const noexcept;

    // type을 더하거나 뺀다(이미 그러면 무동작). 붙었으면 사용자 층에 저장한다. 오류(로그에 남는다):
    // 할당 실패, UserSettingsWriter::Write의 오류.
    Result<void> Set(StringView type, bool isFavorite) noexcept;

    // Set이 목록을 바꿀 때마다 커진다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 목록은 자기 목록으로 남는다(할당에 실패하면 비고 Warning이다).
    void Detach() noexcept;

private:
    // type을 더하거나 뺀 목록을 next에 만든다.
    Result<void> MakeNext(StringView type, bool isFavorite, Array<String>& next) const noexcept;

    Allocator& allocator_;
    // 붙지 않은 동안의 목록이다.
    Array<String> own_;
    UserSettingsWriter writer_{LogEditorMaterial, "material favorite nodes"};
    const MaterialFavoriteSettings* attached_ = nullptr;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
