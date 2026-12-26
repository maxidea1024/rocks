#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MeshTools/Collision/ConvexDecomposition.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Element;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class CollisionWorker;
class ConvexDecompositionPanel;
class MeshCollisionEditing;

// 정적 메시 창의 Convex Decomposition 탭이다(Docs/Design/MeshEditor 16.4절 12 — UE Auto Convex
// Collision). Apply가 LOD 0의 충돌 섹션을 worker에서 나누고, 끝나면 단순 충돌을 결과로 바꾼다. 탭을
// 닫아도 계속 돌고 Release가 취소한다. 창과 탭 생성기가 함께 쥔다. UI 스레드 전용이다.
//
// 사용 예:
//   tab->Start({.editing = &editing, .worker = &worker, .shaper = shaper});
//   tab->SetElement(docks);          // 끝났는지 보는 프레임 타이머가 붙는 요소
//   auto content = tab->Content();   // 탭 생성기
//   tab->Release();
class ConvexDecompositionTab final : public EnableSharedFromThis<ConvexDecompositionTab> {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        MeshCollisionEditing* editing = nullptr;
        CollisionWorker* worker = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    // allocator는 worker도 함께 쓴다(여러 스레드의 동시 호출을 받아야 한다).
    explicit ConvexDecompositionTab(Allocator& allocator) noexcept;
    ~ConvexDecompositionTab() noexcept;

    ConvexDecompositionTab(const ConvexDecompositionTab&) = delete;
    ConvexDecompositionTab& operator=(const ConvexDecompositionTab&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const StartArgs& args) noexcept;
    // 창이 사는 동안 화면에 붙어 있는 요소를 알린다. 나누는 동안 이 요소의 프레임마다 본다.
    void SetElement(const SharedPtr<ui::Element>& element) noexcept;
    // 도는 것을 취소하고 재료를 놓는다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 오류: Start 전·Release 뒤 NotReady,
    // 만들기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 나누기를 시작한다. 고른 것을 비우고 단순 충돌 보기를 켠다. 실패는 알림으로도 알린다. 오류:
    // Release 뒤 NotReady, 도는 중 Busy, 읽기 전용 PermissionDenied, 나눌 삼각형이 없음 NotFound,
    // 원본 읽기·worker·할당의 오류.
    Result<void> Apply(const ConvexDecompositionSettings& settings) noexcept;
    // 도는 것을 멈춘다. 메시는 그대로다.
    void Cancel() noexcept;

    bool IsRunning() const noexcept {
        return running_;
    }

    // 끝난 결과가 있으면 메시에 넣고, 아니면 진행을 보인다(프레임 타이머가 부른다).
    void Poll() noexcept;

    // 만든 내용이다(아직 없으면 null — 시험·self-test).
    ConvexDecompositionPanel* Panel() const noexcept {
        return panel_.Get();
    }

private:
    void SetRunning(bool running) noexcept;
    // 나눌 것이 없음(NotFound)과 다른 실패를 나누어 알린다.
    void NotifyFailure(ErrorCode error) noexcept;
    Result<void> Begin(const ConvexDecompositionSettings& settings) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    WeakPtr<ui::Element> element_;
    SharedPtr<ConvexDecompositionPanel> panel_;
    ConvexDecompositionRun run_;
    SharedPtr<ui::UiTimer> timer_;
    bool started_ = false;
    bool running_ = false;
};

} // namespace rocks::editor
