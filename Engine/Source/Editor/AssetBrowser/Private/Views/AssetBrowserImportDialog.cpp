#include "AssetBrowserImportDialog.h"

#include "../AssetBrowserLog.h"

#include <AssetDatabase/AssetImporter.h>
#include <Core/Diagnostics/Log.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <Localization/Loc.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <UiCore/Element.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral AllImportFilesText =
    Loc("AssetBrowser.ImportDialog.AllFiles", "All Import Files");
constexpr TextLiteral ImportTitleText =
    Loc("AssetBrowser.ImportDialog.Title", "Import to ''{Folder}''");
constexpr TextLiteral ReimportTitleText =
    Loc("AssetBrowser.ReimportDialog.Title", "Reimport ''{Name}''");

StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 경로의 마지막 구성 요소다(구분자 '/' 또는 '\\').
StringView LastComponent(StringView path) noexcept {
    for (usize at = path.ByteCount(); at > 0; --at) {
        const char symbol = path.Data()[at - 1];
        if (symbol == '/' || symbol == '\\') {
            return path.SliceBytes(at, path.ByteCount() - at);
        }
    }

    return path;
}

} // namespace

AssetBrowserImportDialog::AssetBrowserImportDialog(Allocator& allocator,
                                                   const AssetImporterTable* importers,
                                                   TypeRegistry* types,
                                                   const ui::Element& textOwner) noexcept
    : allocator_(allocator), importers_(importers), types_(types), textOwner_(textOwner),
      target_(allocator), files_(allocator), lastDirectory_(allocator), allName_(allocator),
      allExtensions_(allocator), groups_(allocator), filters_(allocator) {
}

void AssetBrowserImportDialog::SetOnPicked(PickedCallback&& onPicked) noexcept {
    onPicked_ = Move(onPicked);
}

Result<void> AssetBrowserImportDialog::Prepare(AssetBrowserFileDialogPurpose purpose,
                                               StringView target) noexcept {
    if (pending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (target.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = target_.TryAssign(target); !assigned) {
        return assigned;
    }

    purpose_ = purpose;
    pending_ = true;
    return Result<void>::Success();
}

void AssetBrowserImportDialog::Cancel() noexcept {
    pending_ = false;
}

Result<void> AssetBrowserImportDialog::ResolveInto(const Text& text, String& out) const noexcept {
    // 보기가 붙은 창의 언어로 푼다. 풀지 못하면 ResolveDisplayText가 Error를 남기고 원문 패턴을
    // 담는다(그대로 연다). 할당 실패와 무효 Text(out을 채우지 않음)는 오류다.
    if (auto shown = textOwner_.ResolveDisplayText(text, out);
        !shown &&
        (shown.Error() == ErrorCode::OutOfMemory || shown.Error() == ErrorCode::InvalidArgument)) {
        return shown;
    }

    return Result<void>::Success();
}

Result<void> AssetBrowserImportDialog::NameGroup(TypeGroup& group,
                                                 StringView importerName) const noexcept {
    auto lease = types_ != nullptr ? types_->Acquire(group.type)
                                   : Result<TypeLease>::Failure(ErrorCode::NotReady);
    if (!lease) {
        Log::Warning(LogAssetBrowser,
                     "The import output type {Type} could not be resolved ({Error}); its filter "
                     "uses the importer name '{Importer}'",
                     group.type, ErrorCodeName(lease.Error()), importerName);
        return group.name.TryAssign(importerName);
    }

    const auto& schema = lease.Value().Schema();
    return group.name.TryAssign(schema.toolName.Size() != 0 ? ToView(schema.toolName)
                                                            : ToView(schema.name));
}

Result<void> AssetBrowserImportDialog::BuildFilters() noexcept {
    filters_.Clear();
    groups_.Clear();
    allExtensions_.Clear();
    if (importers_ == nullptr) {
        return Result<void>::Success();
    }

    for (usize at = 0; at < importers_->Count(); ++at) {
        const AssetImporterInfo& info = importers_->ImporterAt(at).Info();
        if (info.extensions.Size() == 0) {
            continue;
        }

        // 같은 출력 타입이면 앞 묶음에 확장자를 더한다(등록 순서 유지).
        TypeGroup* group = nullptr;
        for (TypeGroup& existing : groups_) {
            if (existing.type == info.outputType) {
                group = &existing;
                break;
            }
        }

        if (group == nullptr) {
            TypeGroup made(allocator_);
            made.type = info.outputType;
            if (auto named = NameGroup(made, info.name); !named) {
                return named;
            }

            if (auto pushed = groups_.TryPushBack(Move(made)); !pushed) {
                return pushed;
            }

            group = &groups_[groups_.Size() - 1];
        }

        for (const StringView extension : info.extensions) {
            if (auto pushed = group->extensions.TryPushBack(extension); !pushed) {
                return pushed;
            }

            if (auto pushed = allExtensions_.TryPushBack(extension); !pushed) {
                return pushed;
            }
        }
    }

    if (groups_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto resolved = ResolveInto(AllImportFilesText, allName_); !resolved) {
        return resolved;
    }

    // 묶음 배열이 다 찬 뒤에 필터를 만든다(필터가 묶음 문자열을 가리킨다).
    if (auto reserved = filters_.TryReserve(groups_.Size() + 1); !reserved) {
        return reserved;
    }

    (void)filters_.TryPushBack({allName_.View(), allExtensions_.View()});
    for (const TypeGroup& group : groups_) {
        (void)filters_.TryPushBack({group.name.View(), group.extensions.View()});
    }

    return Result<void>::Success();
}

void AssetBrowserImportDialog::RememberDirectory(StringView file) noexcept {
    const StringView name = LastComponent(file);
    if (name.ByteCount() == file.ByteCount()) {
        return;
    }

    // 구분자 앞까지가 폴더다.
    const StringView directory = file.SliceBytes(0, file.ByteCount() - name.ByteCount() - 1);
    if (auto kept = lastDirectory_.TryAssign(directory); !kept) {
        Log::Warning(LogAssetBrowser, "The last import folder could not be kept ({Error})",
                     ErrorCodeName(kept.Error()));
    }
}

void AssetBrowserImportDialog::Run(const ui::SystemModalOwner& owner) noexcept {
    if (!pending_) {
        Log::Warning(LogAssetBrowser, "A file dialog task ran without a request");
        return;
    }

    pending_ = false;
    picked_ = true;
    const bool import = purpose_ == AssetBrowserFileDialogPurpose::Import;
    Array<String>& files = files_;
    files.Clear();
    String title(allocator_);
    Result<bool>& chosen = chosen_;
    chosen = Result<bool>::Success(false);
    if (auto built = BuildFilters(); !built) {
        chosen = Result<bool>::Failure(built.Error());
    } else {
        const Text titleText =
            import ? Text::Format(ImportTitleText, {{"Folder", Text::FromValue(target_.View())}})
                   : Text::Format(ReimportTitleText,
                                  {{"Name", Text::FromValue(LastComponent(target_.View()))}});
        if (auto resolved = ResolveInto(titleText, title); !resolved) {
            chosen = Result<bool>::Failure(resolved.Error());
        }
    }

    if (chosen) {
        desktop_dialogs::OpenFileDialogArgs args;
        // owner를 부모로 넘긴다(대화상자가 부모를 끄고 닫기 전에 켜 활성이 돌아온다 — STD59).
        args.parent = platform::NativeWindowHandle{owner.window, owner.instance};
        args.title = title.View();
        args.initialDirectory = lastDirectory_.View();
        args.filters = filters_.View();
        args.multiple = import;
        chosen = desktop_dialogs::ShowOpenFileDialog(allocator_, args, files);
    }

    if (chosen && chosen.Value() && !files.IsEmpty()) {
        RememberDirectory(files[0].View());
    }
}

void AssetBrowserImportDialog::Deliver() noexcept {
    // Run이 요청 없이 돌았으면(그 자리에서 Warning) 넘길 결과가 없다.
    if (!picked_) {
        return;
    }

    // 콜백이 다음 요청을 맡겨도 되게 결과를 꺼낸 뒤 부른다.
    picked_ = false;
    const Result<bool> chosen = Move(chosen_);
    const Array<String> files = Move(files_);
    chosen_ = Result<bool>::Success(false);
    files_ = Array<String>(allocator_);
    (void)onPicked_.ExecuteIfBound(purpose_, target_.View(), chosen, files.View());
}

} // namespace rocks::editor
