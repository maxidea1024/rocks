#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetMemoryRow.h"

#include "EditorTextureLog.h"
#include "TextureBytesText.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr StringView MemoryRowTag = "MemoryWarning";
constexpr TextLiteral MemoryRowName = Loc("TextureEditor.Details.MemoryWarning", "Memory Warning");
constexpr TextLiteral MemoryRowText =
    Loc("TextureEditor.Details.MemoryWarningText", "Large render target: {Size} of GPU memory");

Text MemoryRowTextOf(uint64 bytes) noexcept {
    return Text::Format(Text(MemoryRowText), {{"Size", TextureBytesText(bytes)}});
}

} // namespace

bool WarnsRenderTargetMemory(const RenderTargetTextureDesc& desc) noexcept {
    return desc.sizeX > RenderTargetWarnSide || desc.sizeY > RenderTargetWarnSide;
}

Result<void> RenderTargetMemoryRow::Add(InspectorLayoutBuilder& layout,
                                        StringView category) noexcept {
    if (layout.Targets().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    registry_ = &layout.Registry();
    target_ = layout.Targets()[0];
    rowUi_ = layout.RowUi();
    label_ = {};
    shownBytes_ = 0;

    InspectorCustomRow row;
    row.tag = MemoryRowTag;
    row.name = Text(MemoryRowName);
    row.filterText = Text(MemoryRowName);
    row.visible = Delegate<bool()>::CreateRaw(this, &RenderTargetMemoryRow::Update);
    row.makeWholeRow = InspectorRowFactory::CreateRaw(this, &RenderTargetMemoryRow::Make);
    return layout.AddCustomRow(category, Move(row));
}

uint64 RenderTargetMemoryRow::WarnedBytes() const noexcept {
    if (registry_ == nullptr) {
        return 0;
    }

    const ObjectAccessContext access = registry_->OwnerAccess();
    TextureDimension dimension = TextureDimension::Texture2D;
    auto type = registry_->AcquireType(access, target_);
    if (!type || !RenderTargetDimensionOf(type.Value(), dimension)) {
        return 0;
    }

    auto borrowed = registry_->Resolve<RenderTargetTexture>(access, target_);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<RenderTargetTexture*>::Failure(borrowed.Error());
    if (!value) {
        return 0;
    }

    const RenderTargetTextureDesc desc = ReadRenderTargetDesc(*value.Value(), dimension);
    return WarnsRenderTargetMemory(desc) ? RenderTargetBytes(desc) : 0;
}

bool RenderTargetMemoryRow::Update() noexcept {
    const uint64 bytes = WarnedBytes();
    const SharedPtr<ui::TextLabel> label = label_.Lock();
    if (label && bytes != 0 && bytes != shownBytes_) {
        if (auto bound =
                ui::BindPlainLabel(*label, rowUi_.shaper, MemoryRowTextOf(bytes), rowUi_.fontSize);
            bound) {
            shownBytes_ = bytes;
        } else {
            Log::Warning(LogEditorTexture,
                         "The render target memory warning could not be updated ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    return bytes != 0;
}

Result<SharedPtr<ui::Element>> RenderTargetMemoryRow::Make(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const uint64 bytes = WarnedBytes();
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, MemoryRowTextOf(bytes), rowUi_.fontSize);
    if (!label) {
        return Made::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    if (auto trimmed =
            ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
        !trimmed) {
        return Made::Failure(trimmed.Error());
    }

    label_ = WeakPtr<ui::TextLabel>(label.Value());
    shownBytes_ = bytes;
    return Made::Success(SharedPtr<ui::Element>(label.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
