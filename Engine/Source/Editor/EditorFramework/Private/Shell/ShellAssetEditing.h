#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>

namespace rocks {

struct AssetDiagnostic;

} // namespace rocks

namespace rocks::editor {

class AssetDocument;
class AutosaveService;
class EditCommands;
class EditorAssetSession;
class EditorLevelSession;

// 셸 에셋 편집 세션이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD151·33.10절 2). 에셋 세션
// 집합의 편집 기반(AssetEditing)을 쥐고 레벨 세션의 문서 표에 에셋 문서를 등록한다 — 레벨 세션의
// 편집 명령(EditCommands)이 에셋 문서도 쓴다. 일반 에셋 창(ST8d2b)과 에셋 편집기 모듈이 문서를
// 연다. 창을 닫아도 패키지는 열린 채(dirty 그대로) 남고, 나가기 물음(ST8d2c)이 dirty 패키지를
// 묻는다(UE 에셋 편집기와 같다). 저장은 셸 확장 등록부의 저장 전 hook 표를 거친다(preSave —
// MaterialEditor 5.4절, null이면 hook 없음 — 표는 이 객체보다 오래 산다). UI 스레드 전용이다.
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
    // 닫기 guard Busy, 할당 실패).
    Result<void> Start() noexcept;

    bool IsStarted() const noexcept {
        return editing_.IsStarted();
    }

    // id 에셋 문서를 연다(이미 열렸으면 그것). 패키지가 열리지 않았으면 집합에서 연다. 오류(진단은
    // failure): 시작 전 NotReady, 집합 Open의 오류(없는 id NotFound 등), 레벨 패키지
    // InvalidArgument(레벨은 레벨 세션 몫), AssetEditing::OpenDocument의 오류. 이 호출이 연
    // 패키지는 문서 열기가 실패하면 닫는다.
    Result<AssetDocument*> Open(AssetId id, AssetDiagnostic* failure = nullptr) noexcept;

    // id 패키지를 저장한다(에셋 세션 쓰기 구간 안). 성공하면 자동 저장 기록을 지운다. 오류(진단은
    // failure): 시작 전 NotReady, 쓰기 구간의 오류(다른 프로세스 잠금 Busy), AssetEditing::Save의
    // 오류.
    Result<void> Save(AssetId id, AssetDiagnostic* failure = nullptr) noexcept;

    // 문서를 닫는다(패키지는 열린 채 — 창 닫기). 오류는 AssetEditing::CloseDocument의 것이다.
    Result<void> CloseDocument(AssetDocument& document) noexcept;

    // 레벨 세션이 연 레벨 밖의 dirty 패키지 id를 out 끝에 붙인다(집합 순서 — 나가기 물음). 오류:
    // 할당 실패.
    Result<void> DirtyPackages(Array<AssetId>& out) const noexcept;

    // 자동 저장 서비스를 건다(null이면 뗀다 — 32장 STD141 확장). 편집 기반을 참여자로 걸고 저장
    // 뒤 ForgetPackage를 부른다. 오류: 참여자 걸기의 오류(할당 실패 — 걸리지 않은 채다).
    Result<void> SetAutosave(AutosaveService* autosave) noexcept;

    AssetEditing& Editing() noexcept {
        return editing_;
    }

    // 에셋 문서를 쓰는 편집 명령이다(레벨 세션의 것 — 문서 표가 같다).
    EditCommands& Commands() noexcept;

    EditorAssetSession& Assets() noexcept {
        return assets_;
    }

private:
    EditorAssetSession& assets_;
    EditorLevelSession& levels_;
    AssetEditing editing_;
    AutosaveService* autosave_ = nullptr;
};

} // namespace rocks::editor
