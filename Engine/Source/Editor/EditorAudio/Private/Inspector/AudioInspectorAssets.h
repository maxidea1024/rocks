#pragma once

#include "AudioInspectorViewArgs.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

// 테이블에서 고른 에셋을 알려 주는 쪽이다. 고른 차례이고 에셋이 없는 줄은 뺀다. 같은 에셋이 여럿일
// 수 있다.
class AudioInspectorAssetSelection {
public:
    virtual Array<AssetId> SelectedAssets() const noexcept = 0;

protected:
    ~AudioInspectorAssetSelection() = default;
};

// Audio Inspector의 테이블에서 에셋을 열고 브라우저에서 찾는다(Docs/Design/AudioSystem 3.61.5절).
// 에셋 쪽 재료가 없으면(시험) 할 수 있는 일이 없다. UI 스레드 전용이다.
//
// 사용 예:
//   AudioInspectorAssets assets(allocator, args);
//   assets.Open(row.asset);              // 두 번 누르기
//   assets.AddEntries(menu, selection);  // 줄의 메뉴
class AudioInspectorAssets final {
public:
    AudioInspectorAssets(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;

    // 편집기가 있는 에셋인지다.
    bool CanOpen(AssetId asset) const noexcept;
    // 편집기를 연다. 열 수 없으면 할 일이 없고 실패는 로그로 남긴다.
    void Open(AssetId asset) noexcept;
    bool CanShow() const noexcept {
        return browsing_ != nullptr;
    }

    // 브라우저에서 고른다. 실패는 로그로 남긴다.
    void Show(const Array<AssetId>& assets) noexcept;

    // 줄의 메뉴에 Edit Asset(마지막에 고른 에셋)과 Show in Asset Browser를 더한다. 이 객체와
    // selection은 메뉴보다 오래 산다.
    void AddEntries(ui::MenuBuilder& menu, const AudioInspectorAssetSelection& selection) noexcept;

private:
    Allocator& allocator_;
    EditorAssetSession* session_;
    AssetKindRegistry* kinds_;
    ShellAssetBrowsing* browsing_;
};

} // namespace rocks::editor
