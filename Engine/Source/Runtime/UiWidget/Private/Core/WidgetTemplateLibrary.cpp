#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAssetSource.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetTemplateLibrary{"UiWidget.TemplateLibrary"};

// 엔트리 에셋 실패를 목록 노드의 RUI1020으로 쓴다(할당 실패는 코드 없이 둔다). inner는 엔트리
// Compile의 진단이다(없으면 null) — 사슬 끝의 원인 코드를 entryCode로 옮긴다.
void WriteEntryFailure(WidgetCompileDiagnostic* diagnostic, ErrorCode error, Guid widget,
                       const WidgetCompileDiagnostic* inner = nullptr) noexcept {
    if (diagnostic == nullptr) {
        return;
    }

    diagnostic->code = error == ErrorCode::OutOfMemory
                           ? WidgetCompileDiagnosticCode::None
                           : WidgetCompileDiagnosticCode::ListEntryInvalid;
    diagnostic->widget = widget;
    diagnostic->field = Guid{};
    diagnostic->slot.Clear();
    diagnostic->entryCode = WidgetCompileDiagnosticCode::None;
    if (inner != nullptr) {
        // RUI1020만 사슬이다(엔트리의 엔트리 실패) — RUI1021은 그 엔트리 자신의 원인이다.
        const bool chained = inner->code == WidgetCompileDiagnosticCode::ListEntryInvalid;
        diagnostic->entryCode = chained ? inner->entryCode : inner->code;
    }
}

// 엔트리 ViewModel 위반을 목록 노드의 RUI1021로 쓴다.
void WriteEntryViewModelFailure(WidgetCompileDiagnostic* diagnostic, ErrorCode error,
                                Guid widget) noexcept {
    WriteEntryFailure(diagnostic, error, widget);
    if (diagnostic != nullptr && diagnostic->code != WidgetCompileDiagnosticCode::None) {
        diagnostic->code = WidgetCompileDiagnosticCode::ListEntryViewModelInvalid;
    }
}

} // namespace

WidgetTemplateLibrary::WidgetTemplateLibrary(WidgetAssetSource& source, Allocator& allocator,
                                             const WidgetEventCatalog* events) noexcept
    : source_(source), allocator_(allocator), events_(events), cache_(allocator),
      compiling_(allocator) {
}

Result<SharedPtr<const WidgetTemplate>>
WidgetTemplateLibrary::FindOrCompile(AssetId asset, WidgetCompileDiagnostic* diagnostic) noexcept {
    if (asset.IsNull()) {
        return Result<SharedPtr<const WidgetTemplate>>::Failure(ErrorCode::InvalidArgument);
    }

    if (const auto* cached = cache_.Find(asset)) {
        return Result<SharedPtr<const WidgetTemplate>>::Success(*cached);
    }

    return Build(asset, diagnostic);
}

Result<SharedPtr<const WidgetTemplate>>
WidgetTemplateLibrary::Build(AssetId asset, WidgetCompileDiagnostic* diagnostic) noexcept {
    using Made = Result<SharedPtr<const WidgetTemplate>>;
    if (auto pushed = compiling_.TryPushBack(asset); !pushed) {
        return Made::Failure(pushed.Error());
    }

    // 어느 길로 끝나든 진행 중 스택에서 뺀다.
    struct CompilingPop {
        Array<AssetId>& stack;
        ~CompilingPop() {
            (void)stack.TryPopBack();
        }
    } pop{compiling_};

    Result<WidgetTemplate> compiled = Result<WidgetTemplate>::Failure(ErrorCode::NotReady);
    auto compile = [&](ObjectRegistry& objects, ObjectHandle object) noexcept -> Result<void> {
        auto widgetAsset = objects.Resolve<WidgetAsset>(objects.OwnerAccess(), object);
        if (!widgetAsset) {
            return Result<void>::Failure(widgetAsset.Error());
        }

        compiled =
            widgetAsset.Value().Get().Value()->Compile(objects, allocator_, events_, diagnostic);
        return compiled ? Result<void>::Success() : Result<void>::Failure(compiled.Error());
    };
    if (auto opened = source_.WithAsset(asset, WidgetAssetSource::Visit(compile)); !opened) {
        return Made::Failure(opened.Error());
    }

    // 소스가 visit을 부르지 않고 성공을 돌려주면 계약 위반이다.
    if (!compiled) {
        Log::Error(LogWidgetTemplateLibrary,
                   "A widget asset source reported success without visiting the asset ({Error})",
                   ErrorCodeName(compiled.Error()));
        return Made::Failure(compiled.Error());
    }

    // 엔트리 에셋은 소스 콜백 밖에서 푼다(다른 에셋의 With 안에서 다시 로드하지 않는다).
    WidgetTemplate& made = compiled.Value();
    for (auto& entry : made.entryAssets_) {
        if (IsCompiling(entry.asset)) {
            WriteEntryFailure(diagnostic, ErrorCode::InvalidArgument, entry.widget);
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        WidgetCompileDiagnostic inner(allocator_);
        auto resolved = FindOrCompile(entry.asset, &inner);
        if (!resolved) {
            if (inner.code != WidgetCompileDiagnosticCode::None) {
                Log::Warning(LogWidgetTemplateLibrary,
                             "A list entry widget asset did not compile: {Code} ({Error})",
                             WidgetCompileDiagnosticName(inner.code),
                             ErrorCodeName(resolved.Error()));
            }

            WriteEntryFailure(diagnostic, resolved.Error(), entry.widget, &inner);
            return Made::Failure(resolved.Error());
        }

        // 엔트리 ViewModel은 엔트리 template의 Manual 정의여야 한다(RUI1021 — 53.7.3절 3항).
        if (!entry.viewModel.IsEmpty()) {
            auto creation = resolved.Value()->FindViewModelCreation(entry.viewModel.View());
            if (!creation || creation.Value() != ViewModelCreation::Manual) {
                const ErrorCode error = creation ? ErrorCode::InvalidArgument : creation.Error();
                WriteEntryViewModelFailure(diagnostic, error, entry.widget);
                return Made::Failure(error);
            }
        }

        entry.resolved = Move(resolved.Value());
    }

    auto shared = SharedPtr<WidgetTemplate>::TryMake(allocator_, Move(made));
    if (!shared) {
        return Made::Failure(shared.Error());
    }

    SharedPtr<const WidgetTemplate> result(shared.Value());
    if (auto cached = cache_.InsertOrAssign(asset, result); !cached) {
        return Made::Failure(cached.Error());
    }

    return Made::Success(Move(result));
}

bool WidgetTemplateLibrary::IsCompiling(AssetId asset) const noexcept {
    for (const AssetId pending : compiling_) {
        if (pending == asset) {
            return true;
        }
    }

    return false;
}

void WidgetTemplateLibrary::Invalidate(AssetId asset) noexcept {
    (void)cache_.Erase(asset);
}

void WidgetTemplateLibrary::InvalidateAll() noexcept {
    cache_.Clear();
}

usize WidgetTemplateLibrary::CachedCount() const noexcept {
    return cache_.Count();
}

} // namespace rocks::ui
