#pragma once

#include <AssetDatabase/AssetCopyUse.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class ShellAppliedEdits;
enum class UnshownEditsReason : uint8;

// 적용할 때 미리보기 에셋도 맞추는지다.
enum class ApplyPreview : uint8 {
    Update,
    // 미리보기 에셋은 지금 보이는 그대로 둔다. 무엇을 언제 보일지 창이 정할 때 쓴다(UpdatePreview).
    Keep
};

// 미리보기 에셋과 견주어 무엇이 바뀌었는지다(UpdatePreview).
enum class PreviewChange : uint8 {
    // 사용자의 편집이다. 이미 보인 편집이면 다시 쓰지 않는다.
    Edited,
    // 편집 없이 넣은 값이 바뀌었다(컴파일한 프로그램). 편집 세대로는 알 수 없으므로 늘 다시 쓴다.
    Derived
};

// 편집 창이 붙잡은 에셋이다(Docs/Design/MaterialEditor 12.4절 — ShellAppliedEdits::Hold가 만든다).
// 붙잡은 동안 고친 내용은 창의 미리보기 에셋에만 보이고, Apply해야 레벨과 Tryout에 보인다. 저장은
// 적용으로 친다. 놓으면(Reset·소멸) 미리보기 에셋이 사라지고, 적용하지 않은 변경이 남아 있으면 다른
// 에셋처럼 바로 보인다. 옮길 수 있고 복사할 수 없다.
//
// 수명: 문서를 닫기 전에(창 내용의 release) 놓는다. 셸 UI 스레드 전용이다.
//
// 사용 예(에셋 편집기 공장과 release):
//   auto held = args.appliedEdits->Hold(material, previewId, settings.livePreview);
//   ... component.SetMaterial(0, held.Value().HasPreview() ? previewId : material) ...
//   if (discards) { (void)hold.Revert("Discard Material Changes"); }
//   hold.Reset();
class ROCKS_EDITORFRAMEWORK_API AppliedEditsHold {
public:
    AppliedEditsHold() noexcept = default;
    AppliedEditsHold(AppliedEditsHold&& other) noexcept;
    AppliedEditsHold& operator=(AppliedEditsHold&& other) noexcept;
    AppliedEditsHold(const AppliedEditsHold&) = delete;
    AppliedEditsHold& operator=(const AppliedEditsHold&) = delete;
    ~AppliedEditsHold() noexcept;

    bool IsActive() const noexcept {
        return owner_ != nullptr;
    }

    // 미리보기 에셋을 읽을 수 있는가다. 거짓이면(새 패키지·읽기 전용) 창은 원래 에셋을 보인다.
    bool HasPreview() const noexcept;
    // 미리보기 에셋을 쓸 수 없는 까닭이다(놓았으면 None).
    UnshownEditsReason WhyNoPreview() const noexcept;
    // 적용한 뒤 바뀌었는가다. undo로 돌아와도 바뀐 것으로 친다(UE도 undo 뒤 Apply가 켜진다).
    bool HasUnapplied() const noexcept;
    // 미리보기 에셋이 변경을 따라가는지 정한다. 켜면 바로 지금 상태로 맞춘다.
    void SetLive(bool live) noexcept;
    // SetLive(false)와 같고, 아직 쓰지 못한 첫 미리보기도 스스로 쓰지 않는다. 검사를 통과한 것만
    // 보이는 창이 붙잡은 바로 뒤에 부른다. 저장한 적 없는 에셋의 첫 미리보기는 저장한 뒤 창의
    // UpdatePreview가 쓴다. RenewPreview와 새로 볼 노드(SetUse)는 그대로 다시 쓴다. SetLive(true)가
    // 되돌린다.
    void UpdateOnRequestOnly() noexcept;
    // 미리보기 에셋을 지금 상태로 한 번 맞춘다. SetLive(false)로 두고, 고친 것을 스스로 검사한 뒤
    // 보이는 창이 쓴다(Docs/Design/AnimationGraph 21.4절). change가 Edited면 이미 맞을 때 쓰지
    // 않는다. 편집 없이 바뀐 값이 있으면 Derived를 준다. 결과가 거짓이면 아직 맞출 수 없다: 고치는
    // 도중이거나, 앞에 쓴 미리보기가 화면에 나오는 중이다. 그때는 다음 프레임에 다시 부른다.
    //
    //   if (needsPreview && checked.IsOk()) {
    //       auto updated = hold.UpdatePreview();
    //       needsPreview = updated.IsOk() && !updated.Value();
    //   }
    //
    // 오류: 놓았으면 NotReady, 미리보기를 쓸 수 없는 에셋(WhyNoPreview)이면 DependencyFailed, 사본
    // 쓰기 실패(Warning 로그). 쓰지 못했으면 미리보기는 앞의 모습이고, 다시 부르면 다시 쓴다.
    Result<bool> UpdatePreview(PreviewChange change = PreviewChange::Edited) noexcept;
    // 미리보기 에셋을 어떻게 보이는지 정한다. 색인에 없는 미리보기 에셋은 아무도 쓰지 않으므로,
    // 보이는 에셋이 쓰는 셰이더(스킨 메시의 정점 입력)를 use.shownOn으로 알린다. use.previewNode가
    // 있으면 에셋 전체 대신 그 그래프 노드의 결과를 보인다. 새로 볼 노드를 정하면
    // SetLive(false)여도 미리보기를 지금 상태로 한 번 맞춘다. 원래 에셋의 값은 바뀌지 않는다.
    // 오류: 놓았으면 NotReady, 맞춰야 하는데 찾지 못한 에셋을 가리키면 DependencyFailed, 사본 쓰기
    // 실패(Error 로그). 새로 볼 노드에서 실패하면 앞에 보이던 대로이고, 그 밖에는 다음에 사본을 쓸
    // 때 다시 넘긴다.
    Result<void> SetUse(const AssetCopyUse& use) noexcept;
    // 미리보기 에셋을 만드는 데 쓴 다른 에셋이 바뀌었다. 다음 프레임에 바탕(AssetPreviewBase)과
    // 미리보기를 모두 다시 쓴다. 고치는 도중이면 끝난 뒤에 쓴다. SetLive(false)여도 쓰므로, 그때는
    // 이 에셋의 변경도 함께 보인다. 놓았으면 무동작이다.
    void RenewPreview() noexcept;
    // 바뀐 미리보기가 아직 화면에 가지 않았는가다(사본 쓰기, 쿠킹, 로드 — 다른 에셋을 새로 읽는
    // 동안에도 참일 수 있다). 붙잡지 않았으면 거짓이다.
    bool IsUpdating() const noexcept;
    // 지금 상태를 적용한다. preview가 Keep이 아니면 미리보기도 맞춘다. 오류: 놓았으면 NotReady,
    // 고치는 도중 Busy, 사본 쓰기 실패. 실패하면 적용한 상태는 그대로다.
    Result<void> Apply(ApplyPreview preview = ApplyPreview::Update) noexcept;
    // 에셋을 적용한 상태로 되돌린다. title의 실행 취소 단계 하나다. 적용하지 않은 변경이 없으면
    // 무동작 성공이다. 오류: 놓았거나 적용한 상태를 떠 두지 못했으면 NotReady,
    // TransactionHistory::RestoreObject의 오류. 실패하면 문서는 그대로다(Error 로그).
    Result<void> Revert(StringView title) noexcept;
    // 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class ShellAppliedEdits;

    AppliedEditsHold(ShellAppliedEdits& owner, AssetId asset) noexcept
        : owner_(&owner), asset_(asset) {
    }

    ShellAppliedEdits* owner_ = nullptr;
    AssetId asset_{};
};

} // namespace rocks::editor
