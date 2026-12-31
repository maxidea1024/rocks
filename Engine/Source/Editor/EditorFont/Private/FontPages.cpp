#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPages.h"

#include "EditorFontLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// Docs/Design/Font 17.7절.
namespace rocks::editor {

namespace {

namespace font_pages_file {

constexpr StringView UpdateTitle = "Update Font Pages";

// 읽지 못하는 페이지면 빈 칸이다.
FontPageView ReadPage(ObjectRegistry& registry, const EditorPackageSet& packages,
                      ObjectHandle texture) noexcept {
    const ObjectAccessContext access = packages.Access();
    if (texture.IsNull()) {
        return {};
    }

    const auto package = registry.GetOutermost(access, texture);
    const EditorPackageInfo* const info =
        package ? packages.FindByPackage(package.Value()) : nullptr;
    auto borrowed = registry.Resolve<Texture2D>(access, texture);
    auto value = borrowed ? borrowed.Value().Get() : Result<Texture2D*>::Failure(borrowed.Error());
    if (info == nullptr || !value) {
        return {};
    }

    const TextureSource& source = value.Value()->source;
    return {.texture = texture,
            .asset = info->id,
            .shape = {.format = source.format, .width = source.sizeX, .height = source.sizeY},
            .pixels = source.bulk};
}

struct StagedPage {
    ObjectHandle texture{};
    AssetId asset{};
    BulkDataRef bulk{};
};

Result<void> WriteStaged(EditorPackageSet& packages, Span<const StagedPage> staged) noexcept {
    for (const StagedPage& page : staged) {
        auto borrowed =
            packages.Registry().ResolveForWrite<Texture2D>(packages.Access(), page.texture);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<Texture2D*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        value.Value()->source.bulk = page.bulk;
    }

    return Result<void>::Success();
}

void Unstage(EditorPackageSet& packages, Span<const StagedPage> staged) noexcept {
    for (const StagedPage& page : staged) {
        if (auto dropped = packages.UnstageBulk(page.asset, page.bulk); !dropped) {
            Log::Warning(LogEditorFont, "The unused pixels of a font page were kept ({Error})",
                         ErrorCodeName(dropped.Error()));
        }
    }
}

} // namespace font_pages_file

} // namespace

using namespace font_pages_file;

Result<void> ReadFontPages(const TransactionHistory& history, const EditorPackageSet& packages,
                           ObjectHandle font, Array<FontPageView>& out) noexcept {
    out.Clear();
    auto borrowed = history.Registry().Resolve<Font>(history.Access(), font);
    auto value = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const ObjectRefArray<Texture2D>& pages = value.Value()->prebaked.pages;
    for (usize index = 0; index < pages.Size(); ++index) {
        if (auto added = out.TryPushBack(ReadPage(history.Registry(), packages, pages[index]));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Span<const uint8>> ReadFontPagePixels(const EditorPackageSet& packages,
                                             const FontPageView& page,
                                             Array<uint8>& scratch) noexcept {
    const EditorPackageInfo* const info = packages.Find(page.asset);
    if (page.texture.IsNull() || info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadTransientBulk(page.pixels, scratch);
}

Result<void> ExportFontPage(Allocator& allocator, const EditorPackageSet& packages,
                            const FontPageView& page, StringView path) noexcept {
    // Directory는 드라이브의 루트를 잃는다("C:/x.png"가 "C:"가 된다).
    const auto folder = Path::Parent(path);
    const auto name = Path::FileName(path);
    if (!folder || !name || name.Value().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> scratch(allocator);
    const auto pixels = ReadFontPagePixels(packages, page, scratch);
    if (!pixels) {
        return Result<void>::Failure(pixels.Error());
    }

    Array<uint8> png(allocator);
    if (auto encoded = EncodeFontPage(allocator, page.shape, pixels.Value(), png); !encoded) {
        return encoded;
    }

    const auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator,
                                             folder.Value(), name.Value(), png.View());
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorFont, "'{File}' may be lost if the system stops now", path);
    }

    return Result<void>::Success();
}

Result<String> FontPageFileName(Allocator& allocator, StringView fontName, usize page,
                                StringView extension) noexcept {
    return TryFormat(allocator, "{}_Page_{}.{}", fontName, page, extension);
}

Result<void> UpdateFontPages(TransactionHistory& history, EditorPackageSet& packages,
                             Span<const FontPageView> pages,
                             Array<FontPageUpdate>&& updates) noexcept {
    if (updates.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 모두 본 뒤에 올린다.
    for (const FontPageUpdate& update : updates) {
        if (update.page >= pages.Size() || pages[update.page].texture.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const FontPageShape& shape = pages[update.page].shape;
        if (update.pixels.Size() !=
            TextureSourceBytes(shape.format, shape.width, shape.height, 1, 1, false)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Allocator& allocator = updates.GetAllocator();
    Array<StagedPage> staged(allocator);
    Array<ObjectHandle> textures(allocator);
    if (auto reserved = staged.TryReserve(updates.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = textures.TryReserve(updates.Size()); !reserved) {
        return reserved;
    }

    for (FontPageUpdate& update : updates) {
        const FontPageView& page = pages[update.page];
        auto bulk = packages.StageBulk(page.asset, Move(update.pixels));
        if (!bulk) {
            Unstage(packages, staged.View());
            return Result<void>::Failure(bulk.Error());
        }

        (void)staged.TryPushBack({page.texture, page.asset, bulk.Value()});
        (void)textures.TryPushBack(page.texture);
    }

    bool reverted = false;
    auto edited = EditRecorded(history, packages, UpdateTitle, textures.View(),
                               RecordedWrite::CreateLambda([&packages, &staged]() noexcept {
                                   return WriteStaged(packages, staged.View());
                               }),
                               &reverted);
    // 되돌리지 못한 편집은 새 화소를 아직 가리킨다.
    if (!edited && reverted) {
        Unstage(packages, staged.View());
    }

    return edited;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
