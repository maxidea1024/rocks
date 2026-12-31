#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AppliedEditsHold.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 지금 문서의 상태다. 창의 편집 클래스가 준다.
struct AnimationEditState {
    // 편집마다 커지는 번호다. 실행 취소도 편집이다.
    uint64 revision = 0;
    // 문제가 없어 재생할 수 있는지다.
    bool isPlayable = false;
    // 끄는 중인지다. 그동안의 값은 확정되지 않았다.
    bool isChanging = false;
};

struct AnimationAppliedEditsArgs {
    // 셸 서비스다. 없으면 원래 에셋을 재생한다. Stop까지 산다.
    ShellAppliedEdits* edits = nullptr;
    AssetId asset{};
    // 에셋 종류마다 다른 이름이다. 미리 보기 에셋의 id를 이것과 asset으로 만든다. 에셋마다 늘 같아
    // 창을 다시 열어도 쿠킹 결과가 쌓이지 않는다.
    StringView previewDomain{};
};

// 컴파일이 없는 애니메이션 에셋의 적용한 상태다(Docs/Design/AnimationBlend 10.7.5, 10.11.4절). 창이
// 열린 동안 고친 내용은 미리 보기 에셋에만 가고, 저장해야 레벨에 보인다. 문제가 없는 편집만 미리
// 보기에 쓰므로, 문제가 있는 동안에는 앞의 것이 계속 재생된다. 블렌드와 컴포지션의 창이 쓴다.
//
// 사용 예(창의 미리 보기):
//   (void)applied.Start({.edits = editor.appliedEdits, .asset = blend, .previewDomain =
//   "MyEditor.Preview"},
//                       state);
//   applied.Update(state);                       // 프레임마다
//   const AssetId played = applied.ShownAsset(); // 비어 있으면 아직 재생할 것이 없다
//   applied.Stop();                              // 그것을 재생하는 컴포넌트를 부순 뒤
//
// 스레드: UI 스레드 전용이다.
class AnimationAppliedEdits final {
public:
    AnimationAppliedEdits() noexcept = default;
    ~AnimationAppliedEdits() noexcept;

    AnimationAppliedEdits(const AnimationAppliedEdits&) = delete;
    AnimationAppliedEdits& operator=(const AnimationAppliedEdits&) = delete;

    // 지금 문서를 적용한 상태로 붙잡는다. 붙잡지 못해도 성공이다. 그때는 원래 에셋을 재생하고 고친
    // 것이 레벨에 바로 보인다(까닭은 로그). 오류: 빈 에셋이나 domain InvalidArgument, 두 번
    // AlreadyExists.
    Result<void> Start(const AnimationAppliedEditsArgs& args,
                       const AnimationEditState& state) noexcept;

    // 문제가 없는 새 편집을 미리 보기 에셋에 쓰고, 처음 재생할 때가 됐는지 본다.
    void Update(const AnimationEditState& state) noexcept;

    // 미리 보기 에셋을 놓는다. 적용하지 않은 변경은 그때부터 다른 에셋처럼 레벨에도 보인다. 여러 번
    // 불러도 된다.
    void Stop() noexcept;

    // 재생할 에셋이다. 문제가 없는 판이 아직 없으면 빈 id다. 한 번 생기면 뒤에 문제가 생겨도 거두지
    // 않는다.
    AssetId ShownAsset() const noexcept;

    // ShownAsset이 주는 에셋에 마지막으로 쓴 편집의 번호다. ShownAsset은 처음 한 번만 바뀌므로, 새
    // 판을 썼는지는 이것으로 안다. 쓴 것이 없으면 비어 있다.
    Optional<uint64> WrittenRevision() const noexcept;

    // 미리 보기 에셋을 쓸 수 없는 까닭이다. 붙잡지 않았으면 None이다.
    UnshownEditsReason WhyNoPreview() const noexcept {
        return hold_.WhyNoPreview();
    }

    // 마지막 편집을 미리 보기 에셋에 쓰지 못했는지다(파일 오류 등 — 까닭은 셸의 로그). 다음 편집을
    // 쓰면 거짓이 된다. 그동안 재생하는 것은 앞의 판이거나 없다.
    bool HasFailed() const noexcept {
        return hasFailed_;
    }

private:
    // 미리 보기 에셋이 없어 원래 에셋을 재생하는지다.
    bool PlaysOriginal() const noexcept;
    void UpdatePreview(const AnimationEditState& state) noexcept;

    AssetId asset_{};
    AssetId preview_{};
    AppliedEditsHold hold_;
    uint64 seenRevision_ = 0;
    // 미리 보기 에셋에 쓴 편집의 번호다.
    Optional<uint64> writtenRevision_;
    // 미리 보기 에셋에 쓸 편집이 있다.
    bool needsPreview_ = false;
    // 미리 보기 에셋에 문제가 없는 판이 들어 있다.
    bool hasPlayable_ = false;
    bool hasFailed_ = false;
    // 재생할 것이 한 번 생겼다.
    bool isReady_ = false;
};

} // namespace rocks::editor
