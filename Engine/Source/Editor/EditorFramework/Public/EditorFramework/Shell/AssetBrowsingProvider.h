#pragma once

#include <EditorFramework/Shell/AssetInlineCreateArgs.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 브라우저가 셸에 거는 선택·보이기 창구다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE
// IContentBrowserSingleton::GetSelectedAssets·SyncBrowserToAssets). Asset Browser 보기(독
// 탭·Content Drawer)가 만들 때 ShellAssetBrowsing::AddProvider로 걸고 부서질 때 RemoveProvider로
// 뗀다(20장 20.10절 STD162). 소유 스레드(UI 스레드) 전용이다.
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

    // assets가 보이게 한다(Docs/Design/RocksStrata 36장 36.3절 20 — UE SyncBrowserToAssets):
    // 검색·형식 필터를 풀고 첫 에셋의 폴더로 가서 그 폴더에 든 주어진 에셋을 모두 고르고(이전
    // 선택은 지운다) 첫 것을 보이게 한다(메뉴 "Show in Folder"와 같다). 색인·목록에 없는 id는
    // 건너뛴다. assets는 비어 있지 않다(셸이 거른다). 오류: 모두 색인·목록에 없으면 NotFound, 그
    // 밖은 보기 오류.
    virtual Result<void> ShowAssets(Span<const AssetId> assets) noexcept = 0;

    // folder(논리 경로)로 가서 그 폴더 대상의 임포트 파일 대화상자를 연다(검색·형식 필터를 푼다 —
    // Docs/Design/RocksStrata 36장 36.3절 16, UE ImportAssetsWithDialogAsync). 오류: 목록에 없는
    // 폴더 NotFound, 임포트할 수 없는 폴더(/Engine·임시 폴더) InvalidArgument, 임포트가 이미 도는
    // 중 Busy, 그 밖은 보기 오류.
    virtual Result<void> ImportInto(StringView folder) noexcept = 0;

    // args의 폴더로 가서(검색·형식 필터를 푼다) 임시 항목을 넣고 이름 편집을 연다. Enter면
    // args.create로 만들고 고르며, Esc면 버린다(33.12절 10). 오류: 목록에 없는 폴더 NotFound, 만들
    // 수 없는 폴더(/Engine·임시 폴더)나 빈 이름·모르는 타입 InvalidArgument, 다른 이름을 짓는 중
    // Busy, 그 밖은 보기 오류. 실패하면 create를 부르지 않는다.
    virtual Result<void> BeginCreate(AssetInlineCreateArgs&& args) noexcept = 0;

    // 잠근 보기인지다(UE SContentBrowser::IsLocked). 잠그면 찾아가기(ShowAssets)가 이 보기를
    // 건너뛰고 잠기지 않은 다른 보기를 쓴다 — 사람이 보던 폴더가 그대로 남는다.
    virtual bool IsLocked() const noexcept {
        return false;
    }
};

} // namespace rocks::editor
