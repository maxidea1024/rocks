#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPageDetails.h"

#include "EditorFontLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>

// Docs/Design/Font 17.7절.
namespace rocks::editor {

namespace {

namespace font_page_details_file {

constexpr TextLiteral NoPageText =
    Loc("FontEditor.PageDetails.NoPage", "Select a texture page to see its details.");

} // namespace font_page_details_file

} // namespace

using namespace font_page_details_file;

FontPageDetails::~FontPageDetails() noexcept {
    Release();
}

Result<void> FontPageDetails::Initialize(FontPageDetailsArgs&& args) noexcept {
    if (content_.element) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.extensions == nullptr || args.details == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetDetailsArgs details = *args.details;
    details.object = {};
    details.instanceLayouts = {};
    details.emptyText = NoPageText;
    auto made = args.extensions->MakeAssetDetails(details);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    content_ = Move(made.Value());
    editing_ = args.editing;
    commands_ = details.commands;
    closed_ = Move(args.closed);
    if (editing_ == nullptr) {
        return Result<void>::Success();
    }

    auto heard = editing_->AddListener(*this);
    listens_ = static_cast<bool>(heard);
    return heard;
}

void FontPageDetails::Release() noexcept {
    closed_ = {};
    if (listens_) {
        editing_->RemoveListener(*this);
        listens_ = false;
    }

    if (content_.release.IsBound()) {
        const Delegate<void()> release = Move(content_.release);
        release.Execute();
    }

    document_ = nullptr;
    commands_ = nullptr;
    editing_ = nullptr;
}

void FontPageDetails::Clear() noexcept {
    document_ = nullptr;
    if (!content_.retarget.IsBound()) {
        return;
    }

    if (auto cleared = content_.retarget.Execute({}); !cleared) {
        Log::Error(LogEditorFont, "The font page details could not be cleared ({Error})",
                   ErrorCodeName(cleared.Error()));
    }
}

Result<void> FontPageDetails::Show(AssetId asset, ObjectHandle texture) noexcept {
    if (asset.IsNull() || texture.IsNull() || editing_ == nullptr) {
        Clear();
        return Result<void>::Success();
    }

    const auto opened = editing_->OpenDocument(asset);
    if (!opened) {
        Clear();
        return Result<void>::Failure(opened.Error());
    }

    if (!content_.retarget.IsBound()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto shown = content_.retarget.Execute({.document = opened.Value(),
                                            .commands = commands_,
                                            .objects = Span<const ObjectHandle>(&texture, 1)});
    if (shown) {
        document_ = opened.Value();
    } else {
        Clear();
    }

    return shown;
}

void FontPageDetails::OnDocumentClosing(AssetDocument& document) noexcept {
    if (&document == document_) {
        Clear();
        closed_.ExecuteIfBound();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
