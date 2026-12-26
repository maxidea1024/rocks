#include "ConvexDecompositionTab.h"

#include "CollisionWorker.h"
#include "ConvexDecompositionPanel.h"
#include "MeshCollisionEditing.h"

#include <Core/Move.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

ConvexDecompositionTab::ConvexDecompositionTab(Allocator& allocator) noexcept
    : allocator_(allocator), run_(allocator) {
}

ConvexDecompositionTab::~ConvexDecompositionTab() noexcept {
    Release();
}

Result<void> ConvexDecompositionTab::Start(const StartArgs& args) noexcept {
    if (args.editing == nullptr || args.worker == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    started_ = true;
    return Result<void>::Success();
}

void ConvexDecompositionTab::SetElement(const SharedPtr<ui::Element>& element) noexcept {
    element_ = WeakPtr<ui::Element>(element);
}

void ConvexDecompositionTab::Release() noexcept {
    if (!started_) {
        return;
    }

    Cancel();
    started_ = false;
    args_ = {};
    element_ = {};
}

Result<SharedPtr<ui::Element>> ConvexDecompositionTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        const WeakPtr<ConvexDecompositionTab> weak = WeakFromThis();
        auto made = ConvexDecompositionPanel::Make(
            allocator_,
            {.shaper = args_.shaper,
             .platform = args_.platform,
             .onApply = Delegate<void(const ConvexDecompositionSettings&)>::CreateLambda(
                 [weak](const ConvexDecompositionSettings& settings) noexcept {
                     if (const SharedPtr<ConvexDecompositionTab> tab = weak.Lock()) {
                         (void)tab->Apply(settings);
                     }
                 }),
             .onCancel = Delegate<void()>::CreateLambda([weak]() noexcept {
                 if (const SharedPtr<ConvexDecompositionTab> tab = weak.Lock()) {
                     tab->Cancel();
                 }
             }),
             .canApply = Delegate<bool()>::CreateLambda([weak]() noexcept {
                 const SharedPtr<ConvexDecompositionTab> tab = weak.Lock();
                 return tab && tab->started_ && tab->args_.editing->CanEdit();
             })});
        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        panel_ = Move(made.Value());
        panel_->SetRunning(running_);
    }

    return ElementResult::Success(panel_);
}

Result<void> ConvexDecompositionTab::Apply(const ConvexDecompositionSettings& settings) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (running_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!args_.editing->CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (auto begun = Begin(settings); !begun) {
        run_.Cancel();
        timer_.Reset();
        NotifyFailure(begun.Error());
        return begun;
    }

    // 시작한 뒤에 비운다. 시작하지 못하면 고른 것은 그대로다.
    CollisionViewState& state = args_.editing->State();
    state.Clear();
    state.SetShown(true);
    SetRunning(true);
    return Result<void>::Success();
}

Result<void> ConvexDecompositionTab::Begin(const ConvexDecompositionSettings& settings) noexcept {
    MeshCollisionEditing::CollisionTriangles triangles(allocator_);
    if (auto read = args_.editing->ReadTriangles(triangles); !read) {
        return read;
    }

    if (triangles.indices.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const SharedPtr<ui::Element> element = element_.Lock();
    ui::Application* app = element ? ui::Application::Find(*element) : nullptr;
    if (app == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto worker = args_.worker->Start();
    if (!worker) {
        return Result<void>::Failure(worker.Error());
    }

    auto timer = app->StartFrameTimer(
        element, Delegate<void(double)>::CreateLambda([this](double) noexcept { Poll(); }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    timer_ = Move(timer.Value());
    return run_.Start(*worker.Value(), triangles.Points(), triangles.indices.View(), settings);
}

void ConvexDecompositionTab::Cancel() noexcept {
    run_.Cancel();
    // 타이머 콜백 안에서 놓아도 된다(다음 프레임부터 멈춘다).
    timer_.Reset();
    if (running_) {
        SetRunning(false);
    }
}

void ConvexDecompositionTab::Poll() noexcept {
    if (!running_) {
        return;
    }

    if (!run_.HasResult()) {
        if (panel_) {
            panel_->SetProgress(run_.Progress());
        }

        return;
    }

    Array<ConvexGeometry> hulls(allocator_);
    const Result<bool> made = run_.TakeResult(hulls);
    timer_.Reset();
    SetRunning(false);
    if (made && made.Value()) {
        // 실패는 편집이 알린다.
        (void)args_.editing->ReplaceWithHulls(Move(hulls));
        return;
    }

    NotifyFailure(made ? ErrorCode::NotFound : made.Error());
}

void ConvexDecompositionTab::NotifyFailure(ErrorCode error) noexcept {
    if (error == ErrorCode::NotFound) {
        args_.editing->NotifyNoGeometry();
    } else {
        (void)args_.editing->NotifyFailed("Auto Convex Collision", error);
    }
}

void ConvexDecompositionTab::SetRunning(bool running) noexcept {
    running_ = running;
    if (panel_) {
        panel_->SetRunning(running);
    }
}

} // namespace rocks::editor
