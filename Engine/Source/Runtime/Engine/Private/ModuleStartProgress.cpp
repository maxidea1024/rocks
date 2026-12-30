#include <Core/Diagnostics/Log.h>
#include <Engine/EngineLog.h>
#include <Engine/ModuleStartProgress.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 문구에 넣는 모듈 이름의 상한이다(길면 code point 경계에서 잘린다 — 진행 문구 한 줄).
constexpr usize ModuleStartNameBytes = 176;
// 모듈 하나를 시작할 때의 진행 문구다(Docs/Design/Localization 9.2d절 LZ2d1).
constexpr TextLiteral ModuleStartMessage =
    Loc("Engine.Progress.StartingModule", "Starting module {Module}",
        {.note = "Startup progress line while one engine module starts. Module is the module "
                 "name."});
constexpr StringView ModuleStartArgument = "Module";

} // namespace

ModuleStartProgress::ModuleStartProgress(ModuleLoader& loader, Allocator&) noexcept
    : loader_(loader) {
    ModuleStartObserver observer;
    observer.phaseBegin = &PhaseBegin;
    observer.moduleStarting = &ModuleStarting;
    observer.phaseEnd = &PhaseEnd;
    observer.context = this;
    previous_ = loader_.SetStartObserver(observer);
}

ModuleStartProgress::~ModuleStartProgress() noexcept {
    CloseScope();
    (void)loader_.SetStartObserver(previous_);
}

void ModuleStartProgress::CloseScope() noexcept {
    if (scope_ != nullptr) {
        scope_->~ProgressScope();
        scope_ = nullptr;
    }
}

void ModuleStartProgress::PhaseBegin(void* context, usize moduleCount) noexcept {
    auto& self = *static_cast<ModuleStartProgress*>(context);
    self.CloseScope();
    self.scope_ = InitializeAt<ProgressScope>(self.scopeStorage_, static_cast<double>(moduleCount));
}

void ModuleStartProgress::ModuleStarting(void* context, StringView moduleName) noexcept {
    auto& self = *static_cast<ModuleStartProgress*>(context);
    if (self.scope_ == nullptr) {
        return;
    }

    // 문구는 보고가 쓰일 때만 만든다(바인딩 없는 실행은 할당이 없다).
    if (!self.scope_->IsReporting()) {
        self.scope_->EnterStep(1.0);
        return;
    }

    const StringView name = moduleName.LeftBytesAtCodePoint(ModuleStartNameBytes);
    const Text nameText = Text::FromValue(name);
    Text text;
    if (nameText.IsValid()) {
        const TextArgument arguments[] = {{ModuleStartArgument, nameText}};
        text = ModuleStartMessage.Format(Span<const TextArgument>(arguments));
    }

    if (!text.IsValid()) {
        // 문구를 만들지 못하면(할당 실패) 진행은 문구 없이 계속한다.
        Log::Warning(LogEngine, "The progress line for module '{Module}' could not be created",
                     name);
        self.scope_->EnterStep(1.0);
        return;
    }

    self.scope_->EnterStep(1.0, text);
}

void ModuleStartProgress::PhaseEnd(void* context) noexcept {
    static_cast<ModuleStartProgress*>(context)->CloseScope();
}

} // namespace rocks
