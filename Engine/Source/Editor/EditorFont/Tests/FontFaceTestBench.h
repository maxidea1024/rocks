#pragma once

#include "../../../Developer/FontTools/Tests/FontImportPaths.h"
#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../Runtime/UiWindowHost/Tests/FontTextTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Font/FontModule.h>
#include <FontTools/FontFaceImporter.h>
#include <Localization/TextContext.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <TextLayoutBackend/InspectFontFile.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiWindowHost/Text/FontText.h>

// 글꼴 편집기 시험의 장면이다(Docs/Design/Font 17.14절 5): 실제 글꼴 파일을 디스크 프로젝트에
// 임포트하고, 그 FontFace를 편집기처럼 열어 문서와 명령으로 고친다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::font_face_test {

using asset_test::AssetEnv;
using asset_test::Pointer;

inline constexpr StringView TitlePath = "/Game/Title";

// 원문 문맥으로 푼 문구가 expected인지다.
inline bool ShowsText(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

// path 파일의 내용 전부다. 읽지 못하면 거짓이다.
inline bool ReadBytes(StringView path, Array<uint8>& out) noexcept {
    platform::File file;
    uint64 size = 0;
    const bool read = file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                                platform::FileOpenMode::ReadExisting) &&
                      file.Size(size) && out.TryResize(static_cast<usize>(size)) &&
                      file.ReadExact(out.Data(), static_cast<usize>(size)).status;
    return static_cast<bool>(file.Close()) && read;
}

struct FontFaceBench {
    FontFaceBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : allocator(env.allocator), typesReady(RegisterFontTypes(env.modules)),
          scene(env, projectTag, engineTag), tokens(env.allocator), documents(env.allocator),
          editing(env.allocator, scene.scene.session.Packages(), documents),
          commands(env.allocator, documents), report(env.allocator), bytes(env.allocator) {
        importer.SetInspector(&text::InspectFontFile);
        auto made =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
        if (made) {
            shaper = SharedPtr<ui::TextShaper>(made.Value());
        }

        ready = env.Ready() && typesReady && scene.ready && shaper &&
                RegisterFontFaceImporter(&importer, scene.importers, tokens) && editing.Start();
    }

    editor::EditorAssetSession& Session() noexcept {
        return scene.scene.session;
    }

    EditorPackageSet& Packages() noexcept {
        return Session().Packages();
    }

    ObjectRegistry& Registry() noexcept {
        return Packages().Registry();
    }

    // fontPath의 글꼴을 SourceArt/name에 둔다. 그 내용은 bytes에 남는다.
    bool Put(const char* fontPath, StringView name) noexcept {
        return textlayouttest::ReadTestFile(fontPath, bytes) &&
               scene.PutSource(
                   name, StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    }

    // fontPath의 글꼴을 name으로 두고 TitlePath에 임포트해 연다.
    bool OpenTitle(const char* fontPath, StringView name) noexcept {
        if (!Put(fontPath, name) ||
            !Session().Import(scene.SourcePath(name).View(), TitlePath, report)) {
            return false;
        }

        asset = report.id;
        return Open(asset);
    }

    // id의 FontFace를 연다.
    bool Open(AssetId id) noexcept {
        if (!Packages().Open(id)) {
            return false;
        }

        auto opened = editing.OpenDocument(id);
        if (!opened) {
            return false;
        }

        asset = id;
        document = opened.Value();
        auto object = Registry().FindChild(Packages().Access(), Packages().Find(id)->package, "");
        face = object ? object.Value() : ObjectHandle{};
        return Face() != nullptr;
    }

    // 원본을 fontPath의 글꼴로 바꿔 name에 두고, 연 채로 다시 임포트한다.
    bool Reimport(const char* fontPath, StringView name) noexcept {
        return Put(fontPath, name) &&
               Session().ReimportOpen(TitlePath, scene.SourcePath(name).View(), editing, report);
    }

    const FontFace* Face() noexcept {
        return Pointer<FontFace>(Registry(), face);
    }

    // 세부 창처럼 명령으로 필드 하나를 고친다.
    bool Set(StringView field, const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(Registry(), Packages().Access(), face, field, path)) {
            return false;
        }

        const editor::CommandHeader header{.document = document->Id(),
                                           .expectedRevision = document->Revision()};
        const ObjectHandle targets[] = {face};
        return commands.SetProperty(header, targets, path.View(), value).IsSuccess();
    }

    bool SetBool(StringView field, bool value) noexcept {
        FieldValue written(allocator);
        written.kind = ValueKind::Bool;
        written.boolean = value;
        return Set(field, written);
    }

    bool SetUnsigned(StringView field, uint32 value) noexcept {
        FieldValue written(allocator);
        written.kind = ValueKind::UInt32;
        written.unsignedInteger = value;
        return Set(field, written);
    }

    bool SetInteger(StringView field, int32 value) noexcept {
        FieldValue written(allocator);
        written.kind = ValueKind::Int32;
        written.signedInteger = value;
        return Set(field, written);
    }

    bool Undo() noexcept {
        return static_cast<bool>(editing.History().Undo());
    }

    Allocator& allocator;
    bool typesReady;
    // 임포터는 등록보다 오래 산다.
    FontFaceImporter importer;
    editor_import_test::ImportSessionScene scene;
    Array<AssetImporterRegistration> tokens;
    editor::EditDocuments documents;
    editor::AssetEditing editing;
    editor::EditCommands commands;
    editor::AssetOperationReport report;
    Array<uint8> bytes;
    SharedPtr<ui::TextShaper> shaper;
    AssetId asset{};
    ObjectHandle face{};
    editor::AssetDocument* document = nullptr;
    bool ready = false;
};

// 셸이 글자를 그리는 곳이다. 소스보다 나중에 부순다.
struct ShellText {
    explicit ShellText(Allocator& allocator) noexcept
        : renderer(allocator), font(allocator, renderer),
          ready(ui::fonttexttest::InitializeRoboto(allocator, font)) {
    }

    ui::NullUiRenderer renderer;
    ui::FontText font;
    bool ready;
};

} // namespace rocks::font_face_test

#endif // ROCKS_WITH_EDITOR_DATA
