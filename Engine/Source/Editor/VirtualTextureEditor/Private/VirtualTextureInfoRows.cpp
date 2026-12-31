#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureEditorLog.h"
#include "VirtualTextureInfo.h"
#include "VirtualTextureInfoRows.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Renderer/RuntimeVirtualTextureLayout.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

namespace rocks::editor {

namespace {

using InfoElement = Result<SharedPtr<ui::Element>>;

struct InfoRowDesc {
    VirtualTextureInfoRow row;
    StringView tag;
    StringView category;
    TextLiteral name;
    TextLiteral toolTip;
    bool advanced = false;
    bool afterFields = true;
};

constexpr InfoRowDesc InfoRows[] = {
    {.row = VirtualTextureInfoRow::Size,
     .tag = "VirtualTextureSize",
     .category = "Size",
     .name = Loc("VirtualTextureEditor.Info.Size", "Virtual Texture Size"),
     .toolTip = Loc("VirtualTextureEditor.Info.SizeTip",
                    "Texels along the longest side of the volume. The shorter side follows the "
                    "aspect ratio of the volume.")},
    {.row = VirtualTextureInfoRow::PageTableSize,
     .tag = "PageTableSize",
     .category = "Size",
     .name = Loc("VirtualTextureEditor.Info.PageTableSize", "Page Table Size"),
     .toolTip = Loc("VirtualTextureEditor.Info.PageTableSizeTip",
                    "Entries along the longest side of the page table, and its memory. Each entry "
                    "points to one tile. The page table is not part of the pool.")},
    {.row = VirtualTextureInfoRow::Layers,
     .tag = "Layers",
     .category = "Layout",
     .name = Loc("VirtualTextureEditor.Info.Layers", "Layers"),
     .toolTip = Loc("VirtualTextureEditor.Info.LayersTip",
                    "Texture formats of the layers on the device the editor is using. Other "
                    "devices may use different formats.")},
    {.row = VirtualTextureInfoRow::Memory,
     .tag = "Memory",
     .category = "Layout",
     .name = Loc("VirtualTextureEditor.Info.Memory", "Memory When Fully Resident"),
     .toolTip = Loc("VirtualTextureEditor.Info.MemoryTip",
                    "Memory for every tile of every level of a square volume. The tiles that are "
                    "in use share a pool, so the actual memory never exceeds the size of the "
                    "pool.")},
    // 고치는 행 앞에 온다(UE와 같다).
    {.row = VirtualTextureInfoRow::CurrentPriority,
     .tag = "CurrentPriority",
     .category = "Performance",
     .name = Loc("VirtualTextureEditor.Info.CurrentPriority", "Current Priority"),
     .toolTip = Loc("VirtualTextureEditor.Info.CurrentPriorityTip",
                    "Priority of this texture when several virtual textures wait for tiles. It "
                    "follows the content unless a custom priority is set."),
     .advanced = true,
     .afterFields = false},
};
static_assert(sizeof(InfoRows) / sizeof(InfoRows[0]) == VirtualTextureInfoRowCount);

} // namespace

VirtualTextureInfoRows::VirtualTextureInfoRows(const InspectorLayoutBuilder& layout,
                                               const SharedPtr<FindDevice>& findDevice) noexcept
    : registry_(layout.Registry()), target_(layout.Targets()[0]), rowUi_(layout.RowUi()),
      findDevice_(findDevice) {
}

Result<void> VirtualTextureInfoRows::Add(InspectorLayoutBuilder& layout) noexcept {
    const SharedPtr<VirtualTextureInfoRows> self = SharedFromThis();
    for (const InfoRowDesc& desc : InfoRows) {
        InspectorCustomRow row;
        row.tag = desc.tag;
        row.name = Text(desc.name);
        row.filterText = Text(desc.name);
        row.toolTip = Text(desc.toolTip);
        row.advanced = desc.advanced;
        row.afterFields = desc.afterFields;
        row.visible = Delegate<bool()>::CreateLambda(
            [self, kind = desc.row]() noexcept { return self->Update(kind); });
        row.makeValue = InspectorRowFactory::CreateLambda(
            [self, kind = desc.row](Allocator& allocator) noexcept {
                return self->Make(kind, allocator);
            });
        if (auto added = layout.AddCustomRow(desc.category, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Text> VirtualTextureInfoRows::ValueOf(VirtualTextureInfoRow row) const noexcept {
    const auto values = ReadValues();
    return values ? TextOf(row, values.Value()) : Result<Text>::Failure(values.Error());
}

Result<RuntimeVirtualTextureValues> VirtualTextureInfoRows::ReadValues() const noexcept {
    using ReadResult = Result<RuntimeVirtualTextureValues>;
    auto borrowed = registry_.Resolve<RuntimeVirtualTexture>(registry_.OwnerAccess(), target_);
    auto texture = borrowed ? borrowed.Value().Get()
                            : Result<RuntimeVirtualTexture*>::Failure(borrowed.Error());
    if (!texture) {
        return ReadResult::Failure(texture.Error());
    }

    const RuntimeVirtualTextureValues values = texture.Value()->Values();
    return CheckRuntimeVirtualTexture(values) == RuntimeVirtualTextureIssue::None
               ? ReadResult::Success(values)
               : ReadResult::Failure(ErrorCode::InvalidArgument);
}

Result<Text>
VirtualTextureInfoRows::TextOf(VirtualTextureInfoRow row,
                               const RuntimeVirtualTextureValues& values) const noexcept {
    switch (row) {
    case VirtualTextureInfoRow::Size:
        return Result<Text>::Success(VirtualTextureSizeText(values));
    case VirtualTextureInfoRow::PageTableSize:
        return Result<Text>::Success(VirtualTexturePageTableText(values));
    case VirtualTextureInfoRow::CurrentPriority:
        return VirtualTexturePriorityText(values);
    default:
        break;
    }

    const graphics::Device* const device = Device();
    if (device == nullptr) {
        return Result<Text>::Failure(ErrorCode::NotFound);
    }

    const render::RuntimeVirtualTextureLayout layout =
        render::ChooseRuntimeVirtualTextureLayout(*device, values);
    return row == VirtualTextureInfoRow::Layers
               ? VirtualTextureLayersText(layout)
               : Result<Text>::Success(VirtualTextureMemoryText(values, layout));
}

const graphics::Device* VirtualTextureInfoRows::Device() const noexcept {
    return findDevice_ && findDevice_->IsBound() ? findDevice_->Execute() : nullptr;
}

bool VirtualTextureInfoRows::Update(VirtualTextureInfoRow row) noexcept {
    const auto values = ReadValues();
    const bool needsDevice =
        row == VirtualTextureInfoRow::Layers || row == VirtualTextureInfoRow::Memory;
    if (!values || (needsDevice && Device() == nullptr)) {
        return false;
    }

    Shown& shown = shown_[static_cast<usize>(row)];
    const SharedPtr<ui::TextLabel> label = shown.label.Lock();
    // 화면에 없는 행은 글을 만들지 않는다. 칸을 만들 때 지금 값으로 적는다.
    if (!label || values.Value() == shown.values) {
        return true;
    }

    auto text = TextOf(row, values.Value());
    auto bound = text ? ui::BindPlainLabel(*label, rowUi_.shaper, text.Value(), rowUi_.fontSize)
                      : Result<void>::Failure(text.Error());
    if (!bound) {
        Log::Warning(LogVirtualTextureEditor,
                     "A details row of the virtual texture could not be updated: {Error}",
                     ErrorCodeName(bound.Error()));
        return true;
    }

    shown.values = values.Value();
    return true;
}

InfoElement VirtualTextureInfoRows::Make(VirtualTextureInfoRow row, Allocator& allocator) noexcept {
    const auto values = ReadValues();
    if (!values) {
        return InfoElement::Failure(values.Error());
    }

    auto text = TextOf(row, values.Value());
    if (!text) {
        return InfoElement::Failure(text.Error());
    }

    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, text.Value(), rowUi_.fontSize);
    if (!label) {
        return InfoElement::Failure(label.Error());
    }

    if (auto trimmed =
            ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
        !trimmed) {
        return InfoElement::Failure(trimmed.Error());
    }

    Shown& shown = shown_[static_cast<usize>(row)];
    shown.label = WeakPtr<ui::TextLabel>(label.Value());
    shown.values = values.Value();
    return InfoElement::Success(SharedPtr<ui::Element>(label.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
