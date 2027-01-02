#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks {

struct RigTemplateMatch;

} // namespace rocks

namespace rocks::editor {

class IkRigEdits;
class IkRigState;

// 단추를 누른 결과를 알리는 글이다.
struct IkRigNotice {
    Text text{};
    bool isFailure = false;
    // 알림을 두는 시간(초)이다.
    float seconds = 3.0f;
};

// IK Rig 창 툴바의 일이다(Docs/Design/IkRig 6.5·6.6절). 메시가 없거나 모르는 뼈대여도 까닭을
// 알린다. 편집의 실패는 IkRigEdits가 알린다. UI 스레드 전용이다.
//
// 사용 예:
//   IkRigActions actions(allocator);
//   actions.Start({.state = &state, .edits = &edits, .notify = ...});
//   actions.CreateChains();
class IkRigActions final {
public:
    using NoticeHandler = Delegate<void(const IkRigNotice&)>;

    // 포인터는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        // 미리 보기를 기준 자세로 돌리고, 적지 않은 목표의 값을 버린다.
        Delegate<void()> resetPreview{};
        NoticeHandler notify{};
    };

    explicit IkRigActions(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    IkRigActions(const IkRigActions&) = delete;
    IkRigActions& operator=(const IkRigActions&) = delete;

    void Start(StartArgs&& args) noexcept;
    // 그 뒤에는 아무 일도 하지 않는다.
    void Release() noexcept;

    // 엔진의 에셋처럼 읽기만 하는 것이면 거짓이다. 메시가 없어도 참이다. 누르면 까닭을 알린다.
    bool CanEdit() const noexcept;

    // 미리 보기를 기준 자세로 돌리고 모든 목표의 차이를 0으로 한다. 읽기만 하는 에셋이면 에셋은
    // 그대로다.
    void Reset() noexcept;
    // 아는 뼈대와 견주어 사슬, 골반, 루트를 만든다. 있던 사슬은 바뀐다.
    void CreateChains() noexcept;
    // 아는 뼈대와 견주어 목표와 전신 솔버를 만든다.
    void CreateIk() noexcept;

    // 고른 목표와 본 설정을 지우고, 고른 목표 설정은 잇기를 푼다. 뷰포트와 Hierarchy 탭의 Delete와
    // Backspace다. 본은 지울 수 없다. 고른 것이 없으면 아무 일도 하지 않는다.
    void RemoveSelected() noexcept;
    bool CanRemoveSelected() const noexcept;

    // 세부 창이 에셋을 보이게 한다.
    void ShowAsset() noexcept;
    bool IsAssetShown() const noexcept;

private:
    // 메시의 뼈대에 맞는 템플릿이다. 메시가 있을 때만 부른다.
    Result<RigTemplateMatch> Match() const noexcept;
    void Notify(Text&& text, bool isFailure, float seconds) const noexcept;
    // 글 목록을 짓지 못하거나 견주지 못했을 때다.
    static void Warn(Result<void> done) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
};

} // namespace rocks::editor
