#pragma once

#include <AssetDatabase/AssetCopyUse.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AppliedEditsHold.h>
#include <EditorFramework/Shell/AssetPreviewWriter.h>
#include <EditorFramework/Shell/AssetShownState.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
struct EditorPackageInfo;

namespace platform {
class FileSystem;
} // namespace platform

} // namespace rocks

namespace rocks::editor {

class ShellUnsavedEditsHost;

// 저장하지 않은 에셋 변경을 viewport와 Tryout에 보인다(Docs/Design/RocksStrata 50장). dirty인
// 패키지를 `<Saved>/EditorPreview/<에셋 id>.<번호>.rasset`에 써서 에셋 원천이 저장된 파일 대신 읽게
// 한다. 어느 편집기가 고쳤는지는 보지 않는다. 고치는 도중(열린 거래)에는 SetShownWhileEditing으로
// 정한 에셋만 쓴다. 앞의 편집본이 화면에 나온 뒤 마지막 상태를 쓴다. 닫거나 undo로 되돌리면 저장된
// 모습으로 돌아간다.
//
// 레벨, 아직 파일이 없는 새 패키지, 읽기 전용 패키지는 다루지 않는다.
//
// 편집 창이 붙잡은 에셋(Hold)은 다르게 다룬다(Docs/Design/MaterialEditor 12.4절). 고친 내용은 창의
// 미리보기 에셋에만 보이고, 적용(ShowApplied)하거나 저장해야 레벨에 보인다.
//
// 사용 예(RunWindows):
//   ShellUnsavedEdits edits(allocator, packages, files, layout.SavedDirectory(), host);
//   edits.Start();
//   ... 프레임마다(에셋 이벤트를 처리한 뒤, 원천 Tick 앞): edits.Tick() ...
//   ... 저장된 에셋을 알릴 때: edits.ForgetSaved(changed); manager.RefreshAssets(changed); ...
//
// 수명: 생성자 인자는 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class ShellUnsavedEdits {
public:
    ShellUnsavedEdits(Allocator& allocator, EditorPackageSet& packages, platform::FileSystem& files,
                      StringView savedDirectory, ShellUnsavedEditsHost& host) noexcept;
    // 쓴 사본을 지운다(아직 읽는 파일은 다음 Start가 지운다).
    ~ShellUnsavedEdits() noexcept;

    ShellUnsavedEdits(const ShellUnsavedEdits&) = delete;
    ShellUnsavedEdits& operator=(const ShellUnsavedEdits&) = delete;

    // 지난 실행이 남긴 사본을 지우고 켠다. 실패하면 Error를 남기고 꺼진 채다(저장해야 화면이
    // 바뀐다). 두 번째 호출은 무동작이다.
    void Start() noexcept;

    // 바뀐 패키지를 쓰고, 닫혔거나 dirty가 아닌 패키지를 저장된 모습으로 돌린다.
    void Tick() noexcept;

    // 저장된 에셋의 편집본을 뗀다. 화면을 다시 읽히는 것은 부른 쪽 몫이다(ShellAssetRefresh가
    // 이어서 한 번만 알린다). 저장 뒤 또 고친 에셋은 편집본을 둔다 — 다음 Tick이 새로 쓴다.
    void ForgetSaved(Span<const AssetId> changed) noexcept;

    // 끄는 도중의 값도 보일 에셋을 정한다(머티리얼 인스턴스 — STD320). 붙잡은 에셋이면 미리보기
    // 에셋에만 보인다. 고치는 도중의 사본은
    // 저장할 때 맞추는 값을 맞추지 않고 쓰고, 끝나면 맞춰서 한 번 더 쓴다. 여러 번 켜도 하나다.
    // 오류: 할당 실패(끄기는 실패하지 않는다).
    Result<void> SetShownWhileEditing(AssetId asset, bool isShown) noexcept;

    // asset의 지금 상태를 적용한 상태로 붙잡는다. 그 뒤의 변경은 ShowApplied까지 레벨에 보이지
    // 않는다. preview는 색인에 없는 에셋이고, live이면 여기서 바로 asset의 사본이 된다. 사본을 쓸
    // 수 없으면(새 패키지·읽기 전용 — WhyNoPreview) HasPreview가 거짓이고 붙잡기는 성공한다. 오류:
    // 켜지 않았으면 NotReady, 열리지 않은 패키지 NotFound, 이미 붙잡았으면 AlreadyExists, 할당
    // 실패, base의 id와 writer 가운데 하나만 있으면 InvalidArgument. writer가 있으면 asset의 사본
    // 대신 writer가 쓴 에셋이 preview다. base가 있으면 preview를 쓰기 전에 그것도 쓴다.
    Result<void> Hold(AssetId asset, AssetId preview, bool live, AssetPreviewWriter writer = {},
                      AssetPreviewBase base = {}) noexcept;
    // 붙잡기를 풀고 미리보기 에셋을 거둔다. 적용하지 않은 변경은 다른 에셋처럼 보인다. 붙잡지
    // 않았으면 무동작이다.
    void Release(AssetId asset) noexcept;
    // 미리보기 에셋을 변경마다 다시 쓸지 정한다. 켜면 다음 Tick이 지금 상태로 맞춘다.
    void SetLive(AssetId asset, bool live) noexcept;
    // 첫 미리보기도 UpdatePreview만 쓴다(AppliedEditsHold::UpdateOnRequestOnly). 붙잡지 않았으면
    // 무동작이다.
    void UpdateOnRequestOnly(AssetId asset) noexcept;
    // 붙잡은 에셋의 미리보기를 지금 상태로 한 번 맞춘다(AppliedEditsHold::UpdatePreview). 오류:
    // 붙잡지 않았으면 NotFound, 쓸 수 없는 패키지면 DependencyFailed, 쓰기 실패.
    Result<bool> UpdatePreview(AssetId asset,
                               PreviewChange change = PreviewChange::Edited) noexcept;
    // 미리보기 에셋을 어떻게 보이는지 정한다(머티리얼 창의 스킨 메시와 보는 노드). 바뀌면 같은
    // 사본을 다시 읽히므로 SetLive(false)여도 편집은 보이지 않는다. 다만 새로 볼 노드는 낡은 사본에
    // 없을 수 있어, 그때는 SetLive(false)여도 사본을 한 번 새로 쓴다(고치는 도중이면 끝난 뒤 Tick이
    // 쓴다). 사본이 아직 없으면 쓸 때 넘긴다. 오류: 붙잡지 않았으면 NotFound, 새로 써야 하는데 쓸
    // 수 없는 패키지면 DependencyFailed, 쓰기 실패(Error 로그). 새로 볼 노드를 넘기지 못했으면 앞의
    // use 그대로이고, 그 밖에는 다음에 사본을 쓸 때 다시 넘긴다.
    Result<void> SetUse(AssetId asset, const AssetCopyUse& use) noexcept;
    // 다음 Tick이 바탕과 미리보기 에셋을 다시 쓴다(AppliedEditsHold::RenewPreview). 붙잡지
    // 않았으면 무동작이다.
    void RenewPreview(AssetId asset) noexcept;
    // 적용한 뒤 바뀌었는가다(붙잡지 않았으면 거짓).
    bool HasUnapplied(AssetId asset) const noexcept;
    // 미리보기 에셋을 읽을 수 있는가다.
    bool HasPreview(AssetId asset) const noexcept;
    // 붙잡은 에셋의 지금 상태를 적용한 상태로 하고 레벨에 보인다. preview가 Keep이 아니면 미리보기
    // 에셋에도 보인다. 저장된 상태와 같으면 레벨은 저장된 파일을 읽는다. 오류: 붙잡지 않았으면
    // NotFound, 고치는 도중 Busy, 쓰기 실패. 실패하면 적용한 상태는 그대로다.
    Result<void> ShowApplied(AssetId asset, ApplyPreview preview = ApplyPreview::Update) noexcept;
    // 붙잡은 에셋의 지금 상태를 적용한 상태로 적기만 한다(저장한 뒤, 적용한 상태로 되돌린 뒤).
    // isShown이면 레벨이 이미 그 상태를 보이고 있어 다시 쓰지 않는다.
    void AcceptCurrent(AssetId asset, bool isShown) noexcept;

    // asset의 저장하지 않은 편집을 사본으로 쓸 수 없는 까닭이다(ShellAppliedEdits::WhyUnshown).
    UnshownEditsReason WhyUnshown(AssetId asset) const noexcept;

    // 붙잡은 asset의 미리보기를 쓰지 못하는 까닭이다(붙잡지 않았으면 None).
    UnshownEditsReason WhyNoPreview(AssetId asset) const noexcept;

    // 다음 Tick이 할 일이 있는가다(셸이 유휴 대기를 줄인다).
    bool HasPendingWork() const noexcept;

    // 쓴 편집본이 아직 화면에 가지 않았는가다(알리기 전, 원천의 준비, 새로 읽는 중). 새로 볼 노드
    // 때문에 곧 쓸 사본도 센다.
    bool IsUpdating() const noexcept;

    // 에셋을 고치는 도중인가다(열린 거래, 끝나지 않은 끌기). 끝나면 편집본을 쓴다.
    bool IsEditing() const noexcept;

    // viewport가 asset의 저장된 모습 대신 보이는 편집본의 번호다. 0이면 저장된 모습이다. 저장된
    // 모습으로 돌리는 중이면 ReturningVersion이다(썸네일이 옛 그림을 저장된 내용으로 남기지
    // 않는다 — 52장 STD345).
    static constexpr uint64 ReturningVersion = NumericLimits<uint64>::Max();
    uint64 VersionOf(AssetId asset) const noexcept;
    // viewport가 보이는 asset이 지금 문서와 같은가다. 열리지 않은 에셋은 SavedOnly다.
    AssetShownState ShownState(AssetId asset) const noexcept;
    // VersionOf의 답이 바뀔 때마다 오른다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    // 편집본을 쓰려고 한 패키지 하나다.
    struct Edit {
        explicit Edit(Allocator& allocator) noexcept : path(allocator) {
        }

        AssetId asset;
        // 마지막으로 쓰려고 한 패키지와 세대다(실패해도 적는다 — 같은 세대를 다시 하지 않는다).
        ObjectHandle package;
        uint64 generation = 0;
        // 원천이 읽는 사본이다(성공한 적이 없으면 비어 있다).
        String path;
        // path의 번호다(path가 비면 0).
        uint64 version = 0;
        // 고치는 도중에 맞추지 않고 쓴 사본이다. 끝나면 맞춰서 다시 쓴다.
        bool isUnprepared = false;
        // path가 package·generation의 상태인가다(마지막 쓰기가 실패했으면 거짓이다).
        bool isCurrent = false;
    };

    // 편집 창이 붙잡은 에셋 하나다.
    struct Held {
        explicit Held(Allocator& allocator) noexcept : preview(allocator), base(allocator) {
        }

        AssetId asset;
        // 적용한 상태의 패키지와 세대다.
        ObjectHandle package;
        uint64 generation = 0;
        // 미리보기 에셋의 사본이다(asset이 미리보기 에셋 id다).
        Edit preview;
        // 미리보기 에셋을 쓰는 이다(묶이지 않았으면 asset의 사본을 쓴다).
        AssetPreviewWriter writer;
        // 미리보기 에셋의 바탕이다(asset이 null이면 없다). package와 generation은 쓰지 않는다.
        Edit base;
        AssetPreviewWriter baseWriter;
        // 바탕을 읽히는 방식이다. use와 다르면 아직 넘기지 않았다.
        AssetCopyUse baseUse{};
        // 바탕을 새로 써야 한다. 쓰지 못하면 다음에 미리보기를 쓸 때 다시 한다.
        bool needsBase = true;
        // 미리보기 에셋을 어떻게 보이는가다.
        AssetCopyUse use{};
        bool live = true;
        // live가 아닐 때, 아직 쓰지 못한 첫 사본을 Tick이 쓰는가다.
        bool writesFirst = true;
        // live가 아니어도 사본을 한 번 새로 쓴다(새로 볼 노드가 낡은 사본에 없을 수 있다).
        bool needsCopy = false;
        // 바탕과 미리보기를 만드는 데 쓴 다른 에셋이 바뀌었다. live가 아니어도 다시 쓴다.
        bool isStale = false;
        // 마지막 쓰기가 실패해 사본이 더 앞의 상태다.
        bool isBehind = false;
    };

    usize FindEdit(AssetId asset) const noexcept;
    usize FindHeld(AssetId asset) const noexcept;
    // 붙잡혀 있고 적용하지 않은 변경이 있어 레벨에 보이지 않는 패키지인가다.
    bool IsFrozen(const EditorPackageInfo& package) const noexcept;
    // package의 사본을 쓰지 못하게 하는 상태다. None이어도 레벨이면 쓰지 못한다.
    static UnshownEditsReason CopyProblemOf(const EditorPackageInfo& package) noexcept;
    // held의 미리보기를 쓰지 못하게 하는 상태다. 쓰기 보호한 에셋도 writer가 만드는 미리보기는
    // 볼 수 있다(파일 그대로의 모습을 보일 다른 길이 없다).
    static UnshownEditsReason PreviewProblemOf(const Held& held,
                                               const EditorPackageInfo& package) noexcept;
    bool CanPreview(const Held& held, const EditorPackageInfo& package) const noexcept;
    // 사본을 쓸 수 있는 패키지인가다.
    bool CanCopy(const EditorPackageInfo& package) const noexcept;
    // 붙잡은 에셋의 미리보기 사본을 지금 다시 써야 하는가다.
    bool NeedsPreview(const Held& held) const noexcept;
    // held의 미리보기 사본을 package의 지금 상태로 쓰려고 했는가다(실패도 센다). 다시 쓰라고 한
    // 것과 끝나면 맞춰 쓸 것은 아니다.
    bool IsCurrent(const Held& held, const EditorPackageInfo& package) const noexcept;
    void WritePreviews() noexcept;
    // 새로 볼 노드나 다른 에셋의 바뀜 때문에 사본을 곧 쓰는가다.
    bool OwesPreview(const Held& held) const noexcept;
    // held의 미리보기 사본을 쓴다. 실패는 Warning으로도 남긴다.
    Result<void> WritePreview(Held& held) noexcept;
    // 지금 상태의 새 사본으로 held.use를 넘긴다. 고치는 도중이면 Tick에 맡긴다.
    Result<void> ShowNewCopy(Held& held, const EditorPackageInfo* package) noexcept;
    // 쓴 사본을 held.use로 다시 읽힌다.
    Result<void> ReusePreview(Held& held) noexcept;
    // held의 바탕이 있으면 쓸 것은 쓰고 held.use로 읽힌다.
    Result<void> UpdateBase(Held& held) noexcept;
    // held의 미리보기 에셋이나 바탕을 떼고 파일을 버린다.
    void DropPreviewCopy(AssetId asset, Edit& copy) noexcept;
    // asset을 edit의 새 사본으로 쓰고 읽게 한다. held가 있으면 edit은 그 미리보기 에셋이다.
    Result<void> WriteCopyOf(AssetId asset, Edit& edit, Held* held) noexcept;
    // 새 번호의 파일을 만들어 edit이 읽는 것을 바꾼다. held가 있으면 edit은 그 미리보기 에셋이나
    // 바탕이다. 실패하면 앞의 파일 그대로다.
    Result<void> ReplaceCopy(AssetId asset, Edit& edit, const Held* held) noexcept;
    // 저장할 때 맞추는 값을 맞춘다. 그 일이 세대를 올리면 이미 맞춘 상태들도 따라 올린다.
    Result<void> Prepare(AssetId asset) noexcept;
    // 고치는 도중이라 asset의 사본을 미루는가다.
    bool WaitsForEdit(AssetId asset) const noexcept;
    // 편집본으로 보일 수 있는 패키지인가다.
    bool IsShowable(const EditorPackageInfo& package) const noexcept;
    // 지금 상태를 아직 쓰지 않았고 지금 쓸 수 있는가다.
    bool NeedsCopy(const EditorPackageInfo& package) const noexcept;
    // asset의 항목 번호를 out에 둔다(없으면 만든다).
    Result<void> FindOrAddEdit(AssetId asset, usize& out) noexcept;
    // at의 편집본을 떼고 화면을 다시 읽히게 적는다. 실패하면 그대로다.
    Result<void> ReturnToSaved(usize at) noexcept;
    // at의 편집본을 떼고 항목을 지운다. 실패하면 그대로다.
    Result<void> DropEdit(usize at) noexcept;
    void DropFinished() noexcept;
    void WriteChanged() noexcept;
    void SendRefresh() noexcept;
    void DeleteUnread() noexcept;
    void DeleteFile(StringView path) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    platform::FileSystem& files_;
    StringView savedDirectory_;
    ShellUnsavedEditsHost& host_;
    String directory_;
    Array<Edit> edits_;
    Array<Held> held_;
    // 고치는 도중에도 보이는 에셋이다.
    Array<AssetId> shownWhileEditing_;
    // 다 쓴 사본이다(원천이 읽지 않게 되면 지운다).
    Array<String> retired_;
    // 아직 viewport에 알리지 못한 에셋이다.
    Array<AssetId> refresh_;
    uint64 nextNumber_ = 1;
    uint64 revision_ = 0;
    // 마지막으로 남긴 오류다(같은 오류가 이어지면 다시 남기지 않는다).
    ErrorCode reportedRefresh_ = ErrorCode::None;
    ErrorCode reportedDrop_ = ErrorCode::None;
    ErrorCode reportedAdd_ = ErrorCode::None;
    bool started_ = false;
};

} // namespace rocks::editor
