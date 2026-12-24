#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAssetSource.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>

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

// source를 target에 옮겨 쓴다(target이 null이면 아무 일도 하지 않는다). slot은 target의
// allocator로 복사한다 — 진단을 라이브러리보다 오래 쥐어도 된다. 복사하지 못하면 slot만 비운다.
void CopyDiagnostic(WidgetCompileDiagnostic* target,
                    const WidgetCompileDiagnostic& source) noexcept {
    if (target == nullptr) {
        return;
    }

    target->code = source.code;
    target->widget = source.widget;
    target->field = source.field;
    target->entryCode = source.entryCode;
    target->slot.Clear();
    (void)target->slot.TryAssign(source.slot.View());
}

// 엔트리 ViewModel 위반을 목록 노드의 RUI1021로 쓴다.
void WriteEntryViewModelFailure(WidgetCompileDiagnostic* diagnostic, ErrorCode error,
                                Guid widget) noexcept {
    WriteEntryFailure(diagnostic, error, widget);
    if (diagnostic != nullptr && diagnostic->code != WidgetCompileDiagnosticCode::None) {
        diagnostic->code = WidgetCompileDiagnosticCode::ListEntryViewModelInvalid;
    }
}

// 스타일 시트 위반을 서식 텍스트 노드의 RUI1022로 쓴다.
void WriteStyleSheetFailure(WidgetCompileDiagnostic* diagnostic, ErrorCode error,
                            Guid widget) noexcept {
    WriteEntryFailure(diagnostic, error, widget);
    if (diagnostic != nullptr && diagnostic->code != WidgetCompileDiagnosticCode::None) {
        diagnostic->code = WidgetCompileDiagnosticCode::TextStyleSheetInvalid;
    }
}

// 화면 template의 목록 items 원소 클래스 사슬에 엔트리 ViewModel 정의 클래스가 있는지 본다(53.7.4절
// 6항 d). items 결합이 없으면 검사하지 않는다. 빈 사슬(원소가 Object)은 어떤 정의 클래스와도 맞지
// 않는다.
Result<void> CheckEntryItemType(const WidgetTemplate& screen, const WidgetTemplate& entryTemplate,
                                usize node, StringView viewModel) noexcept {
    auto chain = screen.FindListItemTypes(node);
    if (!chain) {
        return chain.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(chain.Error());
    }

    auto type = entryTemplate.FindViewModelType(viewModel);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    for (const TypeId element : chain.Value()) {
        if (element == type.Value()) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

} // namespace

WidgetTemplateLibrary::WidgetTemplateLibrary(WidgetAssetSource& source, Allocator& allocator,
                                             const WidgetEventCatalog* events) noexcept
    : source_(source), allocator_(allocator), events_(events), cache_(allocator),
      sheets_(allocator), compiling_(allocator) {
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

    auto compiled =
        linking_ ? TakePrepared(asset, diagnostic) : CompileFromSource(asset, diagnostic);
    if (!compiled) {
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

            // 목록에 items 결합이 있으면 엔트리 정의 클래스가 원소 클래스 사슬에 있어야 한다(원소가
            // 정의 클래스와 같거나 파생 — 53.7.4절 6항 d, RUI1021 TypeMismatch).
            if (auto checked = CheckEntryItemType(made, *resolved.Value(), entry.nodeIndex,
                                                  entry.viewModel.View());
                !checked) {
                WriteEntryViewModelFailure(diagnostic, checked.Error(), entry.widget);
                return Made::Failure(checked.Error());
            }
        }

        entry.resolved = Move(resolved.Value());
    }

    for (auto& sheet : made.styleSheets_) {
        auto resolved = FindOrLoadStyleSheet(sheet.asset);
        if (!resolved) {
            WriteStyleSheetFailure(diagnostic, resolved.Error(), sheet.widget);
            return Made::Failure(resolved.Error());
        }

        sheet.resolved = Move(resolved.Value());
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

Result<SharedPtr<const WidgetTemplate>>
WidgetTemplateLibrary::Link(AssetId asset, Span<PreparedAsset> prepared,
                            WidgetCompileDiagnostic* diagnostic) noexcept {
    prepared_ = prepared;
    linking_ = true;
    auto made = FindOrCompile(asset, diagnostic);
    linking_ = false;
    prepared_ = {};
    return made;
}

Result<WidgetTemplate>
WidgetTemplateLibrary::CompileFromSource(AssetId asset,
                                         WidgetCompileDiagnostic* diagnostic) noexcept {
    Result<WidgetTemplate> compiled = Result<WidgetTemplate>::Failure(ErrorCode::NotReady);
    // 코드 없는 실패(열기 실패·할당 실패)도 앞서 쓰던 진단을 비우도록 따로 받아 옮긴다.
    WidgetCompileDiagnostic why(allocator_);
    auto compile = [&](ObjectRegistry& objects, ObjectHandle object) noexcept -> Result<void> {
        compiled = CompileObject(objects, object, &why);
        return compiled ? Result<void>::Success() : Result<void>::Failure(compiled.Error());
    };
    if (auto opened = source_.WithAsset(asset, GeneratedType<WidgetAsset>::Id(),
                                        WidgetAssetSource::Visit(compile));
        !opened) {
        CopyDiagnostic(diagnostic, why);
        return Result<WidgetTemplate>::Failure(opened.Error());
    }

    // 소스가 visit을 부르지 않고 성공을 돌려주면 계약 위반이다.
    if (!compiled) {
        CopyDiagnostic(diagnostic, why);
        Log::Error(LogWidgetTemplateLibrary,
                   "A widget asset source reported success without visiting the asset ({Error})",
                   ErrorCodeName(compiled.Error()));
    }

    return compiled;
}

Result<WidgetTemplate>
WidgetTemplateLibrary::TakePrepared(AssetId asset, WidgetCompileDiagnostic* diagnostic) noexcept {
    PreparedAsset* const prepared = FindPrepared(asset, false);
    if (prepared == nullptr) {
        return Result<WidgetTemplate>::Failure(ErrorCode::NotReady);
    }

    if (!prepared->compiled) {
        CopyDiagnostic(diagnostic, prepared->diagnostic);
    }

    return Move(prepared->compiled);
}

WidgetTemplateLibrary::PreparedAsset*
WidgetTemplateLibrary::FindPrepared(AssetId asset, bool styleSheet) noexcept {
    for (PreparedAsset& prepared : prepared_) {
        if (prepared.asset == asset && prepared.styleSheet == styleSheet) {
            return &prepared;
        }
    }

    return nullptr;
}

Result<WidgetTemplate>
WidgetTemplateLibrary::CompileObject(ObjectRegistry& objects, ObjectHandle object,
                                     WidgetCompileDiagnostic* diagnostic) noexcept {
    auto widgetAsset = objects.Resolve<WidgetAsset>(objects.OwnerAccess(), object);
    if (!widgetAsset) {
        return Result<WidgetTemplate>::Failure(widgetAsset.Error());
    }

    return widgetAsset.Value().Get().Value()->Compile(objects, allocator_, events_, diagnostic);
}

Result<SharedPtr<const RichTextStyleSheetData>>
WidgetTemplateLibrary::ReadStyleSheetObject(ObjectRegistry& objects, ObjectHandle object) noexcept {
    auto sheet = objects.Resolve<RichTextStyleSheet>(objects.OwnerAccess(), object);
    if (!sheet) {
        return Result<SharedPtr<const RichTextStyleSheetData>>::Failure(sheet.Error());
    }

    return sheet.Value().Get().Value()->CreateData(allocator_);
}

Result<SharedPtr<const RichTextStyleSheetData>>
WidgetTemplateLibrary::FindOrLoadStyleSheet(AssetId asset) noexcept {
    using Loaded = Result<SharedPtr<const RichTextStyleSheetData>>;
    if (const auto* cached = sheets_.Find(asset)) {
        return Loaded::Success(*cached);
    }

    Loaded data = Loaded::Failure(ErrorCode::NotReady);
    if (!linking_) {
        data = LoadStyleSheetFromSource(asset);
    } else if (const PreparedAsset* const prepared = FindPrepared(asset, true)) {
        data = prepared->sheet ? Loaded::Success(prepared->sheet.Value())
                               : Loaded::Failure(prepared->sheet.Error());
    }

    if (!data) {
        return data;
    }

    if (auto cached = sheets_.InsertOrAssign(asset, data.Value()); !cached) {
        return Loaded::Failure(cached.Error());
    }

    return data;
}

Result<SharedPtr<const RichTextStyleSheetData>>
WidgetTemplateLibrary::LoadStyleSheetFromSource(AssetId asset) noexcept {
    using Loaded = Result<SharedPtr<const RichTextStyleSheetData>>;
    Loaded data = Loaded::Failure(ErrorCode::NotReady);
    auto load = [&](ObjectRegistry& objects, ObjectHandle object) noexcept -> Result<void> {
        data = ReadStyleSheetObject(objects, object);
        return data ? Result<void>::Success() : Result<void>::Failure(data.Error());
    };
    auto opened = source_.WithAsset(asset, GeneratedType<RichTextStyleSheet>::Id(),
                                    WidgetAssetSource::Visit(load));
    if (!opened) {
        return Loaded::Failure(opened.Error());
    }

    // 소스가 visit을 부르지 않고 성공을 돌려주면 계약 위반이다.
    if (!data) {
        Log::Error(LogWidgetTemplateLibrary,
                   "A widget asset source reported success without visiting the style sheet "
                   "({Error})",
                   ErrorCodeName(data.Error()));
    }

    return data;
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
    ++invalidations_;
    (void)cache_.Erase(asset);
    (void)sheets_.Erase(asset);
}

void WidgetTemplateLibrary::InvalidateAll() noexcept {
    ++invalidations_;
    cache_.Clear();
    sheets_.Clear();
}

usize WidgetTemplateLibrary::CachedCount() const noexcept {
    return cache_.Count();
}

} // namespace rocks::ui
