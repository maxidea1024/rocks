#include <EditorFramework/Import/ImportFileDialog.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/AssetImporter.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <Localization/Loc.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <UiCore/Element.h>
#include <UiCore/UiHostServices.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral AllImportFilesText = Loc("Import.FileDialog.AllFiles", "All Import Files");

StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// text를 owner가 붙은 창의 언어로 푼다. 풀지 못하면 ResolveDisplayText가 Error를 남기고 원문 패턴을
// 담는다(그대로 연다). 할당 실패와 무효 Text(out을 채우지 않음)는 오류다.
Result<void> ResolveInto(const ui::Element& owner, const Text& text, String& out) noexcept {
    if (auto shown = owner.ResolveDisplayText(text, out);
        !shown &&
        (shown.Error() == ErrorCode::OutOfMemory || shown.Error() == ErrorCode::InvalidArgument)) {
        return shown;
    }

    return Result<void>::Success();
}

bool DirectoryExists(StringView path) noexcept {
    if (path.IsEmpty()) {
        return false;
    }

    // 확인하지 못한 폴더(끊긴 서버 등)는 없는 것으로 본다 — 처음 보일 자리일 뿐이다.
    bool exists = false;
    const platform::FileStatus status =
        platform::PhysicalFileSystem().DirectoryExists(path.Data(), path.ByteCount(), exists);
    return static_cast<bool>(status) && exists;
}

} // namespace

ImportFileDialog::ImportFileDialog(Allocator& allocator, const AssetImporterTable* importers,
                                   TypeRegistry* types) noexcept
    : allocator_(allocator), importers_(importers), types_(types), directory_(allocator),
      requestExtensions_(allocator), files_(allocator), lastDirectory_(allocator),
      allName_(allocator), allExtensions_(allocator), groups_(allocator), filters_(allocator) {
}

void ImportFileDialog::SetOnPicked(PickedCallback&& onPicked) noexcept {
    onPicked_ = Move(onPicked);
}

void ImportFileDialog::SetPresenter(Presenter&& presenter) noexcept {
    presenter_ = Move(presenter);
}

Result<void> ImportFileDialog::Open(const SharedPtr<ImportFileDialog>& self,
                                    const ui::Element& from,
                                    ImportFileDialogRequest&& request) noexcept {
    if (!self || !request.title.IsValid() ||
        (!request.extensions.IsEmpty() && !request.filterName.IsValid())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ImportFileDialog& dialog = *self;
    if (dialog.pending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 대화상자는 창 호스트가 이번 프레임을 낸 뒤 연다(시스템 모달 task — RocksStrata STD59).
    const ui::UiHostServices* host = from.FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    if (service == nullptr) {
        Log::Warning(LogEditorFramework,
                     "The window has no system modal service; the file dialog cannot open");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto kept = dialog.directory_.TryAssign(request.directory); !kept) {
        return kept;
    }

    dialog.requestExtensions_.Clear();
    if (auto kept = dialog.requestExtensions_.TryAppend(request.extensions); !kept) {
        return kept;
    }

    dialog.textOwner_ = &from;
    dialog.requestFilterName_ = Move(request.filterName);
    dialog.title_ = Move(request.title);
    dialog.outputType_ = request.outputType;
    dialog.multiple_ = request.multiple;
    dialog.pending_ = true;
    auto posted = service->Post(ui::SystemModalTask::CreateWeak(self, &ImportFileDialog::Run),
                                ui::SystemModalDone::CreateWeak(self, &ImportFileDialog::Deliver));
    if (!posted) {
        dialog.pending_ = false;
        dialog.textOwner_ = nullptr;
    }

    return posted;
}

Result<void> ImportFileDialog::NameGroup(TypeGroup& group, StringView importerName) const noexcept {
    auto lease = types_ != nullptr ? types_->Acquire(group.type)
                                   : Result<TypeLease>::Failure(ErrorCode::NotReady);
    if (!lease) {
        Log::Warning(LogEditorFramework,
                     "The import output type {Type} could not be resolved ({Error}); its filter "
                     "uses the importer name '{Importer}'",
                     group.type, ErrorCodeName(lease.Error()), importerName);
        return group.name.TryAssign(importerName);
    }

    const auto& schema = lease.Value().Schema();
    return group.name.TryAssign(schema.toolName.Size() != 0 ? ToView(schema.toolName)
                                                            : ToView(schema.name));
}

Result<void> ImportFileDialog::BuildFilters(const ui::Element& textOwner,
                                            TypeId outputType) noexcept {
    filters_.Clear();
    groups_.Clear();
    allExtensions_.Clear();
    if (importers_ == nullptr) {
        return Result<void>::Success();
    }

    const bool single = outputType != TypeId{};
    for (usize at = 0; at < importers_->Count(); ++at) {
        const AssetImporterInfo& info = importers_->ImporterAt(at).Info();
        // 한 타입의 에셋에 넣을 파일이면 기본이 아니어도 읽을 수 있는 확장자를 함께 보인다
        // (AssetImporterInfo::readableExtensions).
        const Span<const StringView> readable =
            single ? info.readableExtensions : Span<const StringView>();
        if ((info.extensions.IsEmpty() && readable.IsEmpty()) ||
            (single && info.outputType != outputType)) {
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

        // 같은 타입의 다른 임포터가 이미 낸 확장자일 수 있다.
        for (const StringView extension : readable) {
            if (group->extensions.Contains(extension)) {
                continue;
            }

            if (auto pushed = group->extensions.TryPushBack(extension); !pushed) {
                return pushed;
            }
        }
    }

    if (groups_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 묶음 배열이 다 찬 뒤에 필터를 만든다(필터가 묶음 문자열을 가리킨다).
    if (auto reserved = filters_.TryReserve(groups_.Size() + 1); !reserved) {
        return reserved;
    }

    if (!single) {
        if (auto resolved = ResolveInto(textOwner, AllImportFilesText, allName_); !resolved) {
            return resolved;
        }

        (void)filters_.TryPushBack({allName_.View(), allExtensions_.View()});
    }

    for (const TypeGroup& group : groups_) {
        (void)filters_.TryPushBack({group.name.View(), group.extensions.View()});
    }

    return Result<void>::Success();
}

Result<void> ImportFileDialog::BuildRequestFilter(const ui::Element& textOwner) noexcept {
    filters_.Clear();
    groups_.Clear();
    allExtensions_.Clear();
    if (auto resolved = ResolveInto(textOwner, requestFilterName_, allName_); !resolved) {
        return resolved;
    }

    return filters_.TryPushBack({allName_.View(), requestExtensions_.View()});
}

void ImportFileDialog::RememberDirectory(StringView file) noexcept {
    usize at = file.ByteCount();
    while (at > 0 && file.Data()[at - 1] != '/' && file.Data()[at - 1] != '\\') {
        --at;
    }

    if (at == 0) {
        return;
    }

    // 구분자 앞까지가 폴더다.
    if (auto kept = lastDirectory_.TryAssign(file.SliceBytes(0, at - 1)); !kept) {
        Log::Warning(LogEditorFramework, "The last import folder could not be kept ({Error})",
                     ErrorCodeName(kept.Error()));
    }
}

Result<bool> ImportFileDialog::Show(const ui::SystemModalOwner& owner) noexcept {
    if (auto built = requestExtensions_.IsEmpty() ? BuildFilters(*textOwner_, outputType_)
                                                  : BuildRequestFilter(*textOwner_);
        !built) {
        return Result<bool>::Failure(built.Error());
    }

    String title(allocator_);
    if (auto resolved = ResolveInto(*textOwner_, title_, title); !resolved) {
        return Result<bool>::Failure(resolved.Error());
    }

    desktop_dialogs::OpenFileDialogArgs args;
    // owner를 부모로 넘긴다(대화상자가 부모를 끄고 닫기 전에 켜 활성이 돌아온다 — STD59).
    args.parent = platform::NativeWindowHandle{owner.window, owner.instance};
    args.title = title.View();
    args.initialDirectory =
        DirectoryExists(directory_.View()) ? directory_.View() : lastDirectory_.View();
    args.filters = filters_.View();
    args.multiple = multiple_;
    return presenter_.IsBound() ? presenter_.Execute(allocator_, args, files_)
                                : desktop_dialogs::ShowOpenFileDialog(allocator_, args, files_);
}

void ImportFileDialog::Run(const ui::SystemModalOwner& owner) noexcept {
    files_.Clear();
    chosen_ = Show(owner);
    ran_ = true;
    // 대화상자가 떠 있는 동안 창 내용이 사라졌을 수 있다 — 더 쓰지 않는다.
    textOwner_ = nullptr;
    if (chosen_ && chosen_.Value() && !files_.IsEmpty()) {
        RememberDirectory(files_[0].View());
    }
}

void ImportFileDialog::Deliver() noexcept {
    if (!ran_) {
        return;
    }

    // 콜백이 다음 요청을 맡겨도 되게 결과를 꺼낸 뒤 부른다.
    ran_ = false;
    pending_ = false;
    const Result<bool> chosen = Move(chosen_);
    const Array<String> files = Move(files_);
    chosen_ = Result<bool>::Success(false);
    files_ = Array<String>(allocator_);
    (void)onPicked_.ExecuteIfBound(chosen, files.View());
}

} // namespace rocks::editor
