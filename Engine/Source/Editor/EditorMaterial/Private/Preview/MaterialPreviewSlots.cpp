#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPreviewSlots.h"

#include "MaterialPreview.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Localization/Loc.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>
#include <World/World.h>

// 미리보기 메시의 슬롯 고르기다(Docs/Design/MaterialEditor 12.5절 MED35).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialPreviewAllSlotsLabel =
    Loc("MaterialEditor.Preview.AllSlots", "All Slots");
constexpr TextLiteral MaterialPreviewAllSlotsToolTip =
    Loc("MaterialEditor.Preview.AllSlotsToolTip", "Apply the preview material to all slots.");
constexpr TextLiteral MaterialPreviewNoSlotsLabel =
    Loc("MaterialEditor.Preview.NoSlots", "None",
        {.note = "A menu entry that turns off every material slot of the preview mesh."});
constexpr TextLiteral MaterialPreviewNoSlotsToolTip =
    Loc("MaterialEditor.Preview.NoSlotsToolTip", "Apply the preview material to no slots.");
constexpr TextLiteral MaterialPreviewSlotLabel =
    Loc("MaterialEditor.Preview.Slot", "{Index}: {Name}",
        {.note = "A material slot of the preview mesh: its number and its name."});
constexpr TextLiteral MaterialPreviewUnnamedSlotLabel =
    Loc("MaterialEditor.Preview.UnnamedSlot", "{Index}",
        {.note = "A material slot of the preview mesh without a name: its number."});
// 슬롯 그림의 크기와 그 안 종류 아이콘의 크기, 모서리, 체크 상자까지의 틈이다(UE 40×40).
constexpr Vec2 PreviewSlotPictureSize{40.0f, 40.0f};
constexpr Vec2 PreviewSlotIconSize{24.0f, 24.0f};
constexpr float PreviewSlotPictureRadius = 4.0f;
constexpr float PreviewSlotPictureGap = 8.0f;
constexpr ui::VectorImageKey PreviewSlotIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Material");

using PreviewRef = WeakPtr<MaterialPreview>;

AssetId SlotMaterialAsset(ObjectRegistry& registry, ObjectHandle material) noexcept {
    if (material.IsNull()) {
        return EngineDefaultSurfaceMaterialId;
    }

    auto borrowed = registry.Resolve<MaterialBase>(registry.OwnerAccess(), material);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<MaterialBase*>::Failure(borrowed.Error());
    return value ? value.Value()->Id() : EngineDefaultSurfaceMaterialId;
}

Result<void> ReadSlots(ObjectRegistry& registry, ObjectHandle object,
                       Array<MaterialPreviewSlot>& out) noexcept {
    auto borrowed = registry.Resolve<StaticMesh>(registry.OwnerAccess(), object);
    auto mesh = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    const auto& sources = mesh.Value()->materialSlots;
    for (usize index = 0; index < sources.Size(); ++index) {
        const MeshMaterialSlot& source = sources[index];
        MaterialPreviewSlot slot(out.GetAllocator());
        slot.material = SlotMaterialAsset(registry, source.material.Handle());
        if (!source.slotName.IsNone() && registry.Names() != nullptr) {
            auto name = registry.Names()->Acquire(source.slotName);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto copied = slot.name.TryAssign(name.Value().View()); !copied) {
                return copied;
            }
        }

        if (auto added = out.TryPushBack(Move(slot)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

ui::MenuAction AllSlotsAction(const PreviewRef& preview, bool isShown,
                              const TextLiteral& toolTip) noexcept {
    ui::MenuAction action;
    action.toolTip = Text(toolTip);
    action.keepsMenuOpen = true;
    action.execute = Delegate<void()>::CreateLambda([preview, isShown]() noexcept {
        if (const SharedPtr<MaterialPreview> shown = preview.Lock()) {
            shown->ShowAllSlots(isShown);
        }
    });
    return action;
}

// 슬롯의 원래 머티리얼 그림이다.
Result<SharedPtr<ui::Element>> MakeSlotPicture(Allocator& allocator, AssetThumbnailService* service,
                                               AssetId material) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto picture = SharedPtr<AssetThumbnail>::TryMake(allocator, allocator, service);
    auto back = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!picture || !back) {
        return Made::Failure(!picture ? picture.Error() : back.Error());
    }

    back.Value()->SetDesiredSize(PreviewSlotPictureSize);
    back.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = back.Value()->SetStyleBrush(
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, PreviewSlotPictureRadius));
    if (built) {
        built = back.Value()->TryAddChild(picture.Value());
    }

    if (built) {
        built =
            picture.Value()->Show({.asset = material,
                                   .icon = ui::StyleBrush::Svg(PreviewSlotIcon, PreviewSlotIconSize,
                                                               ui::ThemeSlot::AccentGreen)});
    }

    return built ? Made::Success(SharedPtr<ui::Element>(back.Value()))
                 : Made::Failure(built.Error());
}

Result<void> AddSlotRow(ui::MenuBuilder& menu, Allocator& allocator,
                        const SharedPtr<MaterialPreview>& preview, usize index,
                        const MaterialPreviewSlot& slot) noexcept {
    const uint64 number = index;
    const Text label =
        slot.name.IsEmpty()
            ? Text::Format(Text(MaterialPreviewUnnamedSlotLabel), {{"Index", number}})
            : Text::Format(Text(MaterialPreviewSlotLabel),
                           {{"Index", number}, {"Name", Text::FromValue(slot.name.View())}});
    auto picture = MakeSlotPicture(allocator, preview->Thumbnails(), slot.material);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto text = ui::MakePlainLabel(allocator, preview->Shaper(), label, ui::NormalFontSize);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!picture || !check || !text || !row) {
        return Result<void>::Failure(!picture ? picture.Error()
                                     : !check ? check.Error()
                                     : !text  ? text.Error()
                                              : row.Error());
    }

    if (auto labelled = check.Value()->AddLabel(text.Value()); !labelled) {
        return labelled;
    }

    const PreviewRef weak(preview);
    check.Value()->BindState(Delegate<ui::CheckState()>::CreateLambda([weak, index]() noexcept {
        const SharedPtr<MaterialPreview> shown = weak.Lock();
        return shown && shown->IsSlotShown(index) ? ui::CheckState::Checked
                                                  : ui::CheckState::Unchecked;
    }));
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([weak, index](ui::CheckState state) noexcept {
            if (const SharedPtr<MaterialPreview> shown = weak.Lock()) {
                shown->ShowSlot(index, state == ui::CheckState::Checked);
            }
        }));
    const ui::StackPanel::SlotArgs slots[] = {
        {.align = ui::StackAlignment::Center, .content = picture.Value()},
        {.align = ui::StackAlignment::Center, .content = SharedPtr<ui::Element>(check.Value())}};
    if (auto built = row.Value()->Construct({.slots = slots}); !built) {
        return built;
    }

    if (auto spaced = row.Value()->SetSpacing(PreviewSlotPictureGap); !spaced) {
        return spaced;
    }

    menu.AddWidget(Text(), SharedPtr<ui::Element>(row.Value()));
    return Result<void>::Success();
}

} // namespace

Result<void> ReadMaterialPreviewSlots(World& world, ObjectHandle component,
                                      Array<MaterialPreviewSlot>& out) noexcept {
    out.Clear();
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    const AssetLease* lease =
        loader != nullptr ? loader->FindLease(component, ComponentMeshAssetSlot) : nullptr;
    if (lease == nullptr || loader->Manager() == nullptr) {
        return Result<void>::Success();
    }

    AssetManager& manager = *loader->Manager();
    Result<void> read = Result<void>::Success();
    auto opened = manager.With(*lease, [&](ObjectHandle object) noexcept {
        read = ReadSlots(manager.Registry(), object, out);
    });
    return opened ? Move(read) : Move(opened);
}

Result<void> FillMaterialPreviewSlotMenu(ui::MenuBuilder& menu, Allocator& allocator,
                                         const SharedPtr<MaterialPreview>& preview) noexcept {
    const PreviewRef weak(preview);
    menu.AddEntry(Text(MaterialPreviewAllSlotsLabel),
                  AllSlotsAction(weak, true, MaterialPreviewAllSlotsToolTip));
    menu.AddEntry(Text(MaterialPreviewNoSlotsLabel),
                  AllSlotsAction(weak, false, MaterialPreviewNoSlotsToolTip));
    menu.AddSeparator();
    Array<MaterialPreviewSlot> slots(allocator);
    if (auto read = preview->ReadSlots(slots); !read) {
        return read;
    }

    for (usize index = 0; index < slots.Size() && index < ComponentMaterialSlotCount; ++index) {
        if (auto added = AddSlotRow(menu, allocator, preview, index, slots[index]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
