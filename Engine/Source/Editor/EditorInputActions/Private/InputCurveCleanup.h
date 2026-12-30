#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 정리할 입력 에셋이다. 모두 Release까지 산다.
struct InputCurveCleanupArgs {
    EditorPackageSet* packages = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    // InputAction·InputContext·HapticEffectAsset이다.
    ObjectHandle object{};
};

// 입력 에셋을 고칠 때마다 쓰지 않게 된 커브 에셋을 목록에서 뺀다(Docs/Design/InputActions 9.6절).
// 남겨 두면 Hard 참조라 함께 쿠킹된다. 커브 칸을 비우는 편집뿐 아니라 모디파이어, 채널, 매핑을
// 지우는 편집도 커브를 놓으므로 칸마다 부르지 않고 Transaction이 닫히기 직전에 한다. 그래서 정리도
// 그 편집의 undo에 든다. 이 에셋을 바꾸지 않은 Transaction에는 아무것도 하지 않는다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto started = cleanup.Start({.packages = &session.Packages(), .document = document,
//                                 .commands = commands, .object = object});
//   ... 문서를 닫기 전에 cleanup.Release();
class InputCurveCleanup final : private TransactionClosingListener {
public:
    InputCurveCleanup() noexcept = default;
    ~InputCurveCleanup() noexcept;

    InputCurveCleanup(const InputCurveCleanup&) = delete;
    InputCurveCleanup& operator=(const InputCurveCleanup&) = delete;

    // 오류: 두 번 AlreadyExists, 빈 재료 InvalidArgument, 구독의 오류.
    Result<void> Start(const InputCurveCleanupArgs& args) noexcept;
    // 여러 번 불러도 된다.
    void Release() noexcept;

private:
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override;
    Result<void> Clean() noexcept;

    InputCurveCleanupArgs args_{};
    bool isStarted_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
