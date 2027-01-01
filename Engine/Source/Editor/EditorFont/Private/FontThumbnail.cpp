#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontThumbnail.h"

#include "EditorFontLog.h"
#include "FontAssetName.h"
#include "FontPageFile.h"
#include "FontThumbnailPaint.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/DetachedBulk.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPainting.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontConversions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <Task/WorkerScheduler.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/TextBackend.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// Docs/Design/Font 17.8절.
namespace rocks::editor {

namespace {

namespace font_thumbnail_file {

// face 에셋 하나의 글꼴 파일이다.
struct FaceFile {
    explicit FaceFile(Allocator& allocator) noexcept : source(allocator) {
    }

    ObjectHandle face{};
    DetachedBulk source;
};

// 한 줄을 그릴 face다. 기술의 자료는 워커가 채운다.
struct NameLine {
    usize file = 0;
    text::FontFaceDesc desc{};
};

// 파일의 내용이 잘못되어 다시 읽어도 같은 오류인지다. 그 밖의 읽기 실패는 다른 프로그램이 파일을
// 잠깐 잡은 때처럼 다음에는 될 수 있다.
bool IsBadContent(ErrorCode error) noexcept {
    return error == ErrorCode::CorruptData || error == ErrorCode::Unsupported ||
           error == ErrorCode::InvalidArgument;
}

// On Demand 글꼴의 그림이다.
class NamePainting final : public AssetThumbnailPainting {
public:
    NamePainting(Allocator& allocator, uint32 imageSize) noexcept
        : name(allocator), files(allocator), lines(allocator), allocator_(allocator),
          size_(imageSize) {
    }

    Result<void> Paint(const WorkerTaskContext& context,
                       raster::RasterImage& out) noexcept override {
        Array<text::FontFaceDesc> faces(allocator_);
        ErrorCode problem = ErrorCode::None;
        for (usize index = 0; index < files.Size(); ++index) {
            if (context.IsCancellationRequested()) {
                return Result<void>::Failure(ErrorCode::Cancelled);
            }

            const auto data = Load(files[index]);
            if (!data) {
                // 줄이 빠진 그림이 정상 키로 파일에 남지 않게 한다.
                if (!IsBadContent(data.Error())) {
                    return Result<void>::Failure(data.Error());
                }

                Log::Warning(LogEditorFont,
                             "A font file of the '{Font}' thumbnail could not be read ({Error})",
                             name.View(), ErrorCodeName(data.Error()));
                problem = data.Error();
                continue;
            }

            for (NameLine& line : lines) {
                if (line.file == index) {
                    line.desc.data = data.Value();
                }
            }
        }

        // 줄의 차례는 entry의 차례다.
        for (const NameLine& line : lines) {
            if (!line.desc.data) {
                continue;
            }

            if (auto added = faces.TryPushBack(line.desc); !added) {
                return added;
            }
        }

        return faces.IsEmpty()
                   ? Result<void>::Failure(problem)
                   : PaintFontNames(allocator_, name.View(), faces.View(), size_, &context, out);
    }

    String name;
    Array<FaceFile> files;
    Array<NameLine> lines;

private:
    Result<SharedPtr<const text::FontFaceData>> Load(const FaceFile& file) noexcept {
        Array<uint8> scratch(allocator_);
        const auto bytes = file.source.Read(platform::PhysicalFileSystem(), scratch);
        return bytes ? text::FontFaceData::TryCreate(allocator_, bytes.Value())
                     : Result<SharedPtr<const text::FontFaceData>>::Failure(bytes.Error());
    }

    Allocator& allocator_;
    uint32 size_ = 0;
};

// Prebaked 글꼴의 그림이다.
class PagePainting final : public AssetThumbnailPainting {
public:
    PagePainting(Allocator& allocator, uint32 imageSize) noexcept
        : pixels(allocator), allocator_(allocator), size_(imageSize) {
    }

    Result<void> Paint(const WorkerTaskContext& context,
                       raster::RasterImage& out) noexcept override {
        (void)context;
        Array<uint8> scratch(allocator_);
        const auto bytes = pixels.Read(platform::PhysicalFileSystem(), scratch);
        return bytes ? PaintFontPage(allocator_, shape, bytes.Value(), distanceFieldRadius, size_,
                                     out)
                     : Result<void>::Failure(bytes.Error());
    }

    FontPageShape shape{};
    DetachedBulk pixels;
    float distanceFieldRadius = 0.0f;

private:
    Allocator& allocator_;
    uint32 size_ = 0;
};

// object가 든 패키지에서 ref를 떼어 낸다.
Result<void> TakeBulk(EditorPackageSet& packages, ObjectHandle object, const BulkDataRef& ref,
                      DetachedBulk& out) noexcept {
    const auto package = packages.Registry().GetOutermost(packages.Access(), object);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    const EditorPackageInfo* const info = packages.FindByPackage(package.Value());
    return info != nullptr && info->store != nullptr ? out.Take(*info->store, ref)
                                                     : Result<void>::Failure(ErrorCode::NotFound);
}

template <typename T>
Result<T*> ReadAsset(EditorPackageSet& packages, ObjectHandle object) noexcept {
    // 값은 이 스레드가 객체를 고치기 전까지 산다. 읽는 동안에는 고치지 않는다.
    auto borrowed = packages.Registry().Resolve<T>(packages.Access(), object);
    return borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
}

// painting에서 face의 파일 번호다. 처음 보는 face면 파일의 자리를 더한다.
Result<usize> FindOrAddFile(EditorPackageSet& packages, ObjectHandle face, const FontFace& value,
                            Allocator& allocator, NamePainting& painting) noexcept {
    for (usize index = 0; index < painting.files.Size(); ++index) {
        if (painting.files[index].face == face) {
            return Result<usize>::Success(index);
        }
    }

    FaceFile file(allocator);
    file.face = face;
    auto taken = TakeBulk(packages, face, value.sourceData, file.source);
    if (taken) {
        taken = painting.files.TryPushBack(Move(file));
    }

    return taken ? Result<usize>::Success(painting.files.Size() - 1)
                 : Result<usize>::Failure(taken.Error());
}

Result<void> AddLine(EditorPackageSet& packages, const TypefaceEntryDesc& entry,
                     bool useLineOverrides, Allocator& allocator, NamePainting& painting) noexcept {
    const ObjectHandle face = entry.face.Handle();
    const auto value = ReadAsset<FontFace>(packages, face);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const auto file = FindOrAddFile(packages, face, *value.Value(), allocator, painting);
    if (!file) {
        return Result<void>::Failure(file.Error());
    }

    return painting.lines.TryPushBack(
        {.file = file.Value(),
         .desc = MakeFontFaceDesc(*value.Value(), {}, entry.subFaceIndex, useLineOverrides)});
}

using Painted = Result<SharedPtr<AssetThumbnailPainting>>;

Painted MakeNamePainting(EditorPackageSet& packages, const Font& font,
                         const AssetThumbnailArgs& args) noexcept {
    if (font.runtimeSource == FontRuntimeSource::DefaultStyle) {
        return Painted::Failure(ErrorCode::Unsupported);
    }

    auto painting = SharedPtr<NamePainting>::TryMake(args.allocator, args.allocator,
                                                     static_cast<uint32>(args.maxSize));
    if (!painting) {
        return Painted::Failure(painting.Error());
    }

    NamePainting& made = *painting.Value();
    if (auto named = made.name.TryAssign(FontAssetName(packages, args.asset)); !named) {
        return Painted::Failure(named.Error());
    }

    const CompositeFontDesc& composite = font.compositeFont;
    const auto& entries = composite.defaultTypeface.entries;
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index].face.Handle().IsNull()) {
            continue;
        }

        const auto added = AddLine(packages, entries[index], composite.enableAscentDescentOverride,
                                   args.allocator, made);
        if (!added && added.Error() == ErrorCode::OutOfMemory) {
            return Painted::Failure(added.Error());
        }

        if (!added) {
            Log::Warning(LogEditorFont,
                         "Typeface entry {Entry} was left out of the '{Font}' thumbnail ({Error})",
                         index, made.name.View(), ErrorCodeName(added.Error()));
        }
    }

    return made.lines.IsEmpty()
               ? Painted::Failure(ErrorCode::Unsupported)
               : Painted::Success(SharedPtr<AssetThumbnailPainting>(Move(painting.Value())));
}

Painted MakePagePainting(EditorPackageSet& packages, const Font& font,
                         const AssetThumbnailArgs& args) noexcept {
    const PrebakedFontData& data = font.prebaked;
    if (data.pages.Size() == 0 || data.pages[0].IsNull()) {
        return Painted::Failure(ErrorCode::Unsupported);
    }

    const ObjectHandle page = data.pages[0];
    const auto texture = ReadAsset<Texture2D>(packages, page);
    if (!texture) {
        return Painted::Failure(texture.Error());
    }

    auto painting = SharedPtr<PagePainting>::TryMake(args.allocator, args.allocator,
                                                     static_cast<uint32>(args.maxSize));
    if (!painting) {
        return Painted::Failure(painting.Error());
    }

    PagePainting& made = *painting.Value();
    const TextureSource& source = texture.Value()->source;
    made.shape = {.format = source.format, .width = source.sizeX, .height = source.sizeY};
    made.distanceFieldRadius = data.distanceFieldRadius;
    const auto taken = TakeBulk(packages, page, source.bulk, made.pixels);
    return taken ? Painted::Success(SharedPtr<AssetThumbnailPainting>(Move(painting.Value())))
                 : Painted::Failure(taken.Error());
}

// 글꼴을 열어 그릴 재료를 모은다.
Painted ReadFont(EditorPackageSet& packages, const AssetThumbnailArgs& args) noexcept {
    const auto package = packages.Open(args.asset);
    if (!package) {
        return Painted::Failure(package.Error());
    }

    const auto object = packages.Registry().FindChild(packages.Access(), package.Value(), "");
    if (!object) {
        return Painted::Failure(object.Error());
    }

    const auto font = ReadAsset<Font>(packages, object.Value());
    if (!font) {
        return Painted::Failure(font.Error());
    }

    return font.Value()->cacheType == FontCacheType::Prebaked
               ? MakePagePainting(packages, *font.Value(), args)
               : MakeNamePainting(packages, *font.Value(), args);
}

} // namespace font_thumbnail_file

} // namespace

using namespace font_thumbnail_file;

Result<UniquePtr<AssetThumbnailJob>> MakeFontThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.packages == nullptr || !args.work.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    // 열려 있지 않던 패키지는 다시 닫는다(글꼴의 face와 페이지도 함께 열린다).
    Array<AssetId> before(args.allocator);
    if (auto listed = args.packages->CollectOpen(before); !listed) {
        return Made::Failure(listed.Error());
    }

    auto painting = ReadFont(*args.packages, args);
    const auto closed = args.packages->CloseTemporary(before.View());
    if (!painting) {
        return Made::Failure(painting.Error());
    }

    return closed ? StartThumbnailPainting(args, Move(painting.Value()))
                  : Made::Failure(closed.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
