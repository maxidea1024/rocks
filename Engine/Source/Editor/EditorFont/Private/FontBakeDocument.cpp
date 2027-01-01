#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontBakeDocument.h"

#include "EditorFontLog.h"

#include <AssetDatabase/ImportRecordOptions.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorFont/FontBakeSettings.generated.h>
#include <Font/PrebakedFontImportOptions.generated.h>
#include <Object/TypeRegistry.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextLines.h>

// Docs/Design/Font 17.6절.
namespace rocks::editor {

namespace {

namespace font_bake_document_file {

// 굽기 설정 Registry의 문맥 ID다(다른 Registry와 겹치지 않는 고정 값 — "FONTBAKE").
constexpr ContextId FontBakeContext{0x464F4E5442414B45, 1};
constexpr StringView CharactersOption = "characters";

// lines의 줄마다 대입 하나를 out에 더한다. skipped의 줄은 뺀다. 대입은 lines를 가리킨다.
Result<void> SplitLines(StringView lines, StringView skipped,
                        Array<reflection_text::TextAssignment>& out) noexcept {
    usize begin = 0;
    for (usize at = 0; at < lines.ByteCount(); ++at) {
        if (lines.Data()[at] != '\n') {
            continue;
        }

        reflection_text::TextAssignment item;
        if (!reflection_text::MakeTextAssignment(lines.SliceBytes(begin, at - begin),
                                                 static_cast<uint32>(out.Size()), item)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        begin = at + 1;
        if (item.path == skipped) {
            continue;
        }

        if (auto added = out.TryPushBack(item); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace font_bake_document_file

} // namespace

using namespace font_bake_document_file;

// Registry 하나와 설정 객체 하나를 다루는 편집 문서다.
class FontBakeDocument::SettingsDocument final : public EditDocument {
public:
    SettingsDocument(Allocator& allocator, ObjectRegistry& objects, ObjectHandle settings) noexcept
        : EditDocument(allocator, editing_), editing_(allocator, objects, objects.OwnerAccess()),
          settings_(settings) {
    }

    ~SettingsDocument() override {
        Stop();
    }

    Result<void> Start() noexcept override {
        const auto started = editing_.Start();
        return started ? EditDocument::Start() : Result<void>::Failure(started.Error());
    }

    bool Contains(ObjectHandle object) const noexcept override {
        return object == settings_;
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Archetype;
    }

private:
    RegistryEditing editing_;
    ObjectHandle settings_;
};

FontBakeDocument::FontBakeDocument(Allocator& allocator) noexcept : allocator_(allocator) {
}

FontBakeDocument::~FontBakeDocument() noexcept {
    Stop();
}

Result<void> FontBakeDocument::Start(TypeRegistry& types, Span<const uint8> recorded) noexcept {
    if (objects_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = Make(types, recorded);
    if (!made) {
        Stop();
    }

    return made;
}

Result<void> FontBakeDocument::Make(TypeRegistry& types, Span<const uint8> recorded) noexcept {
    auto objects =
        UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, types, FontBakeContext);
    if (!objects) {
        return Result<void>::Failure(objects.Error());
    }

    objects_ = Move(objects.Value());
    auto settings = objects_->NewObject<FontBakeSettings>(objects_->OwnerAccess(),
                                                          TypeIdOf<FontBakeSettings>());
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    settings_ = Move(settings.Value());
    if (!recorded.IsEmpty()) {
        const auto loaded = Load(recorded);
        if (!loaded && loaded.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(loaded.Error());
        }

        if (!loaded) {
            Log::Warning(LogEditorFont,
                         "The recorded bake settings could not be read ({Error}); the defaults are "
                         "shown",
                         ErrorCodeName(loaded.Error()));
        }
    }

    auto document =
        UniquePtr<SettingsDocument>::TryMake(allocator_, allocator_, *objects_, settings_.Handle());
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    document_ = Move(document.Value());
    if (auto started = document_->Start(); !started) {
        return started;
    }

    auto documents = UniquePtr<EditDocuments>::TryMake(allocator_, allocator_);
    if (!documents) {
        return Result<void>::Failure(documents.Error());
    }

    documents_ = Move(documents.Value());
    if (auto registered = documents_->Register(*document_); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    auto commands = UniquePtr<EditCommands>::TryMake(allocator_, allocator_, *documents_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

Result<void> FontBakeDocument::Load(Span<const uint8> recorded) noexcept {
    const auto type =
        objects_->Types().AcquireValueType(TypeIdOf<PrebakedFontImportOptions>(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto borrowed =
        objects_->ResolveForWrite<FontBakeSettings>(objects_->OwnerAccess(), settings_.Handle());
    auto settings =
        borrowed ? borrowed.Value().Get() : Result<FontBakeSettings*>::Failure(borrowed.Error());
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const auto target = reflection_text::AssignmentTarget::Value(
        *objects_, objects_->OwnerAccess(), type.Value(), &settings.Value()->options,
        objects_->ObjectAllocator());
    reflection_text::TextDiagnostics diagnostics(allocator_);
    return ReadImportRecordOptions(allocator_, recorded, target, {}, diagnostics);
}

void FontBakeDocument::Stop() noexcept {
    commands_.Reset();
    if (documents_ && document_) {
        documents_->Unregister(*document_);
    }

    documents_.Reset();
    document_.Reset();
    settings_.Reset();
    if (!objects_) {
        return;
    }

    if (auto shut = objects_->Shutdown(objects_->OwnerAccess()); !shut) {
        Log::Error(LogEditorFont, "The bake settings did not shut down ({Error})",
                   ErrorCodeName(shut.Error()));
    }

    objects_.Reset();
}

EditDocument& FontBakeDocument::Document() const noexcept {
    return *document_;
}

Result<PrebakedFontOptionIssue> FontBakeDocument::Check() const noexcept {
    using Checked = Result<PrebakedFontOptionIssue>;
    auto borrowed =
        objects_->Resolve<FontBakeSettings>(objects_->OwnerAccess(), settings_.Handle());
    const auto settings =
        borrowed ? borrowed.Value().Get() : Result<FontBakeSettings*>::Failure(borrowed.Error());
    return settings ? Checked::Success(CheckPrebakedFontOptions(settings.Value()->options))
                    : Checked::Failure(settings.Error());
}

Result<void> FontBakeDocument::Write(FontBakeAssignments& out) const noexcept {
    out.items.Clear();
    out.lines.Clear();
    out.characters.Clear();
    const auto type =
        objects_->Types().AcquireValueType(TypeIdOf<PrebakedFontImportOptions>(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto borrowed =
        objects_->Resolve<FontBakeSettings>(objects_->OwnerAccess(), settings_.Handle());
    const auto settings =
        borrowed ? borrowed.Value().Get() : Result<FontBakeSettings*>::Failure(borrowed.Error());
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    // 줄 출력은 줄바꿈이 든 글을 받지 않는다. 문자 목록에는 줄바꿈이 있을 수 있어 따로 넘긴다.
    PrebakedFontImportOptions options(allocator_);
    Result<void> written =
        type.Value().StructOps().copy(&options, &settings.Value()->options, allocator_);
    if (written) {
        written = out.characters.TryAssign(options.characters.View());
    }

    options.characters.Clear();
    if (written) {
        const auto source = reflection_text::AssignmentTarget::Value(
            *objects_, objects_->OwnerAccess(), type.Value(), &options, allocator_);
        written = reflection_text::ExportLines(source, out.lines, {});
    }

    if (written) {
        written = SplitLines(out.lines.View(), CharactersOption, out.items);
    }

    return written ? out.items.TryPushBack({.path = CharactersOption,
                                            .value = out.characters.View(),
                                            .sourceIndex = static_cast<uint32>(out.items.Size())})
                   : Move(written);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
