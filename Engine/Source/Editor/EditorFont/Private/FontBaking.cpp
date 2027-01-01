#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontBaking.h"

#include "EditorFontLog.h"
#include "FontTypeEdits.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ImportRecord.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <FontTools/PrebakedFontImporter.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>

// Docs/Design/Font 17.6절.
namespace rocks::editor {

namespace {

namespace font_baking_file {

constexpr TextLiteral TypeTitleText = Loc("FontEditor.Type.Title", "Change Font Type");
constexpr TextLiteral ToPrebakedText =
    Loc("FontEditor.Type.ToPrebaked",
        "Changing this font to Prebaked discards its composite font. You can undo this change. "
        "Do you want to continue?");
constexpr TextLiteral ToOnDemandText =
    Loc("FontEditor.Type.ToOnDemand",
        "Changing this font to On Demand discards its baked characters. The texture pages stay in "
        "their folder. You can undo this change. Do you want to continue?");
constexpr TextLiteral ReimportTitleText = Loc("FontEditor.Reimport.Title", "Reimport Font");
constexpr TextLiteral ReimportText =
    Loc("FontEditor.Reimport.EditedPages",
        "Some texture pages were edited after baking. Reimporting this font replaces those edits. "
        "Do you want to continue?");
constexpr TextLiteral FailedTitleText = Loc("FontEditor.Bake.FailedTitle", "Font Error");
constexpr TextLiteral FailedText =
    Loc("FontEditor.Bake.Failed", "The font could not be changed ({Error}).");

} // namespace font_baking_file

} // namespace

using namespace font_baking_file;

FontBaking::FontBaking(Allocator& allocator, FontBakingArgs&& args) noexcept
    : allocator_(allocator), args_(Move(args)), question_(allocator) {
}

FontBaking::~FontBaking() noexcept {
    Release();
}

void FontBaking::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    question_.Cancel();
    confirmed_ = {};
    if (dialog_) {
        dialog_->Close();
    }

    dialog_ = {};
    files_ = {};
    from_ = {};
    args_ = {};
}

bool FontBaking::IsAsking() const noexcept {
    return question_.IsOpen() || (dialog_ && dialog_->IsOpen());
}

bool FontBaking::CanReimport() const noexcept {
    return !released_ && args_.reimport != nullptr && args_.reimport->CanReimport() && !IsAsking();
}

bool FontBaking::CanBake() const noexcept {
    return !released_ && args_.reimport != nullptr && !args_.reimport->IsBusy() && !IsAsking() &&
           args_.details.assets->CanImport() && !args_.details.document->IsReadOnly();
}

Result<FontCacheType> FontBaking::ReadType() const noexcept {
    const TransactionHistory& history = args_.details.document->History();
    auto borrowed = history.Registry().Resolve<Font>(history.Access(), args_.details.object);
    const auto font = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    return font ? Result<FontCacheType>::Success(font.Value()->cacheType)
                : Result<FontCacheType>::Failure(font.Error());
}

Result<void> FontBaking::Ask(const SharedPtr<ui::Element>& from, Text&& title, Text&& message,
                             Delegate<void()>&& confirmed) noexcept {
    if (!from) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    from_ = WeakPtr<ui::Element>(from);
    confirmed_ = Move(confirmed);
    return question_.Open(
        *from, args_.details.shaper, {.title = Move(title), .message = Move(message)},
        EditorQuestion::Answer::CreateWeak(SharedFromThis(), &FontBaking::OnAnswered));
}

void FontBaking::OnAnswered(ui::AppReturnType answer) noexcept {
    // 이어지는 일이 다음 물음을 열 수 있다.
    const Delegate<void()> confirmed = Move(confirmed_);
    confirmed_ = {};
    if (answer == ui::AppReturnType::Yes) {
        confirmed.ExecuteIfBound();
    }
}

void FontBaking::RequestReimport(const SharedPtr<ui::Element>& from, bool hasEditedPages) noexcept {
    if (!CanReimport()) {
        return;
    }

    if (!hasEditedPages) {
        StartReimport();
        return;
    }

    const auto asked =
        Ask(from, Text(ReimportTitleText), Text(ReimportText),
            Delegate<void()>::CreateWeak(SharedFromThis(), &FontBaking::StartReimport));
    if (!asked) {
        ShowFailed(asked.Error());
    }
}

void FontBaking::StartReimport() noexcept {
    if (released_) {
        return;
    }

    // 굽다 실패한 까닭은 창이 알린다.
    if (const auto started = args_.reimport->Request(AssetReimportMode::Recorded); !started) {
        ShowFailed(started.Error());
    }
}

void FontBaking::RequestBake(const SharedPtr<ui::Element>& from, bool hasEditedPages) noexcept {
    if (!CanBake() || !from) {
        return;
    }

    from_ = WeakPtr<ui::Element>(from);
    if (const auto opened = OpenDialog(false, hasEditedPages); !opened) {
        ShowFailed(opened.Error());
    }
}

void FontBaking::RequestType(const SharedPtr<ui::Element>& from, FontCacheType type) noexcept {
    if (released_ || IsAsking()) {
        return;
    }

    const auto now = ReadType();
    if (now && now.Value() == type) {
        return;
    }

    Result<void> asked = now ? Result<void>::Success() : Result<void>::Failure(now.Error());
    if (asked && type == FontCacheType::OnDemand) {
        asked = Ask(from, Text(TypeTitleText), Text(ToOnDemandText),
                    Delegate<void()>::CreateWeak(SharedFromThis(), &FontBaking::MakeOnDemand));
    } else if (asked) {
        // 구울 수 없으면 묻기 전에 알린다.
        asked = CanBake() ? Ask(from, Text(TypeTitleText), Text(ToPrebakedText),
                                Delegate<void()>::CreateWeakLambda(
                                    SharedFromThis(),
                                    [this]() noexcept {
                                        if (const auto opened = OpenDialog(true, false); !opened) {
                                            ShowFailed(opened.Error());
                                        }
                                    }))
                          : Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!asked) {
        ShowFailed(asked.Error());
    }
}

void FontBaking::MakeOnDemand() noexcept {
    if (released_) {
        return;
    }

    const auto changed =
        MakeFontOnDemand(*args_.details.document, *args_.details.commands, args_.details.object);
    if (!changed) {
        ShowFailed(changed.Error());
    }
}

Result<void> FontBaking::ReadRecorded(Recorded& out) const noexcept {
    const AssetDocument* const document = args_.details.document->AsAssetDocument();
    const EditorPackageInfo* const info =
        document != nullptr ? args_.details.assets->Packages().Find(document->GetAssetId())
                            : nullptr;
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (info->importRecord.IsEmpty()) {
        return Result<void>::Success();
    }

    auto record = ReadImportRecord(allocator_, info->id, info->importRecord.View());
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (!record.Value().OwnedBy(info->id) ||
        record.Value().importerName.View() != PrebakedFontImporterName) {
        return Result<void>::Success();
    }

    out.options = Move(record.Value().options);
    return args_.reimport->SourceFile(out.source, out.exists);
}

Result<void> FontBaking::OpenDialog(bool switchesType, bool hasEditedPages) noexcept {
    const SharedPtr<ui::Element> from = from_.Lock();
    if (released_ || !from) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Recorded recorded(allocator_);
    if (const auto read = ReadRecorded(recorded); !read) {
        // 읽지 못하는 기록이어도 새 파일과 설정으로 구울 수 있다.
        Log::Warning(LogEditorFont, "The recorded bake settings could not be read ({Error})",
                     ErrorCodeName(read.Error()));
        recorded.source.Clear();
        recorded.exists = false;
        recorded.options.Clear();
    }

    if (!files_) {
        auto files = SharedPtr<ImportFileDialog>::TryMake(
            allocator_, allocator_, args_.details.assets->Importers(),
            &args_.details.assets->Packages().Registry().Types());
        if (!files) {
            return Result<void>::Failure(files.Error());
        }

        files_ = Move(files.Value());
    }

    // 닫은 창은 다음 프레임까지 남는다. 열 때마다 새로 만든다.
    auto dialog = SharedPtr<FontBakeDialog>::TryMake(allocator_, allocator_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    dialog_ = Move(dialog.Value());
    return dialog_->Open(
        *from,
        {.details = &args_.details,
         .extensions = args_.extensions,
         .files = files_,
         .source = recorded.source.View(),
         .sourceExists = recorded.exists,
         .options = recorded.options.View(),
         .hasEditedPages = hasEditedPages},
        FontBakeDialog::BakeCallback::CreateWeakLambda(
            SharedFromThis(), [this, switchesType](const Result<FontBakeChoice>& choice) noexcept {
                Bake(choice, switchesType);
            }));
}

void FontBaking::Bake(const Result<FontBakeChoice>& choice, bool switchesType) noexcept {
    if (released_) {
        return;
    }

    if (!choice) {
        ShowFailed(choice.Error());
        return;
    }

    PrebakedSwitchEdits edits(allocator_, args_.details.assets->Packages(), args_.details.object);
    AssetImporterSwitch change{.importer = PrebakedFontImporterName};
    if (switchesType) {
        change.title = FontTypeEditTitle;
        change.edits = &edits;
    }

    // 굽다 실패한 까닭은 창이 알린다.
    const auto started = args_.reimport->Import(
        {.source = choice.Value().source, .options = choice.Value().options, .change = change});
    if (!started) {
        ShowFailed(started.Error());
    }
}

void FontBaking::ShowFailed(ErrorCode error) const noexcept {
    Log::Error(LogEditorFont, "The font could not be changed ({Error})", ErrorCodeName(error));
    if (args_.window != nullptr) {
        args_.window->ShowError(
            Text(FailedTitleText),
            Text::Format(FailedText, {{"Error", Text::FromValue(ErrorCodeName(error))}}));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
