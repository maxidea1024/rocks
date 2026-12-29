#include <UiSampleContent/GalleryContentCommandlet.h>

#include <Font/Font.generated.h>
#include <ReflectionText/TextAssignments.h>
#include <UiSampleContent/GalleryFontSample.h>
#include <UiSampleContent/SampleContentWriter.h>

// ui-gallery-content 구현이다(Docs/Design/Font 14.7절). 인수·잠금·휴지통·되돌리기·출력은
// RunSampleContentCommand가 맡고 여기서는 에셋 표만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView UiGalleryContentUsage =
    "usage: ui-gallery-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the font sample assets of the UiDemo\n"
    "  gallery with their fixed AssetIds: three font faces imported from the test fonts\n"
    "  under Engine/Source/ThirdParty and the font /Game/Fonts/GalleryFont that combines\n"
    "  them. Prints '<path> <AssetId>' per asset in writing order.\n"
    "  If any of the paths has a package the command fails with DuplicatePath and\n"
    "  writes nothing; --replace moves the existing packages to\n"
    "  Saved/UiGalleryContent/Trash, writes them again with the same ids and deletes\n"
    "  the trash files. If writing fails the packages written so far are deleted and the\n"
    "  originals are restored.\n";

constexpr StringView UiGalleryContentTrash = "/UiGalleryContent/Trash";
// 글꼴 임포터 이름이다(FontTools FontFaceImporterName).
constexpr StringView GalleryFontImporter = "font_face";

// 글꼴 파일 하나를 임포트한다(data는 GalleryFontFace).
Result<int32> WriteFontFace(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const ui::GalleryFontFace& face = *static_cast<const ui::GalleryFontFace*>(asset.data);
    String source(writer.WorkAllocator());
    auto joined = source.TryAppend(writer.Session().layout.EngineDirectory());
    if (joined) {
        joined = source.TryAppend("/");
    }

    if (joined) {
        joined = source.TryAppend(face.sourceFile);
    }

    if (!joined) {
        return Result<int32>::Failure(joined.Error());
    }

    // 조합 글꼴은 따로 만드므로 임포터가 Font를 만들지 않게 한다.
    const reflection_text::TextAssignment settings[] = {
        {reflection_text::AssignmentKind::Set, "createFont", "No", 0},
        {reflection_text::AssignmentKind::Set, "loadingPolicy", face.loadingPolicy, 0}};
    return writer.ImportFile(asset, source.View(), GalleryFontImporter, settings);
}

// 이미 쓴 face 셋을 조합한 Font를 쓴다.
Result<int32> WriteFont(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    return writer.WritePackage(asset, GeneratedType<Font>::Id(), "font",
                               [&writer](ObjectHandle object) noexcept -> Result<void> {
                                   constexpr usize FaceCount =
                                       static_cast<usize>(ui::GalleryFontScript::Count);
                                   ObjectHandle faces[FaceCount] = {};
                                   for (usize index = 0; index < FaceCount; ++index) {
                                       auto face =
                                           writer.OpenAsset(ui::GalleryFontFaces()[index].id);
                                       if (!face) {
                                           return Result<void>::Failure(face.Error());
                                       }

                                       faces[index] = face.Value();
                                   }

                                   return ui::BuildGalleryFont(writer.Objects(), object, faces);
                               });
}

} // namespace

Result<int32> RunUiGalleryContentCommand(void* context, Span<const StringView> args,
                                         CommandletOutput& output) noexcept {
    constexpr usize FaceCount = static_cast<usize>(ui::GalleryFontScript::Count);
    SampleContentAsset assets[FaceCount + 1];
    for (usize index = 0; index < FaceCount; ++index) {
        const ui::GalleryFontFace& face = ui::GalleryFontFaces()[index];
        assets[index] = {face.path, face.id, &WriteFontFace, &face};
    }

    assets[FaceCount] = {ui::GalleryFontPath, ui::GalleryFontAssetId, &WriteFont};
    return RunSampleContentCommand(
        {UiGalleryContentCommandName, UiGalleryContentUsage, UiGalleryContentTrash, assets},
        context, args, output);
}

} // namespace rocks::commandlet_host
