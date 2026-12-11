#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetBrowsingProvider;

// 셸의 에셋 브라우저 연결이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE
// GEditor->GetContentBrowserSelections·SyncBrowserToObjects). Asset Browser 보기가 provider로
// 걸리고, Inspector 같은 패널이 그 선택을 읽거나 에셋을 보이게 한다. 셸이 만들어 PanelContext로
// 주며 모든 패널보다 오래 산다. 소유 스레드(UI 스레드) 전용이다.
//
// 사용 예(Inspector "Use Selected"·찾아가기):
//   Array<AssetId> selected(allocator);
//   if (auto read = browsing.SelectedAssets(selected); read && !selected.IsEmpty()) { ... }
//   if (auto shown = browsing.ShowAsset(asset); !shown) { ... }
class ROCKS_EDITORFRAMEWORK_API ShellAssetBrowsing {
public:
    // 셸이 거는 패널 열기다(열려 있으면 앞으로 — PanelRegistry::Open, 인자는 패널 id).
    using PanelOpener = Delegate<Result<void>(StringView)>;

    explicit ShellAssetBrowsing(Allocator& allocator) noexcept;
    ShellAssetBrowsing(const ShellAssetBrowsing&) = delete;
    ShellAssetBrowsing& operator=(const ShellAssetBrowsing&) = delete;

    // provider를 건다(RemoveProvider까지 살아야 한다). panel은 그 보기가 든 패널 id이고 기억해
    // 둔다(닫힌 뒤 ShowAsset이 다시 연다). 오류: 이미 다른 것이 걸려 있으면 AlreadyExists(같은
    // 것이면 성공), 빈 panel InvalidArgument, id 복사 실패 — 실패하면 아무것도 바뀌지 않는다.
    Result<void> SetProvider(AssetBrowsingProvider& provider, StringView panel) noexcept;

    // provider가 걸려 있으면 뗀다(다른 것이면 아무것도 하지 않는다). 패널 id는 남긴다.
    void RemoveProvider(AssetBrowsingProvider& provider) noexcept;

    bool HasProvider() const noexcept {
        return provider_ != nullptr;
    }

    // 셸이 패널 열기를 건다(비우면 열지 않는다). opener가 캡처한 대상은 이 객체보다 오래 살거나
    // 그 전에 비운다.
    void SetPanelOpener(PanelOpener&& opener) noexcept;

    // 브라우저 선택을 out 끝에 붙인다(보기 순서 — 걸린 것이 없으면 아무것도 붙이지 않는다, UE도
    // 브라우저가 없으면 선택이 없다). 오류: provider 오류.
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept;

    // 기억한 브라우저 패널을 열고(앞으로 — UE SyncBrowserToObjects도 브라우저 탭을 앞으로 낸다)
    // provider에 넘긴다. 열기 실패는 Warning이고 넘기기는 계속한다. 오류: 걸린 것이 없으면
    // NotReady(이번 세션에 브라우저가 한 번도 열리지 않았으면 열 패널을 모른다), provider 오류.
    Result<void> ShowAsset(AssetId asset) noexcept;

private:
    AssetBrowsingProvider* provider_ = nullptr;
    String panel_;
    PanelOpener opener_;
};

} // namespace rocks::editor
