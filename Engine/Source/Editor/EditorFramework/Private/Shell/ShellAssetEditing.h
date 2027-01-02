#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>

namespace rocks {

struct AssetDiagnostic;

} // namespace rocks

namespace rocks::editor {

class AssetDocument;
class AutosaveService;
class EditCommands;
class EditorAssetSession;
class EditorLevelSession;
class EditorNotifications;

// 셸 에셋 편집 세션이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD151·33.10절 2). 에셋 세션
// 집합의 편집 기반(AssetEditing)을 쥐고 레벨 세션의 문서 표에 에셋 문서를 등록한다 — 레벨 세션의
// 편집 명령(EditCommands)이 에셋 문서도 쓴다. 일반 에셋 창(ST8d2b)과 에셋 편집기 모듈이 문서를
// 연다. 창을 닫아도 패키지는 열린 채(dirty 그대로) 남고, 나가기 물음(ST8d2c)이 dirty 패키지를
// 묻는다(UE 에셋 편집기와 같다). 저장은 셸 확장 등록부의 저장 전 hook 표를 거친다(preSave —
// MaterialEditor 5.4절, null이면 hook 없음 — 표는 이 객체보다 오래 산다). 그래프 편집 기반
// (GraphEditing·GraphCommands — MaterialEditor 5.6절)도 하나씩 가진다. 시작 순서는 AssetEditing →
// GraphEditing → GraphCommands이고 부수는 순서는 그 반대다. UI 스레드 전용이다.
//
// 사용 예:
//   ShellAssetEditing editing(allocator, assets.Session(), levels.Session());
//   if (auto started = editing.Start(); !started) { /* 에셋 편집 없음 */ }
//   auto document = editing.Open(id);
//   ... levels.Session().Commands()로 편집 ...
//   (void)editing.Save(id);
//
// 수명: 에셋 세션·레벨 세션은 이 객체보다 오래 산다(레벨 세션의 문서 표에 등록하므로 레벨
// 세션보다 먼저 부순다). 자동 저장 서비스는 SetAutosave(nullptr)까지 산다.
class ShellAssetEditing final {
public:
    ShellAssetEditing(Allocator& allocator, EditorAssetSession& assets, EditorLevelSession& levels,
                      const AssetPreSaveHooks* preSave = nullptr) noexcept;
    ~ShellAssetEditing() noexcept;

    ShellAssetEditing(const ShellAssetEditing&) = delete;
    ShellAssetEditing& operator=(const ShellAssetEditing&) = delete;

    // 편집 기반을 시작한다. 오류: AssetEditing::Start의 오류(이미 시작 InvalidArgument, 집합에 다른
    // 닫기 guard Busy, 할당 실패 — 그래프 기반도 만들지 않는다). AssetEditing 뒤 그래프 기반을
    // 만들거나 시작하지 못하면(할당 실패) Error 로그 한 줄이고 둘 다 null인 채 성공이다(일반 에셋
    // 창은 그대로 쓴다).
    Result<void> Start() noexcept;

    bool IsStarted() const noexcept {
        return editing_.IsStarted();
    }

    // id 에셋 문서를 연다(이미 열렸으면 그것). 패키지가 열리지 않았으면 집합에서 연다. 오류(진단은
    // failure): 시작 전 NotReady, 집합 Open의 오류(없는 id NotFound 등), 레벨 패키지
    // InvalidArgument(레벨은 레벨 세션 몫), AssetEditing::OpenDocument의 오류. 이 호출이 연
    // 패키지는 문서 열기가 실패하면 닫는다. 쓸 수 없는 콘텐츠(`/Engine` — IsEditableContentMount
    // 거짓)의 패키지는 읽기 전용으로 표시한다(MaterialEditor 5.7절 ME1b4 세부 2 — 문서·Save·편집
    // 명령이 따른다).
    Result<AssetDocument*> Open(AssetId id, AssetDiagnostic* failure = nullptr) noexcept;

    // id 패키지를 저장한다(에셋 세션 쓰기 구간 안). 저장한 패키지의 자동 저장 기록을 지운다.
    // 재임포트가 id보다 먼저 저장하라고 한 패키지도 함께 저장하고 그 id를 alsoSaved에 둔다(실패해도
    // 이미 저장한 것은 저장된 채이고 거기 있다 — Docs/Design/MeshEditor 10.11절 4). 부르는 쪽은
    // 사용자가 고르지 않은 것을 ReportAlsoSaved로 알린다. 오류(진단은 failure): 시작 전 NotReady,
    // 쓰기 구간의 오류(다른 프로세스 잠금 Busy), AssetEditing::Save의 오류. approvedDrops는 버려도
    // 되는 끊긴 참조다(ShellMissingReferences의 답 — 함께 저장하는 패키지에도 쓴다).
    //
    // 사용 예:
    //   Array<AssetId> also(allocator);
    //   auto saved = editing.Save(id, &failure, &also);
    //   editing.ReportAlsoSaved(id, also.View(), static_cast<bool>(saved));
    Result<void> Save(AssetId id, AssetDiagnostic* failure = nullptr,
                      Array<AssetId>* alsoSaved = nullptr,
                      Span<const EditorApprovedDrop> approvedDrops = {}) noexcept;

    // 사용자가 고른 id와 함께 저장된 다른 패키지를 알린다: 경로마다 Info 로그 한 줄, id도
    // 저장됐으면 알림 하나("Saved Rock and 2 other assets"). also가 비면 아무것도 하지 않는다.
    // 알림을 띄우지 못해도(목록 없음·할당 실패) 로그는 남는다.
    void ReportAlsoSaved(AssetId id, Span<const AssetId> also, bool saved) noexcept;

    // 함께 저장·재임포트 알림을 띄울 곳이다(null이면 로그만). 이 객체보다 오래 살거나 null로 뗀다.
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 알림을 띄울 곳이다(없으면 null).
    EditorNotifications* Notifications() const noexcept {
        return notifications_;
    }

    // 열린 패키지 id의 지금 논리 경로다(색인 경로가 먼저 — 이동·이름 바꾸기를 따른다, 저장하지 않은
    // 새 패키지는 집합의 첫 저장 경로). 열리지 않았고 색인에도 없으면 빈 view다. 다음 색인·집합
    // 변경까지 산다.
    StringView PathOf(AssetId id) const noexcept;
    // id를 저장하다 먼저 저장할 다른 에셋(saveFirst)이 실패했으면 그 에셋의 논리 경로다. id 자신의
    // 실패면 빈 view다. 실패 문구가 사용자가 고를 파일을 잘못 가리키지 않게 한다.
    StringView FailedFirstPath(AssetId id, const AssetDiagnostic& failure) const noexcept;

    // 문서의 열린 그래프 bracket(GraphCommands::CancelDocumentInteractions)과 값
    // 끌기(EditCommands:: CancelDocumentDrags)를 취소한다. 그것을 끝낼 화면을 놓은 뒤에 부른다(창
    // 내용 다시 만들기). 끌던 값은 시작 값으로 돌아간다. 오류: 취소 실패(그 오류).
    Result<void> CancelInteractions(const AssetDocument& document) noexcept;

    // 문서를 닫는다(패키지는 열린 채 — 창 닫기). 셸의 유일한 문서 닫기 경로다: 열린 편집을 먼저
    // 취소한다(CancelInteractions). 오류: 취소 실패(그 오류 — 문서는 열린 채다),
    // AssetEditing::CloseDocument의 오류.
    Result<void> CloseDocument(AssetDocument& document) noexcept;

    // 레벨 세션이 연 레벨 밖의 dirty 패키지 id를 out 끝에 붙인다(집합 순서 — 나가기 물음).
    // 저장할 수 없는 패키지(readOnly·writeProtected)는 뺀다(MaterialEditor 5.7절 ME1b4 세부 1).
    // 오류: 할당 실패.
    Result<void> DirtyPackages(Array<AssetId>& out) const noexcept;

    // 자동 저장 서비스를 건다(null이면 뗀다 — 32장 STD141 확장). 편집 기반을 참여자로 걸고 저장
    // 뒤 ForgetPackage를 부른다. 오류: 참여자 걸기의 오류(할당 실패 — 걸리지 않은 채다).
    Result<void> SetAutosave(AutosaveService* autosave) noexcept;

    AssetEditing& Editing() noexcept {
        return editing_;
    }

    // 그래프 편집 기반이다(편집기 공장 인자 — MaterialEditor 5.6절). 시작 전이거나 만들지 못했으면
    // null이다.
    GraphEditing* Graphs() noexcept {
        return graphs_.Get();
    }

    GraphCommands* GraphCommandsOf() noexcept {
        return graphCommands_.Get();
    }

    // 에셋 문서를 쓰는 편집 명령이다(레벨 세션의 것 — 문서 표가 같다).
    EditCommands& Commands() noexcept;

    // 열린 레벨의 세션이다.
    const EditorLevelSession& Levels() const noexcept {
        return levels_;
    }

    EditorAssetSession& Assets() noexcept {
        return assets_;
    }

private:
    // 저장한 id의 자동 저장 기록을 지운다(실패는 Warning — 다음 자동 저장이 지운다).
    void ForgetAutosave(AssetId id) noexcept;

    // 그래프 기반을 만들고 시작한다(Start가 AssetEditing 뒤에 부른다). 실패하면 둘 다 null이다.
    Result<void> StartGraphs() noexcept;

    EditorAssetSession& assets_;
    EditorLevelSession& levels_;
    Allocator& allocator_;
    AssetEditing editing_;
    // 선언 순서가 부수는 순서의 반대다(GraphCommands → GraphEditing → AssetEditing).
    UniquePtr<GraphEditing> graphs_;
    UniquePtr<GraphCommands> graphCommands_;
    AutosaveService* autosave_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
};

} // namespace rocks::editor
