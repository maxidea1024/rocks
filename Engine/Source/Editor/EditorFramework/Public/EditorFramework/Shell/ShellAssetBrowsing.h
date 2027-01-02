#pragma once

#include <EditorFramework/ClassPicker/ClassPickerDialog.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetPickerDialogArgs.h>
#include <EditorFramework/Shell/AssetPickerExtension.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class CustomDialog;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowsingProvider;
class EditorNotifications;
class PanelHost;
class ShellExtensions;

// 에셋 선택기 대화상자의 client 크기다(Docs/Design/RocksStrata 33.13절 4 — 경로 트리가 없어
// UE 1152×648보다 작다).
inline constexpr Vec2 AssetPickerDialogSize{800.0f, 560.0f};
// 경로 대화상자의 client 크기다(Docs/Design/RocksStrata 38장 세부 5 — UE SDlgPickPath·
// SDlgPickAssetPath 450×450).
inline constexpr Vec2 PathDialogSize{450.0f, 450.0f};

// 셸의 에셋 브라우저 연결이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5, 20.10절 STD162 — UE
// GEditor->GetContentBrowserSelections·SyncBrowserToObjects, FContentBrowserSingleton의 주
// 브라우저). Asset Browser 보기(독 패널·Content Drawer)가 provider로 걸리고, Inspector 같은 패널이
// 주 provider의 선택을 읽거나 에셋을 보이게 한다. 주 provider는 가장 최근에 걸렸거나 사람이 누른
// 것이다. 셸이 만들어 PanelContext로 주며 모든 패널보다 오래 산다. 소유 스레드(UI 스레드)
// 전용이다.
//
// 사용 예(Inspector "Use Selected"·찾아가기):
//   Array<AssetId> selected(allocator);
//   if (auto read = browsing.SelectedAssets(selected); read && !selected.IsEmpty()) { ... }
//   if (auto shown = browsing.ShowAsset(asset); !shown) { ... }
class ROCKS_EDITORFRAMEWORK_API ShellAssetBrowsing {
public:
    // 쓸 수 있는 provider가 없을 때 셸이 브라우저를 보이게 하는 함수다(L2c: Content Drawer 열기 —
    // 열면 그 보기가 provider로 걸린다).
    using FallbackRevealer = Delegate<Result<void>()>;

    explicit ShellAssetBrowsing(Allocator& allocator) noexcept;
    ShellAssetBrowsing(const ShellAssetBrowsing&) = delete;
    ShellAssetBrowsing& operator=(const ShellAssetBrowsing&) = delete;
    ~ShellAssetBrowsing() noexcept;

    // provider를 주 provider로 건다(RemoveProvider까지 살아야 한다). host·panel은 그 보기를 보이게
    // 하는 곳이다(독 패널이면 PanelContext::host·panel — host가 null이면 ShowAsset이 보이기를
    // 건너뛴다, panel은 복사한다). 이미 걸린 것이면 자리를 바꾸고 주 provider로 올린다. 오류:
    // host가 있는데 panel이 비면 InvalidArgument, 할당 실패 — 실패하면 아무것도 바뀌지 않는다.
    Result<void> AddProvider(AssetBrowsingProvider& provider, PanelHost* host,
                             StringView panel) noexcept;

    // provider를 뗀다(걸리지 않은 것이면 아무것도 하지 않는다). 주 provider였으면 그다음 최근 것이
    // 주 provider가 된다.
    void RemoveProvider(AssetBrowsingProvider& provider) noexcept;

    // 사람이 provider 보기를 썼다 — 주 provider로 올린다(걸리지 않은 것이면 아무것도 하지 않는다).
    void NoteActive(AssetBrowsingProvider& provider) noexcept;

    bool HasProvider() const noexcept {
        return !entries_.IsEmpty();
    }

    usize ProviderCount() const noexcept {
        return entries_.Size();
    }

    // 주 provider다(없으면 null).
    AssetBrowsingProvider* Primary() const noexcept;

    // 걸린 것이 없을 때의 보이기를 건다(비우면 쓰지 않는다). 캡처한 대상은 이 객체보다 오래 살거나
    // 그 전에 비운다.
    void SetFallbackRevealer(FallbackRevealer&& revealer) noexcept;

    // 모든 브라우저가 잠겨 찾아가지 못했을 때 알릴 서비스다(이 객체보다 오래 산다, null이면 로그만
    // 남긴다).
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 주 provider의 선택을 out 끝에 붙인다(보기 순서 — 가려진 보기여도 읽는다, 걸린 것이 없으면
    // 아무것도 붙이지 않는다, UE도 브라우저가 없으면 선택이 없다). 오류: provider 오류.
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept;

    // assets를 주 브라우저에 보인다(36장 36.3절 20 — Outliner Browse to Asset(s)). 잠근 보기는
    // 건너뛰고 잠기지 않은 것 가운데 가장 최근 것을 쓴다(UE FindContentBrowserToSync). 그런 것이
    // 없으면 먼저 대체 보이기를 부르고, 그 provider의 자리를 host로 앞에 낸 뒤(UE
    // SyncBrowserToObjects도 브라우저를 앞으로 낸다) provider의 ShowAssets에 넘긴다. 대체
    // 보이기·앞에 내기 실패는 Warning이고 계속한다. 오류: 빈 목록 InvalidArgument, 모두 잠겨 있으면
    // Busy, 그래도 걸린 것이 없으면 NotReady, provider 오류.
    Result<void> ShowAssets(Span<const AssetId> assets) noexcept;

    // asset 하나를 보인다(ShowAssets와 같다 — Inspector 찾아가기·툴바 Browse Level).
    Result<void> ShowAsset(AssetId asset) noexcept;

    // folder(논리 경로)로 임포트를 연다(36장 36.3절 16 — Add 메뉴 Import Content). ShowAsset과 같이
    // 주 브라우저를 보이게 한 뒤 provider의 ImportInto에 넘긴다. 오류: 그래도 걸린 것이 없으면
    // NotReady, provider 오류.
    Result<void> ImportInto(StringView folder) noexcept;

    // 주 브라우저에서 새 에셋의 이름을 짓게 한다(33.12절 10 — 에셋 메뉴 Create Material Instance).
    // ShowAsset과 같이 브라우저를 보이게 한 뒤 provider의 BeginCreate에 넘긴다. 부르는 쪽은 이름을
    // 지을 때까지 토큰을 쥔다. 놓으면 args.create를 없애고, 결과를 버려도 그렇다. args.create가
    // 비었으면 토큰은 처음부터 활성이 아니다. 오류: 그래도 걸린 것이 없으면 NotReady, provider
    // 오류(이미 이름을 짓는 중이면 Busy — 앞 요청은 그대로다).
    Result<AssetBrowsingToken> BeginCreate(AssetInlineCreateArgs&& args) noexcept;

    // 에셋 선택기 재료다(Docs/Design/RocksStrata 33.13절 4 — 셸이 시작 때 한 번 준다). extensions는
    // 선택기 공장 등록부, args는 선택기 재료(lease는 비운다 — 등록부가 채운다)다. 둘 다 이 객체보다
    // 오래 산다. null이면 선택기를 만들지 않는다.
    void SetPickerSource(ShellExtensions* extensions, AssetPickerArgs&& args) noexcept;

    // 선택기를 만들 수 있는지다(재료와 공장이 있음).
    bool CanMakeAssetPicker() const noexcept;

    // config로 에셋 선택기 Element를 만든다(UE CreateAssetPicker — Inspector 에셋 칸 메뉴의
    // Browse). 오류: 재료·공장 없음 NotFound, 공장 오류.
    Result<SharedPtr<ui::Element>> MakeAssetPicker(AssetPickerConfig&& config) noexcept;

    // owner가 붙은 창 위에 선택기 대화상자를 연다(UE CreateOpenAssetDialog): 제목, 선택기, 단추
    // "Open"(고른 것이 있을 때만 켬)·"Cancel"이고 크기는 AssetPickerDialogSize다. 두 번 누르기·
    // Enter는 Open이다. 결과는 args의 onChosen·onCancelled로 한 번 받는다. 부르는 쪽은 답을 받을
    // 때까지 토큰을 쥔다. 놓으면 두 콜백을 없애고(대화상자는 남는다), 결과를 버려도 그렇다. 오류:
    // 선택기 오류, 대화상자 오류(모달 서비스 없음 NotReady 등) — 실패하면 아무 콜백도 부르지
    // 않는다.
    Result<AssetBrowsingToken> OpenAssetPicker(const ui::Element& owner,
                                               AssetPickerDialogArgs&& args) noexcept;

    // owner가 붙은 창 위에 클래스 고르기 창을 연다(33.12절 16 — 새 에셋이 쓸 클래스를 먼저
    // 고른다). args.base는 셸의 타입 등록부에서 찾는다. 고르고 닫으면 onPicked를 한 번 부르고,
    // 취소하면 부르지 않는다. 부르는 쪽은 답을 받을 때까지 토큰을 쥔다. 놓으면 onPicked를
    // 없애고(창은 남는다), 결과를 버려도 그렇다. 오류: 선택기 재료 없음 NotFound, 묶지 않은
    // onPicked InvalidArgument, ClassPickerDialog::Open의 오류. 실패하면 onPicked를 부르지 않는다.
    //
    // 사용 예:
    //   auto picking = browsing.OpenClassPicker(
    //       start.owner,
    //       {.title = Loc("Demo.Pick", "Pick Ability Class"), .base = ObjectTypeIdOf<Ability>()},
    //       ClassPickerDialog::PickedCallback::CreateLambda([](TypeId type) noexcept { ... }));
    //   if (picking) {
    //       pending_ = Move(picking.Value());  // 멤버다.
    //   }
    Result<AssetBrowsingToken>
    OpenClassPicker(const ui::Element& owner, ClassPickerDialog::Args&& args,
                    ClassPickerDialog::PickedCallback&& onPicked) noexcept;

    // 경로 대화상자를 열 수 있는지다(선택기 재료와 경로 선택기 공장이 있고 열려 있지 않음 —
    // Docs/Design/RocksStrata 38장 세부 5).
    bool CanOpenPathDialog() const noexcept;

    // 경로 대화상자가 열려 있는지다.
    bool IsPathDialogOpen() const noexcept {
        return pathDialogOpen_;
    }

    // owner가 붙은 창 위에 경로 대화상자를 연다(UE SDlgPickPath·SDlgPickAssetPath): 제목, 경로
    // 선택기(args.mode — 폴더 트리, 이름 방식이면 이름 상자), 단추 "OK"(선택기가 ready일 때만
    // 켬)·"Cancel"이고 크기는 PathDialogSize다. 이름 상자 Enter는 OK다(폴더 두 번 누르기는 펼침 —
    // 38장 개정 5). done은
    // OK로 닫힐 때만 고른 경로로 한 번 부른다(Cancel·창 닫기는 부르지 않는다). 오류: 이미 열림
    // AlreadyExists, 재료·공장 없음 NotReady, 선택기 오류, 대화상자 오류 — 실패하면 done을
    // 부르지 않는다.
    Result<void> OpenPathDialog(const ui::Element& owner, const ShellPathDialogArgs& args,
                                PathDialogCallback&& done) noexcept;

    // Reference Viewer를 열 수 있는지다(확장 등록부와 열기 확장이 있음 — 33.14절 4).
    bool CanShowReferences() const noexcept;

    // assets를 뿌리로 Reference Viewer를 연다(UE OpenReferenceViewerUI — Asset Browser 항목 메뉴
    // Reference Viewer...). 오류: 등록부·열기 확장 없음 NotFound, 빈 목록 InvalidArgument, 그
    // 밖은 열기의 오류.
    Result<void> ShowReferences(Span<const AssetId> assets) noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : panel(allocator) {
        }

        AssetBrowsingProvider* provider = nullptr;
        PanelHost* host = nullptr;
        String panel;
    };

    // provider 자리다(없으면 entries_.Size()).
    usize IndexOf(const AssetBrowsingProvider& provider) const noexcept;
    // 가장 최근에 쓴 자리다. allowLocked가 거짓이면 잠근 보기를 건너뛴다(없으면 null).
    Entry* FindTarget(bool allowLocked) const noexcept;
    // index 자리를 끝(주 provider)으로 옮긴다.
    void MoveToFront(usize index) noexcept;
    // 선택기 대화상자를 띄우고 답을 request에 넘긴다(OpenAssetPicker의 몸체).
    Result<void> ShowPickerDialog(const ui::Element& owner, AssetPickerDialogArgs&& args,
                                  const SharedPtr<AssetBrowsingRequest>& request) noexcept;
    // 쓸 provider를 고르고 그 자리를 앞에 낸 뒤 돌려준다(없으면 null — ShowAssets·ImportInto·
    // BeginCreate 공용). 고를 것이 없으면 대체 보이기를 부르고 다시 고른다. allowLocked가 거짓이면
    // 잠근 보기를 건너뛴다.
    AssetBrowsingProvider* RevealTarget(bool allowLocked) noexcept;
    // 모두 잠겨 찾아가지 못했다고 알린다(알림 서비스가 없으면 로그만).
    void NotifyAllLocked() noexcept;
    // 경로 선택기 바뀜을 받는다(고른 경로·OK 단추 켜짐). generation이 지금 대화상자 세대가
    // 아니면(닫힌 대화상자의 선택기) 무시한다.
    void KeepPathChoice(uint64 generation, StringView path, bool ready) noexcept;
    // 경로 대화상자가 닫혔다(OK면 done).
    void HandlePathDialogClosed(int32 result) noexcept;

    Allocator& allocator_;
    // 걸린 순서다 — 끝이 주 provider다.
    Array<UniquePtr<Entry>> entries_;
    FallbackRevealer fallback_;
    EditorNotifications* notifications_ = nullptr;
    ShellExtensions* extensions_ = nullptr;
    AssetPickerArgs pickerArgs_{};
    // 열린 경로 대화상자와 그 결과 받는 쪽·지금 고른 경로다.
    WeakPtr<ui::CustomDialog> pathDialog_{};
    PathDialogCallback pathDone_{};
    String pathChoice_;
    bool pathReady_ = false;
    bool pathDialogOpen_ = false;
    // 경로 대화상자 세대다(열 때·닫힐 때 오른다 — 닫힌 선택기의 늦은 알림을 거른다).
    uint64 pathGeneration_ = 0;
};

} // namespace rocks::editor
