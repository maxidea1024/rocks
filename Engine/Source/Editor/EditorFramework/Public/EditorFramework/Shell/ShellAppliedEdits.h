#pragma once

#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <EditorFramework/Shell/AppliedEditsHold.h>
#include <EditorFramework/Shell/AssetPreviewWriter.h>
#include <EditorFramework/Shell/AssetShownState.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks::editor {

class AssetEditing;
class ShellUnsavedEdits;

// 저장하지 않은 편집을 viewport에 보일 수 없는 까닭이다. 저장된 판이 보인다.
enum class UnshownEditsReason : uint8 {
    // 보이거나, 보일 편집이 없다.
    None,
    // 한 번도 저장하지 않았거나 파일이 사라졌다.
    NoFile,
    // 저장할 수 없는 파일이다(쓰기 보호한 콘텐츠, 더 새 버전이 쓴 파일).
    ReadOnly,
    // 가리키는 에셋을 찾지 못했다.
    MissingReference
};

// 적용해야 레벨에 보이는 편집기(머티리얼·머티리얼 함수)가 쓰는 셸 서비스다(Docs/Design/
// MaterialEditor 12.4절). 에셋마다 적용한 상태를 떠 두었다가 되돌리고, 화면에 보이는 일은
// ShellUnsavedEdits에 시킨다. 편집기는 AssetEditorArgs::appliedEdits로 받는다.
//
// 수명: 생성자 인자와 이 객체가 모든 AppliedEditsHold보다 오래 산다. 셸 UI 스레드 전용이다.
//
// 사용 예: AppliedEditsHold 참고.
class ROCKS_EDITORFRAMEWORK_API ShellAppliedEdits final : public AppliedAssetReader {
public:
    ShellAppliedEdits(Allocator& allocator, AssetEditing& editing,
                      ShellUnsavedEdits& edits) noexcept;
    ~ShellAppliedEdits() noexcept;

    ShellAppliedEdits(const ShellAppliedEdits&) = delete;
    ShellAppliedEdits& operator=(const ShellAppliedEdits&) = delete;

    // 열린 asset의 지금 상태를 적용한 상태로 붙잡고, 색인에 없는 id preview를 그 사본으로 만든다.
    // writer가 있으면 사본 대신 writer가 쓴 에셋이고, base가 있으면 그 에셋의 부모도 함께 쓴다.
    // 에셋 하나는 한 번만 붙잡는다. 오류: 화면 갱신이 켜지지 않았으면(사람 없는 실행) NotReady,
    // 열리지 않은 에셋 NotFound, 이미 붙잡았으면 AlreadyExists, 할당 실패. 적용한 상태를 뜨지
    // 못하면 Error 로그를 남기고 성공한다 — 그때 Revert가 실패한다.
    Result<AppliedEditsHold> Hold(AssetId asset, AssetId preview, bool live,
                                  AssetPreviewWriter writer = {},
                                  AssetPreviewBase base = {}) noexcept;

    // asset을 붙잡은 편집기에 적용하지 않은 편집이 있는가다(붙잡지 않았으면 거짓). 그 에셋을 읽는
    // 다른 편집기(머티리얼 인스턴스 창)가 적용할 때까지 기다리는 데 쓴다.
    bool HasUnapplied(AssetId asset) const noexcept;

    // 적용하지 않은 편집이 있으면 적용한 상태를 담은 임시 패키지다. 붙잡기를 놓아도 사라진다.
    Result<ObjectHandle> OpenApplied(AssetId asset) noexcept override;
    EditorPackageStamp StampApplied(AssetId asset) const noexcept override;

    // asset의 저장하지 않은 편집이 화면에 보이지 않는 까닭이다. 편집이 바로 보이는 에셋(머티리얼
    // 인스턴스)의 창이 저장된 판을 보인다고 알리는 데 쓴다. 열리지 않은 에셋이면 None이다.
    UnshownEditsReason WhyUnshown(AssetId asset) const noexcept;

    // asset의 값을 끄는 도중에도 화면에 보인다(Docs/Design/RocksStrata 50장 STD320). 편집이 바로
    // 보이는 에셋(머티리얼 인스턴스)의 창이 여는 동안 켜고 닫을 때 끈다. 붙잡은 에셋(머티리얼 함수
    // 인스턴스)이면 끄는 도중의 값이 미리보기에만 보인다. 사본을 하나씩 쿠킹하므로 쿠킹이 빠른
    // 에셋에만 쓴다. 오류: 할당 실패(끄기는 실패하지 않는다).
    Result<void> SetShownWhileEditing(AssetId asset, bool isShown) noexcept;

    // viewport가 보이는 asset이 지금 문서와 같은가다. 붙잡지 않은 에셋도 묻는다(메시 편집기 등).
    // 화면의 번호로 문서를 고치는 명령이 부른다:
    //   if (args.appliedEdits->ShownState(mesh) == AssetShownState::Current) { ... }
    AssetShownState ShownState(AssetId asset) const noexcept;

    // 저장된 에셋의 적용한 상태를 저장한 상태로 옮긴다. 셸이 프레임마다 ShellUnsavedEdits::Tick
    // 앞에서 부른다.
    void Tick() noexcept;

private:
    friend class AppliedEditsHold;

    // 붙잡은 에셋 하나다.
    struct Entry {
        AssetId asset;
        ObjectCapture applied;
        // applied를 뜬 때의 저장 수다.
        uint64 saves = 0;
        // applied를 뜬 때의 패키지 상태다.
        EditorPackageStamp stamp;
        // applied를 담은 임시 패키지다(읽는 쪽이 처음 물을 때 만든다).
        RootRef<Object> snapshot;
    };

    Entry* Find(AssetId asset) noexcept;
    // 지금 상태를 entry에 뜬다. 실패하면 Error를 남기고 비운다.
    void Capture(Entry& entry) noexcept;
    Result<void> Apply(AssetId asset, ApplyPreview preview) noexcept;
    Result<void> Revert(AssetId asset, StringView title) noexcept;
    void Release(AssetId asset) noexcept;
    Result<void> MakeSnapshot(Entry& entry) noexcept;
    void DropSnapshot(Entry& entry) noexcept;

    AssetEditing& editing_;
    ShellUnsavedEdits& edits_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
