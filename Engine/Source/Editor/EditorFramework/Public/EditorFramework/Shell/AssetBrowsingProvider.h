#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 브라우저가 셸에 거는 선택·보이기 창구다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE
// IContentBrowserSingleton::GetSelectedAssets·SyncBrowserToAssets). Asset Browser 보기(독 탭·Content
// Drawer)가 만들 때 ShellAssetBrowsing::AddProvider로 걸고 부서질 때 RemoveProvider로 뗀다(20장
// 20.10절 STD162). 소유 스레드(UI 스레드) 전용이다.
//
// 사용 예(브라우저 보기):
//   class AssetBrowserView final : public ui::Element, public AssetBrowsingProvider { ... };
//   (void)browsing.AddProvider(*view, context.host, context.panel);
class AssetBrowsingProvider {
public:
    virtual ~AssetBrowsingProvider() = default;

    // 고른 에셋 id를 보기 순서로 out 끝에 붙인다(폴더는 뺀다 — 고른 것이 없으면 아무것도 붙이지
    // 않는다). 오류: 할당 실패.
    virtual Result<void> SelectedAssets(Array<AssetId>& out) noexcept = 0;

    // asset이 보이게 한다: 검색·형식 필터를 풀고 그 폴더로 가서 고르고 보이게 한다(메뉴 "Show in
    // Folder"와 같다). 오류: 색인·목록에 없으면 NotFound, 그 밖은 보기 오류.
    virtual Result<void> ShowAsset(AssetId asset) noexcept = 0;
};

} // namespace rocks::editor
