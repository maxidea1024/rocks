#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureDetailsLayout.h"

#include "EditorTextureLog.h"
#include "TexturePreviewPanel.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 세부의 정보 행이다(Docs/Design/TextureEditor.ko.md 3장 4).
namespace rocks::editor {

namespace {

constexpr StringView TextureInfoCategory = "Texture Info";
constexpr TextLiteral TextureInfoCategoryText =
    Loc("TextureEditor.Details.TextureInfo", "Texture Info");
constexpr TextLiteral TextureCompilingText = Loc("TextureEditor.Details.Compiling", "Compiling");
constexpr TextLiteral TextureUnknownText = Loc("TextureEditor.Details.Unknown", "Unknown");
constexpr TextLiteral TextureSizeText = Loc("TextureEditor.Details.Size", "{Width} × {Height}");
constexpr TextLiteral TextureSlicedSizeText =
    Loc("TextureEditor.Details.SlicedSize", "{Width} × {Height} × {Slices}");
constexpr TextLiteral TextureKilobytesText = Loc("TextureEditor.Details.Kilobytes", "{Size} KB");
constexpr TextLiteral TextureMegabytesText =
    Loc("TextureEditor.Details.Megabytes", "{Whole}.{Tenth} MB");

constexpr uint64 BytesPerKilobyte = 1024;
constexpr uint64 BytesPerMegabyte = BytesPerKilobyte * 1024;
constexpr uint64 TenthsPerUnit = 10;

struct TextureInfoRow {
    TextureDetailsLayout::Row row;
    StringView tag;
    TextLiteral name;
};

constexpr TextureInfoRow TextureInfoRows[] = {
    {TextureDetailsLayout::Row::ImportedSize, "ImportedSize",
     Loc("TextureEditor.Details.ImportedSize", "Imported Size")},
    {TextureDetailsLayout::Row::DisplayedSize, "DisplayedSize",
     Loc("TextureEditor.Details.DisplayedSize", "Displayed Size")},
    {TextureDetailsLayout::Row::Format, "Format", Loc("TextureEditor.Details.Format", "Format")},
    {TextureDetailsLayout::Row::Mips, "Mips", Loc("TextureEditor.Details.Mips", "Number of Mips")},
    {TextureDetailsLayout::Row::ResourceSize, "ResourceSize",
     Loc("TextureEditor.Details.ResourceSize", "Resource Size")},
    {TextureDetailsLayout::Row::SourceFormat, "SourceFormat",
     Loc("TextureEditor.Details.SourceFormat", "Source Format")},
};

StringView SourceFormatName(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
        return "G8";
    case TextureSourceFormat::GA8:
        return "GA8";
    case TextureSourceFormat::G16:
        return "G16";
    case TextureSourceFormat::GA16:
        return "GA16";
    case TextureSourceFormat::RGBA8:
        return "RGBA8";
    case TextureSourceFormat::RGBA16:
        return "RGBA16";
    case TextureSourceFormat::RGBA16F:
        return "RGBA16F";
    case TextureSourceFormat::RGBA32F:
        return "RGBA32F";
    case TextureSourceFormat::R16F:
        return "R16F";
    case TextureSourceFormat::R32F:
        return "R32F";
    case TextureSourceFormat::Invalid:
        break;
    }

    return {};
}

Text SizeText(uint32 width, uint32 height, uint32 slices) noexcept {
    // 크기는 네 자리에서도 자리 구분 쉼표 없이 읽는다(1024 × 1024).
    if (slices > 1) {
        return Text::Format(Text(TextureSlicedSizeText), {{"Width", Text::Integer(width)},
                                                          {"Height", Text::Integer(height)},
                                                          {"Slices", Text::Integer(slices)}});
    }

    return Text::Format(Text(TextureSizeText),
                        {{"Width", Text::Integer(width)}, {"Height", Text::Integer(height)}});
}

Text BytesText(uint64 bytes) noexcept {
    if (bytes < BytesPerMegabyte) {
        const uint64 kilobytes = (bytes + BytesPerKilobyte - 1) / BytesPerKilobyte;
        return Text::Format(Text(TextureKilobytesText),
                            {{"Size", Text::Integer(static_cast<int64>(kilobytes))}});
    }

    const uint64 tenths = (bytes * TenthsPerUnit + BytesPerMegabyte / 2) / BytesPerMegabyte;
    return Text::Format(Text(TextureMegabytesText),
                        {{"Whole", Text::Integer(static_cast<int64>(tenths / TenthsPerUnit))},
                         {"Tenth", Text::Integer(static_cast<int64>(tenths % TenthsPerUnit))}});
}

// 올라간 mip의 GPU 바이트다.
uint64 ResidentBytes(const TextureRenderInfo& info) noexcept {
    const uint32 base = info.baseMip;
    const uint32 mips = info.mips > base ? info.mips - base : 0;
    return graphics::MipChainBytes(info.format, graphics::MipExtent(info.width, base),
                                   graphics::MipExtent(info.height, base),
                                   graphics::MipExtent(info.depth, base), mips) *
           math::Max(info.slices, 1u);
}

} // namespace

InspectorInstanceLayout TextureDetailsLayout::MakeLayout() noexcept {
    return {.type = ObjectTypeIdOf<Texture>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &TextureDetailsLayout::Customize)};
}

Text TextureDetailsLayout::ValueOf(Row row) const noexcept {
    if (row == Row::ImportedSize || row == Row::SourceFormat) {
        const StringView format = SourceFormatName(sourceFormat_);
        if (format.IsEmpty()) {
            return Text(TextureUnknownText);
        }

        return row == Row::SourceFormat ? Text::FromValue(format)
                                        : SizeText(sourceWidth_, sourceHeight_, sourceSlices_);
    }

    const TextureRenderInfo* info = panel_ != nullptr ? panel_->Info() : nullptr;
    if (info == nullptr) {
        // 실패·셸 밖이면 기다려도 오지 않는다.
        const bool isPending =
            panel_ != nullptr && panel_->Status() == TexturePreviewStatus::Compiling;
        return Text(isPending ? TextureCompilingText : TextureUnknownText);
    }

    switch (row) {
    case Row::DisplayedSize:
        return SizeText(info->width, info->height, TextureViewSliceCount(*info));
    case Row::Format:
        return Text::FromValue(graphics::PixelFormatName(info->format));
    case Row::Mips:
        return Text::Integer(info->mips);
    default:
        return BytesText(ResidentBytes(*info));
    }
}

void TextureDetailsLayout::ReadSource(InspectorLayoutBuilder& layout) noexcept {
    sourceFormat_ = TextureSourceFormat::Invalid;
    if (layout.Targets().IsEmpty()) {
        return;
    }

    auto borrowed = layout.Registry().Resolve<Texture>(layout.Access(), layout.Targets()[0]);
    auto texture = borrowed ? borrowed.Value().Get() : Result<Texture*>::Failure(borrowed.Error());
    if (!texture) {
        Log::Warning(LogEditorTexture, "The texture details could not read the texture ({Error})",
                     ErrorCodeName(texture.Error()));
        return;
    }

    const TextureSource& source = texture.Value()->source;
    sourceFormat_ = source.format;
    sourceWidth_ = source.sizeX;
    sourceHeight_ = source.sizeY;
    sourceSlices_ = source.numSlices;
}

Result<void> TextureDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    ReadSource(layout);
    if (auto edited = layout.EditCategory(TextureInfoCategory, InspectorCategoryPriority::Important,
                                          Text(TextureInfoCategoryText));
        !edited) {
        return edited;
    }

    const TextureDetailsLayout* self = this;
    for (const TextureInfoRow& info : TextureInfoRows) {
        InspectorCustomRow row;
        row.tag = info.tag;
        row.name = Text(info.name);
        row.filterText = Text(info.name);
        const Row kind = info.row;
        row.makeValue = InspectorRowFactory::CreateLambda(
            [self, kind](Allocator& allocator) noexcept -> Result<SharedPtr<ui::Element>> {
                auto label = ui::MakePlainLabel(allocator, self->rowUi_.shaper, self->ValueOf(kind),
                                                self->rowUi_.fontSize);
                return label ? Result<SharedPtr<ui::Element>>::Success(
                                   SharedPtr<ui::Element>(label.Value()))
                             : Result<SharedPtr<ui::Element>>::Failure(label.Error());
            });
        if (auto added = layout.AddCustomRow(TextureInfoCategory, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
