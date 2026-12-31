#include <UiSampleContent/EngineFontContentCommandlet.h>

#include <Core/FileRead.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Font/TextLibraryData.generated.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>
#include <UiSampleContent/EngineFontContent.h>
#include <UiSampleContent/SampleContentWriter.h>

// engine-font-content 구현이다(Docs/Design/Font 15.3절). 인수·잠금·휴지통·되돌리기·출력은
// RunSampleContentCommand가 맡고 여기서는 에셋 표만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView EngineFontContentUsage =
    "usage: engine-font-content [--replace] [--wait=<seconds>]\n"
    "  Take the engine write lock and write the default font assets of the engine with\n"
    "  their fixed AssetIds: the font faces under /Engine/Fonts/Faces, the font\n"
    "  /Engine/Fonts/Roboto that combines them and /Engine/Fonts/TextLibraryData (the ICU\n"
    "  data). The sources are the files under Engine/Source/ThirdParty. Prints\n"
    "  '<path> <AssetId>' per asset in writing order.\n"
    "  If any of the paths has a package the command fails with DuplicatePath and\n"
    "  writes nothing; --replace moves the existing packages to\n"
    "  Engine/Saved/EngineFontContent/Trash, writes them again with the same ids and\n"
    "  deletes the trash files. If writing fails the packages written so far are deleted\n"
    "  and the originals are restored.\n";

constexpr StringView EngineFontContentTrash = "/EngineFontContent/Trash";
// 글꼴 임포터 이름이다(FontTools FontFaceImporterName).
constexpr StringView EngineFontImporter = "font_face";
// ICU 자료의 읽기 상한이다(지금 약 3.5MB).
constexpr uint64 MaxTextLibraryDataBytes = 64ull * 1024 * 1024;

// FontFace::hinting의 열거자 이름이다(text::FontHinting 순).
constexpr StringView HintingNames[] = {"Default", "Auto", "AutoLight", "Monochrome", "None"};
static_assert(static_cast<usize>(text::FontHinting::None) + 1 ==
                  sizeof(HintingNames) / sizeof(HintingNames[0]),
              "HintingNames must match text::FontHinting");

// 글꼴 파일 하나를 임포트한다(data는 EngineFontFace).
Result<int32> WriteEngineFontFace(SampleContentWriter& writer,
                                  const SampleContentAsset& asset) noexcept {
    const ui::EngineFontFace& face = *static_cast<const ui::EngineFontFace*>(asset.data);
    const StringView relative = ui::EngineFontSourceFile(face);
    if (relative.IsEmpty()) {
        return Fail(writer.Output(), writer.WorkAllocator(), writer.Command(), 1,
                    "NotFound: {}: the tool fonts have no file {}", asset.path, face.fileName);
    }

    String source(writer.WorkAllocator());
    if (auto joined = writer.EngineFile(relative, source); !joined) {
        return Result<int32>::Failure(joined.Error());
    }

    // 조합 글꼴은 따로 만드므로 임포터가 Font를 만들지 않게 한다.
    const reflection_text::TextAssignment settings[] = {
        {reflection_text::AssignmentKind::Set, "createFont", "No", 0},
        {reflection_text::AssignmentKind::Set, "loadingPolicy", "LazyLoad", 0},
        {reflection_text::AssignmentKind::Set, "hinting",
         HintingNames[static_cast<usize>(face.hinting)], 0}};
    return writer.ImportFile(asset, source.View(), EngineFontImporter, settings);
}

// 이미 쓴 face들을 조합한 Font를 쓴다.
Result<int32> WriteEngineFont(SampleContentWriter& writer,
                              const SampleContentAsset& asset) noexcept {
    return writer.WritePackage(asset, GeneratedType<Font>::Id(), "font",
                               [&writer](ObjectHandle object) noexcept -> Result<void> {
                                   Array<ObjectHandle> faces(writer.WorkAllocator());
                                   for (const ui::EngineFontFace& row : ui::EngineFontFaces()) {
                                       auto face = writer.OpenAsset(row.id);
                                       if (!face) {
                                           return Result<void>::Failure(face.Error());
                                       }

                                       if (auto kept = faces.TryPushBack(face.Value()); !kept) {
                                           return kept;
                                       }
                                   }

                                   return ui::BuildEngineFont(writer.Objects(), object,
                                                              faces.View());
                               });
}

// bytes를 id 패키지의 저장소에 두고 object의 data로 한다.
Result<void> SetTextLibraryData(SampleContentWriter& writer, AssetId id, ObjectHandle object,
                                Array<uint8>&& bytes) noexcept {
    auto staged = writer.Session().service->Packages().StageBulk(id, Move(bytes));
    if (!staged) {
        return Result<void>::Failure(staged.Error());
    }

    ObjectRegistry& objects = writer.Objects();
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<TextLibraryData>(access, object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    borrow.Value().Get().Value()->data = staged.Value();
    return Result<void>::Success();
}

// ICU 자료 파일을 담은 에셋을 쓴다.
Result<int32> WriteTextLibraryData(SampleContentWriter& writer,
                                   const SampleContentAsset& asset) noexcept {
    String source(writer.WorkAllocator());
    if (auto joined = writer.EngineFile(ui::EngineTextLibraryDataFile(), source); !joined) {
        return Result<int32>::Failure(joined.Error());
    }

    Array<uint8> bytes(writer.WorkAllocator());
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), source.View(),
                              MaxTextLibraryDataBytes, bytes, existed);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(read.Error());
    }

    if (!read || !existed || bytes.IsEmpty()) {
        const ErrorCode error = !read      ? read.Error()
                                : !existed ? ErrorCode::NotFound
                                           : ErrorCode::CorruptData;
        return Fail(writer.Output(), writer.WorkAllocator(), writer.Command(), 1,
                    "{}: {}: cannot read the ICU data {}", ErrorCodeName(error), asset.path,
                    source.View());
    }

    return writer.WritePackage(asset, GeneratedType<TextLibraryData>::Id(), "text library data",
                               [&](ObjectHandle object) noexcept {
                                   return SetTextLibraryData(writer, asset.id, object, Move(bytes));
                               });
}

} // namespace

Result<int32> RunEngineFontContentCommand(void* context, Span<const StringView> args,
                                          CommandletOutput& output) noexcept {
    // 참조되는 것이 먼저다: face들, 조합 글꼴, ICU 자료.
    Array<SampleContentAsset> assets(*static_cast<const AssetCommandContext*>(context)->allocator);
    for (const ui::EngineFontFace& face : ui::EngineFontFaces()) {
        if (auto added = assets.TryPushBack({face.path, face.id, &WriteEngineFontFace, &face});
            !added) {
            return Result<int32>::Failure(added.Error());
        }
    }

    const SampleContentAsset rest[] = {
        {EngineFontPath, EngineFontId, &WriteEngineFont},
        {TextLibraryDataPath, TextLibraryDataId, &WriteTextLibraryData}};
    if (auto added = assets.TryAppend(rest); !added) {
        return Result<int32>::Failure(added.Error());
    }

    SampleContentCommand command;
    command.name = EngineFontContentCommandName;
    command.usage = EngineFontContentUsage;
    command.trashFolder = EngineFontContentTrash;
    command.assets = assets.View();
    command.scope = AssetSessionScope::EngineOnly;
    return RunSampleContentCommand(command, context, args, output);
}

} // namespace rocks::commandlet_host
