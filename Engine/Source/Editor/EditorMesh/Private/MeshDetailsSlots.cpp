#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"

#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <MeshTools/MeshSectionEditing.h>

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetTextResolver.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Brush.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextOverflow.h>

namespace rocks::editor {

namespace {

// 범주·머리 행이다(UE P 2910–2961행, S 2732행).
constexpr StringView MaterialSlotsCategory = "Material Slots";
constexpr TextLiteral MaterialSlotsCategoryText =
    Loc("MeshEditor.Details.MaterialSlots.Category", "Material Slots");
constexpr TextLiteral MaterialSlotsNameText =
    Loc("MeshEditor.Details.MaterialSlots.Name", "Material Slots");
constexpr TextLiteral SkeletalAddFilterText =
    Loc("MeshEditor.Details.MaterialSlots.SkeletalFilter", "Materials Operation Add Material Slot");
constexpr TextLiteral StaticAddFilterText =
    Loc("MeshEditor.Details.MaterialSlots.StaticFilter", "Add Material Slot");
constexpr TextLiteral MaterialSlotCountText =
    Loc("MeshEditor.Details.MaterialSlots.Count",
        "{Count} {Count, plural, one {Material Slot} other {Material Slots}}");
constexpr TextLiteral AddMaterialSlotText =
    Loc("MeshEditor.Details.MaterialSlots.Add", "Add Material Slot");
constexpr TextLiteral AddMaterialSlotToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.AddToolTip",
        "Add Material Slot at the end of the Material slot array. Those Material slots can be used "
        "to override a LODs section, (not the base LOD)");
// 슬롯 행이다(UE ML 133행·669행, PCH 2039행 SMaterialSlotWidget, P 5222행·5327행).
constexpr TextLiteral ElementNameText =
    Loc("MeshEditor.Details.MaterialSlots.Element", "Element {Index}");
constexpr TextLiteral NoMaterialsText =
    Loc("MeshEditor.Details.MaterialSlots.None", "No Materials");
constexpr TextLiteral SlotLabelText = Loc("MeshEditor.Details.MaterialSlots.Slot", "Slot");
constexpr TextLiteral DeleteSlotToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.DeleteToolTip", "Delete this material slot");
constexpr TextLiteral ImportedNameToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.ImportedName", "Original Imported Material Name: {Name}");
constexpr TextLiteral NoneNameText = Loc("MeshEditor.Details.MaterialSlots.NoneName", "None");
constexpr TextLiteral OverlayMaterialText =
    Loc("MeshEditor.Details.MaterialSlots.Overlay", "Overlay Material");
constexpr TextLiteral DeleteWarningText =
    Loc("MeshEditor.Details.MaterialSlots.DeleteWarning",
        "WARNING - Deleting a material slot can break the game play blueprint or the game play "
        "code. All indexes after the delete slot will change");

// 슬롯 이름 칸 최소 폭이다(UE SMaterialSlotWidget MinDesiredWidth 160 — PCH).
constexpr float SlotNameMinWidth = 160.0f;
// 행 안 작은 아이콘 단추의 아이콘 크기다(Inspector 값 칸 아이콘과 같다).
constexpr Vec2 SlotIconSize{12, 12};
// 줄 안 칸 사이 여백이다.
constexpr float SlotLineGap = 4.0f;
// 텍스처 메뉴 단추 뒤 여백이다(UE ML 218행 — 뒤 3, 다음 칸 앞 3).
constexpr float TexturesGap = 6.0f;

// 복사 JSON 키다(필드 도구 이름 — 8.3절 9).
constexpr StringView SlotNameKey = "slotName";
constexpr StringView ImportedNameKey = "importedSlotName";
constexpr StringView MaterialKey = "material";
constexpr StringView OverlayKey = "overlayMaterial";

// 테두리 없는 아이콘 단추다(UE HoverHintOnly·SimpleButton — 아이콘만, name은 접근성 이름).
Result<SharedPtr<ui::Button>> MakeSlotIconButton(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 ui::VectorImageKey icon, const Text& name,
                                                 const Text& toolTip,
                                                 Delegate<void()>&& onClicked) noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!button || !image) {
        return Result<SharedPtr<ui::Button>>::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(SlotIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, SlotIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = button.Value()->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    if (!built) {
        return Result<SharedPtr<ui::Button>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Button>>::Success(button.Value());
}

Result<SharedPtr<ui::StackPanel>> MakeLine(Allocator& allocator,
                                           ui::StackDirection direction) noexcept {
    return SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, direction);
}

// 논리 경로의 마지막 구성 요소다(에셋 이름).
StringView LeafOf(StringView path) noexcept {
    usize start = 0;
    for (usize at = 0; at < path.ByteCount(); ++at) {
        if (path.Data()[at] == '/') {
            start = at + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

// 원소 index의 참조 멤버를 target으로 쓴다(같으면 거짓).
template <class T>
Result<bool> WriteElementReference(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle owner, StructRefArray<MeshMaterialSlot>& slots,
                                   usize index, ObjectRef<T>& field, ObjectHandle target) noexcept {
    if (field.Handle() == target) {
        return Result<bool>::Success(false);
    }

    if (auto set = registry.SetElementReference(access, owner, slots, index, field, target); !set) {
        return Result<bool>::Failure(set.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace

// ---- 행 ----

// 행 delegate는 이 객체를 약하게 잡는다: 격자가 행 요소를 이 객체보다 오래 쥘 수 있다(닫는 창의
// 이름 칸은 초점을 잃을 때 확정한다). 반환값이 있는 delegate는 대상이 없어도 불릴 수 있어 람다가
// 직접 Lock한다.
Result<void> MeshDetailsLayout::AddRows(InspectorLayoutBuilder& layout) noexcept {
    const SharedPtr<MeshDetailsLayout> self = SharedFromThis();
    if (!self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const WeakPtr<MeshDetailsLayout> weak = self;
    if (auto edited =
            layout.EditCategory(MaterialSlotsCategory, InspectorCategoryPriority::Important,
                                Text(MaterialSlotsCategoryText));
        !edited) {
        return edited;
    }

    // 머리 행(UE RowTag "MaterialSlots" — 이름 칸 기본, 값 칸은 수 글 + 더하기 단추).
    InspectorCustomRow header;
    header.tag = "MaterialSlots";
    header.name = Text(MaterialSlotsNameText);
    header.filterText =
        Text(kind_ == MeshEditorKind::Skeletal ? SkeletalAddFilterText : StaticAddFilterText);
    header.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeHeaderValue(allocator, layout->rowUi_)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    header.copy = Delegate<void()>::CreateLambda([weak]() noexcept {
        if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
            layout->CopyList();
        }
    });
    header.canCopy = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->shape_.slots > 0;
    });
    header.paste = Delegate<void()>::CreateLambda([weak]() noexcept {
        if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
            layout->PasteList();
        }
    });
    if (auto added = layout.AddCustomRow(MaterialSlotsCategory, Move(header)); !added) {
        return added;
    }

    if (shape_.slots == 0) {
        InspectorCustomRow none;
        none.tag = "NoMaterials";
        none.name = Text(NoMaterialsText);
        none.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeNoMaterials(allocator, layout->rowUi_)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        return layout.AddCustomRow(MaterialSlotsCategory, Move(none));
    }

    for (uint32 slot = 0; slot < shape_.slots; ++slot) {
        StringBuilder<> tag(allocator_);
        if (auto written = tag.TryAppendFormat("Element{}", slot); !written) {
            return written;
        }

        Text name = ElementNameText.Format({{"Index", slot}});
        InspectorCustomRow row;
        row.tag = tag.View();
        row.filterText = name.Clone();
        row.name = Move(name);
        row.makeName =
            InspectorRowFactory::CreateLambda([weak, slot](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeSlotName(allocator, slot,
                                                     ElementNameText.Format({{"Index", slot}}))
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, slot](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeSlotValue(allocator, layout->rowUi_, slot)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        row.copy = Delegate<void()>::CreateLambda([weak, slot]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CopySlot(slot);
            }
        });
        row.paste = Delegate<void()>::CreateLambda([weak, slot]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->PasteSlot(slot);
            }
        });
        // 되돌리기는 늘 보인다(UE ML 264행 GetResetToBaseVisibility — 8.3절 3 표).
        row.reset = Delegate<void()>::CreateLambda([weak, slot]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->ResetSlot(slot);
            }
        });
        if (auto added = layout.AddCustomRow(MaterialSlotsCategory, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeHeaderValue(Allocator& allocator, const InspectorRowUi& ui) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto line = MakeLine(allocator, ui::StackDirection::Horizontal);
    auto count = ui::MakePlainLabel(
        allocator, ui.shaper, MaterialSlotCountText.Format({{"Count", shape_.slots}}), ui.fontSize);
    auto add =
        MakeSlotIconButton(allocator, ui.shaper, ui::icons::PlusCircle, Text(AddMaterialSlotText),
                           Text(AddMaterialSlotToolTipText),
                           Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                               if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                   layout->AddSlot();
                               }
                           }));
    auto marker = ui::MakeEllipsisMarker(allocator, ui.shaper, ui.fontSize);
    if (!line || !count || !add || !marker) {
        return ElementResult::Failure(!line    ? line.Error()
                                      : !count ? count.Error()
                                      : !add   ? add.Error()
                                               : marker.Error());
    }

    // 값 칸이 좁으면 끝을 "…"로 줄인다(배열 헤더 행의 원소 수와 같다 — 넣기 버튼과 겹치지 않게).
    count.Value()->SetEllipsisMarker(marker.Value());
    count.Value()->SetOverflow(ui::TextOverflow::End);
    ui::StackPanel& panel = *line.Value();
    auto placed = panel.TryAddSlot(
        count.Value(), {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    if (placed) {
        placed = panel.TryAddSlot(add.Value(),
                                  {.before = SlotLineGap, .alignment = ui::StackAlignment::Center});
    }

    if (!placed) {
        return ElementResult::Failure(placed.Error());
    }

    return ElementResult::Success(line.Value());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeNoMaterials(Allocator& allocator, const InspectorRowUi& ui) noexcept {
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text(NoMaterialsText), ui.fontSize);
    if (!label) {
        return Result<SharedPtr<ui::Element>>::Failure(label.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(label.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSlotValue(Allocator& allocator,
                                                                const InspectorRowUi& ui,
                                                                uint32 slot) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || slot >= slotWidgets_.Size()) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    // 지금 이름·가져온 이름이다(None은 빈 글 — 툴팁은 "None").
    NamePool* pool = document_->History().Registry().Names();
    Name slotName;
    Name importedName;
    auto read = VisitMesh(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                              if (slot >= view.slots->Size()) {
                                  return Result<bool>::Failure(ErrorCode::InvalidArgument);
                              }

                              slotName = (*view.slots)[slot].slotName;
                              importedName = (*view.slots)[slot].importedSlotName;
                              return Result<bool>::Success(false);
                          }));
    if (!read || pool == nullptr) {
        return ElementResult::Failure(!read ? read.Error() : ErrorCode::NotReady);
    }

    String nameText(allocator);
    String importedText(allocator);
    const auto nameOf = [pool](Name name, String& text) noexcept -> Result<void> {
        if (name.IsNone()) {
            return Result<void>::Success();
        }

        auto lease = pool->Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        return text.TryAssign(lease.Value().View());
    };
    if (auto named = nameOf(slotName, nameText); !named) {
        return ElementResult::Failure(named.Error());
    }

    if (auto named = nameOf(importedName, importedText); !named) {
        return ElementResult::Failure(named.Error());
    }

    // 슬롯 줄: 텍스처 메뉴 단추(UE FMaterialItemView), "Slot"·이름 칸(최소 폭 160, 채움)·지우기
    // 단추(UE SMaterialSlotWidget).
    auto slotLine = MakeLine(allocator, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text(SlotLabelText), ui.fontSize);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, ui.shaper, ui.platform,
                                                       false);
    auto remove = MakeSlotIconButton(
        allocator, ui.shaper, ui::icons::Delete, Text(DeleteSlotToolTipText),
        Text(DeleteSlotToolTipText), Delegate<void()>::CreateLambda([weak, slot]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->DeleteSlot(slot);
            }
        }));
    auto textures = MakeTexturesCombo(allocator, slot);
    if (!slotLine || !label || !box || !remove || !textures) {
        return ElementResult::Failure(!slotLine ? slotLine.Error()
                                      : !label  ? label.Error()
                                      : !box    ? box.Error()
                                      : !remove ? remove.Error()
                                                : textures.Error());
    }

    auto made = box.Value()->Initialize(nameText.View(), ui.fontSize);
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak, own = WeakPtr<ui::EditableTextBox>(box.Value()),
             slot](StringView text, ui::TextCommitReason reason) noexcept {
                // Esc는 쓰지 않는다. 같은 이름이면 쓰기 함수가 기록하지 않는다.
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (layout && reason != ui::TextCommitReason::Cleared) {
                    layout->CommitSlotName(slot, own, text);
                }
            }));
    remove.Value()->SetEnabled(CanDeleteSlot(slot));
    ui::StackPanel& slotPanel = *slotLine.Value();
    made = slotPanel.TryAddSlot(textures.Value(), {.alignment = ui::StackAlignment::Center});
    if (made) {
        made = slotPanel.TryAddSlot(
            label.Value(), {.before = TexturesGap, .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = slotPanel.TryAddSlot(box.Value(), {.rule = ui::StackSizeRule::Fill,
                                                  .minSize = SlotNameMinWidth,
                                                  .before = SlotLineGap,
                                                  .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = slotPanel.TryAddSlot(
            remove.Value(), {.before = SlotLineGap, .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        const Text shown =
            importedName.IsNone() ? Text(NoneNameText) : Text::FromValue(importedText.View());
        made = ui::SetTextToolTip(slotPanel, allocator, ui.shaper,
                                  ImportedNameToolTipText.Format({{"Name", shown}}));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 아래 줄: 슬롯 줄과 덧씌움 줄(보일 때 — 8.3절 5).
    auto content = MakeLine(allocator, ui::StackDirection::Vertical);
    if (!content) {
        return ElementResult::Failure(content.Error());
    }

    made = content.Value()->TryAddSlot(slotLine.Value(), {});
    SharedPtr<InspectorObjectEntryBox> overlay;
    if (made && IsOverlayShown(slot)) {
        auto overlayLine = MakeLine(allocator, ui::StackDirection::Horizontal);
        auto overlayLabel =
            ui::MakePlainLabel(allocator, ui.shaper, Text(OverlayMaterialText), ui.fontSize);
        auto overlayBox = InspectorObjectEntryBox::Make(
            allocator, ui,
            {.allowedType = ObjectTypeIdOf<MaterialBase>(),
             .current = Delegate<ObjectHandle()>::CreateLambda([weak, slot]() noexcept {
                 const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                 return layout ? layout->SlotMaterials(slot).overlay : ObjectHandle{};
             }),
             .onChanged = Delegate<void(ObjectHandle)>::CreateLambda(
                 [weak, slot](ObjectHandle material) noexcept {
                     if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                         layout->SetSlotOverlay(slot, material);
                     }
                 }),
             .allowClear = true});
        if (!overlayLine || !overlayLabel || !overlayBox) {
            return ElementResult::Failure(!overlayLine    ? overlayLine.Error()
                                          : !overlayLabel ? overlayLabel.Error()
                                                          : overlayBox.Error());
        }

        made = overlayLine.Value()->TryAddSlot(overlayLabel.Value(),
                                               {.alignment = ui::StackAlignment::Center});
        if (made) {
            made = overlayLine.Value()->TryAddSlot(
                overlayBox.Value(), {.rule = ui::StackSizeRule::Fill, .before = SlotLineGap});
        }

        if (made) {
            made = content.Value()->TryAddSlot(overlayLine.Value(), {.before = SlotLineGap});
        }

        overlay = overlayBox.Value();
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 위: 머티리얼 칸(허용 MaterialBase, 비우기 없음 — 8.9절), 아래 줄이 위 줄들이다.
    auto material = InspectorObjectEntryBox::Make(
        allocator, ui,
        {.allowedType = ObjectTypeIdOf<MaterialBase>(),
         .current = Delegate<ObjectHandle()>::CreateLambda([weak, slot]() noexcept {
             const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
             return layout ? layout->SlotMaterials(slot).material : ObjectHandle{};
         }),
         .onChanged =
             Delegate<void(ObjectHandle)>::CreateLambda([weak, slot](ObjectHandle chosen) noexcept {
                 if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                     layout->SetSlotMaterial(slot, chosen);
                 }
             }),
         .allowClear = false,
         .customContent = content.Value()});
    if (!material) {
        return ElementResult::Failure(material.Error());
    }

    SlotWidgets& widgets = slotWidgets_[slot];
    widgets.material = material.Value();
    widgets.overlay = overlay;
    widgets.name = box.Value();
    widgets.remove = remove.Value();
    widgets.textures = textures.Value();
    widgets.texturesMaterial = SlotMaterials(slot).material;
    widgets.shownName = slotName;
    return ElementResult::Success(material.Value());
}

MeshDetailsLayout::Materials MeshDetailsLayout::SlotMaterials(uint32 slot) const noexcept {
    Materials current;
    // Release 뒤에는 빈 값이다(읽기 실패는 메시가 사라진 것 — 칸이 "None"을 보인다).
    (void)VisitMesh(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                        if (slot < view.slots->Size()) {
                            current.material = (*view.slots)[slot].material.Handle();
                            current.overlay = (*view.slots)[slot].overlayMaterial.Handle();
                        }

                        return Result<bool>::Success(false);
                    }));
    return current;
}

// ---- 쓰기 ----

void MeshDetailsLayout::AddSlot() noexcept {
    const StringView fields[] = {"materialSlots"};
    Edit(fields, Title("Persona editor: Add material slot", "Staticmesh editor: Add material slot"),
         MeshVisitor::CreateLambda([this](const MeshView& view) noexcept -> Result<bool> {
             auto added = document_->History().Registry().AddElement(document_->History().Access(),
                                                                     mesh_, *view.slots);
             if (!added) {
                 return Result<bool>::Failure(added.Error());
             }

             return Result<bool>::Success(true);
         }));
}

void MeshDetailsLayout::DeleteSlot(uint32 slot) noexcept {
    if (!started_ || slot >= shape_.slots) {
        Warn("delete the material slot", ErrorCode::InvalidArgument);
        return;
    }

    // 쓰는 섹션이 있거나 알 수 없으면 지우지 않는다(단추가 꺼져 있다 — PCH 2088행).
    if (!CanDeleteSlot(slot)) {
        Warn("delete a material slot that sections use or may use", ErrorCode::PermissionDenied);
        return;
    }

    // 창에서 처음 지울 때 한 번 묻는다(UE bDeleteWarningConsumed — OK일 때만 쓴다).
    if (deleteWarningConsumed_) {
        RemoveSlot(slot);
        return;
    }

    // 이미 묻고 있으면 그 답을 기다린다.
    if (dialog_ && dialog_->IsOpen()) {
        return;
    }

    ConfirmReply reply = ConfirmReply::CreateLambda(
        [weak = WeakFromThis(), slot, revision = document_->Revision()](bool accepted) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->AnswerDelete(slot, revision, accepted);
            }
        });
    if (confirmDelete_.IsBound()) {
        confirmDelete_.Execute(Move(reply));
        return;
    }

    SharedPtr<ui::Button> from =
        slot < slotWidgets_.Size() ? slotWidgets_[slot].remove.Lock() : SharedPtr<ui::Button>();
    if (!from || !rowUi_.shaper) {
        Warn("ask before deleting the material slot", ErrorCode::NotReady);
        return;
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, rowUi_.shaper,
                                                        rowUi_.platform);
    if (!dialog) {
        Warn("ask before deleting the material slot", dialog.Error());
        return;
    }

    auto opened = dialog.Value()->Initialize(
        {.type = ui::AppMessageType::OkCancel, .message = Text(DeleteWarningText)});
    if (opened) {
        // Delegate를 품은 람다는 인라인 저장소보다 커서 allocator에 둔다.
        auto answered = ui::MessageDialog::ResultCallback::TryCreateLambda(
            allocator_, [reply = Move(reply)](ui::AppReturnType result) mutable noexcept {
                reply.Execute(result == ui::AppReturnType::Ok);
            });
        opened = answered ? dialog.Value()->Show(*from, Move(answered.Value()))
                          : Result<void>::Failure(answered.Error());
    }

    if (!opened) {
        Warn("ask before deleting the material slot", opened.Error());
        return;
    }

    dialog_ = dialog.Value();
}

void MeshDetailsLayout::AnswerDelete(uint32 slot, uint64 revision, bool accepted) noexcept {
    dialog_.Reset();
    if (!accepted || !started_) {
        return;
    }

    deleteWarningConsumed_ = true;
    // 묻는 동안 실행 취소·다시 가져오기로 문서가 바뀌었으면 같은 번호가 다른 슬롯일 수 있다.
    if (document_->Revision() != revision) {
        Log::Warning(LogEditorMesh, "The mesh changed while the delete warning was open; the "
                                    "material slot was not deleted");
        return;
    }

    RemoveSlot(slot);
}

void MeshDetailsLayout::RemoveSlot(uint32 slot) noexcept {
    Array<Array<SectionSlot>> resolved(allocator_);
    Shape before(allocator_);
    if (auto read = ReadShape(before, &resolved); !read) {
        Warn("read the section slots", read.Error());
        return;
    }

    if (slot >= before.slots || !before.usageKnown || before.used[slot]) {
        Warn("delete a material slot that sections use or may use", ErrorCode::PermissionDenied);
        return;
    }

    Array<StringView> fields(allocator_);
    if (!fields.TryPushBack("materialSlots") || !fields.TryPushBack("sectionInfo") ||
        (kind_ == MeshEditorKind::Skeletal && !fields.TryPushBack("sourceLods"))) {
        Warn("delete the material slot", ErrorCode::OutOfMemory);
        return;
    }

    Edit(fields.View(),
         Title("Persona editor: Delete material slot", "Staticmesh editor: Deleted material slot"),
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
             if (slot >= view.slots->Size()) {
                 return Result<bool>::Failure(ErrorCode::InvalidArgument);
             }

             if (auto removed = document_->History().Registry().RemoveElementAt(
                     document_->History().Access(), mesh_, *view.slots, slot);
                 !removed) {
                 return Result<bool>::Failure(removed.Error());
             }

             auto shifted =
                 view.staticMesh != nullptr
                     ? ShiftSlotIndicesAfterRemove(*view.staticMesh, resolved.View(), slot)
                     : ShiftSlotIndicesAfterRemove(*view.skeletalMesh, resolved.View(), slot);
             if (!shifted) {
                 return Result<bool>::Failure(shifted.Error());
             }

             return Result<bool>::Success(true);
         }));
}

void MeshDetailsLayout::CommitSlotName(uint32 slot, const WeakPtr<ui::EditableTextBox>& box,
                                       StringView text) noexcept {
    // Release 뒤 초점을 잃은 칸이나 다시 짓기 전의 칸이다(그 번호는 다른 슬롯일 수 있다).
    if (!started_ || slot >= slotWidgets_.Size()) {
        return;
    }

    const SharedPtr<ui::EditableTextBox> live = slotWidgets_[slot].name.Lock();
    if (!live || !(live == box.Lock())) {
        return;
    }

    RenameSlot(slot, text);
}

void MeshDetailsLayout::RenameSlot(uint32 slot, StringView text) noexcept {
    NamePool* pool = started_ ? document_->History().Registry().Names() : nullptr;
    if (pool == nullptr) {
        Warn("rename the material slot", ErrorCode::NotReady);
        return;
    }

    Name name;
    if (!text.IsEmpty()) {
        auto interned = pool->TryIntern(text);
        if (!interned) {
            Warn("rename the material slot", interned.Error());
            return;
        }

        name = interned.Value();
    }

    const StringView fields[] = {"materialSlots"};
    Edit(fields,
         Title("Persona editor: Material slot name change",
               "Staticmesh editor: Material slot name change"),
         MeshVisitor::CreateLambda([slot, name](const MeshView& view) noexcept -> Result<bool> {
             if (slot >= view.slots->Size()) {
                 return Result<bool>::Failure(ErrorCode::InvalidArgument);
             }

             MeshMaterialSlot& value = (*view.slots)[slot];
             if (value.slotName == name) {
                 return Result<bool>::Success(false);
             }

             value.slotName = name;
             return Result<bool>::Success(true);
         }));
}

Result<void> MeshDetailsLayout::AssetNameOf(ObjectHandle asset, String& out) const noexcept {
    if (assets_.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    EditorPackageSet& set = assets_.assets->Packages();
    auto package = set.Registry().GetOutermost(set.Access(), asset);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    const EditorPackageInfo* info = set.FindByPackage(package.Value());
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 색인 경로가 먼저다(이동·이름 바꾸기를 따라간다). 저장하지 않은 새 패키지는 색인에 없고
    // 패키지가 만든 경로를 쥔다(셸 창 제목과 같다).
    if (auto entry = assets_.assets->Service().Index().FindById(info->id); entry) {
        return out.TryAssign(LeafOf(entry.Value()->path.View()));
    }

    if (info->logicalPath.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return out.TryAssign(LeafOf(info->logicalPath.View()));
}

void MeshDetailsLayout::SetSlotMaterial(uint32 slot, ObjectHandle material) noexcept {
    NamePool* pool = started_ ? document_->History().Registry().Names() : nullptr;
    if (pool == nullptr) {
        Warn("change the material", ErrorCode::NotReady);
        return;
    }

    // 이름 채우기 재료(UE P 5076행·SM 10190행 — 새 머티리얼의 이름).
    Name assetName;
    if (!material.IsNull()) {
        String text(allocator_);
        if (auto named = AssetNameOf(material, text); !named) {
            Warn("read the material name", named.Error());
            return;
        }

        auto interned = pool->TryIntern(text.View());
        if (!interned) {
            Warn("read the material name", interned.Error());
            return;
        }

        assetName = interned.Value();
    }

    const StringView fields[] = {"materialSlots"};
    Edit(fields, Title("Persona editor: material changed", "StaticMesh: Material changed"),
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
             StructRefArray<MeshMaterialSlot>& slots = *view.slots;
             if (slot >= slots.Size()) {
                 return Result<bool>::Failure(ErrorCode::InvalidArgument);
             }

             auto written = WriteElementReference(document_->History().Registry(),
                                                  document_->History().Access(), mesh_, slots, slot,
                                                  slots[slot].material, material);
             if (!written) {
                 return written;
             }

             bool changed = written.Value();
             if (material.IsNull()) {
                 return Result<bool>::Success(changed);
             }

             MeshMaterialSlot& value = slots[slot];
             if (value.slotName.IsNone()) {
                 value.slotName = assetName;
                 changed = true;
             }

             if (!value.importedSlotName.IsNone()) {
                 return Result<bool>::Success(changed);
             }

             // 다른 슬롯의 가져온 이름과 겹치지 않는 첫 이름이다(이름, 이름_1, 이름_2…).
             String base(allocator_);
             auto lease = pool->Acquire(assetName);
             if (!lease || !base.TryAssign(lease.Value().View())) {
                 return Result<bool>::Failure(!lease ? lease.Error() : ErrorCode::OutOfMemory);
             }

             for (uint32 suffix = 0;; ++suffix) {
                 Name candidate = assetName;
                 if (suffix != 0) {
                     StringBuilder<> text(allocator_);
                     if (auto made = text.TryAppendFormat("{}_{}", base.View(), suffix); !made) {
                         return Result<bool>::Failure(made.Error());
                     }

                     auto interned = pool->TryIntern(text.View());
                     if (!interned) {
                         return Result<bool>::Failure(interned.Error());
                     }

                     candidate = interned.Value();
                 }

                 bool taken = false;
                 for (usize other = 0; other < slots.Size(); ++other) {
                     taken = taken || (other != slot && slots[other].importedSlotName == candidate);
                 }

                 if (!taken) {
                     value.importedSlotName = candidate;
                     return Result<bool>::Success(true);
                 }
             }
         }));
}

void MeshDetailsLayout::SetSlotOverlay(uint32 slot, ObjectHandle material) noexcept {
    const StringView fields[] = {"materialSlots"};
    Edit(fields,
         Title("Persona editor: Set Overlay Material For Material Slot",
               "Staticmesh editor: Set Overlay Material For Material Slot"),
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
             StructRefArray<MeshMaterialSlot>& slots = *view.slots;
             if (slot >= slots.Size()) {
                 return Result<bool>::Failure(ErrorCode::InvalidArgument);
             }

             return WriteElementReference(document_->History().Registry(),
                                          document_->History().Access(), mesh_, slots, slot,
                                          slots[slot].overlayMaterial, material);
         }));
}

void MeshDetailsLayout::ResetSlot(uint32 slot) noexcept {
    // null을 쓴다(null이라 이름 채우기가 없다 — 이미 null이면 기록 없음).
    SetSlotMaterial(slot, ObjectHandle{});
}

// ---- 복사·붙여넣기 ----

Result<void> MeshDetailsLayout::WriteSlotJson(JsonWriter& writer,
                                              const MeshMaterialSlot& slot) noexcept {
    NamePool* pool = document_->History().Registry().Names();
    if (pool == nullptr || assets_.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AssetTextResolver resolver(allocator_, assets_.assets->Packages(),
                               assets_.assets->Service().Index());
    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    const auto writeName = [&](StringView key, Name name) noexcept -> Result<void> {
        if (auto keyed = writer.Key(key); !keyed) {
            return keyed;
        }

        if (name.IsNone()) {
            return writer.String("None");
        }

        auto lease = pool->Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        return writer.String(lease.Value().View());
    };
    const auto writeReference = [&](StringView key, ObjectHandle target) noexcept -> Result<void> {
        if (auto keyed = writer.Key(key); !keyed) {
            return keyed;
        }

        if (target.IsNull()) {
            return writer.Null();
        }

        FieldValue value(allocator_);
        value.kind = ValueKind::ObjectReference;
        value.reference = target;
        StringBuilder<> text(allocator_);
        if (auto formatted = resolver.Format(reflection_text::TextReferenceKind::Hard, value, text);
            !formatted) {
            return formatted;
        }

        return writer.String(text.View());
    };
    if (auto written = writeName(SlotNameKey, slot.slotName); !written) {
        return written;
    }

    if (auto written = writeName(ImportedNameKey, slot.importedSlotName); !written) {
        return written;
    }

    if (auto written = writeReference(MaterialKey, slot.material.Handle()); !written) {
        return written;
    }

    if (auto written = writeReference(OverlayKey, slot.overlayMaterial.Handle()); !written) {
        return written;
    }

    return writer.EndObject();
}

Result<void> MeshDetailsLayout::ReadPastedSlot(JsonValue value, PastedSlot& out) noexcept {
    if (!value.IsObject() || assets_.assets == nullptr) {
        return Result<void>::Failure(!value.IsObject() ? ErrorCode::InvalidArgument
                                                       : ErrorCode::NotReady);
    }

    AssetTextResolver resolver(allocator_, assets_.assets->Packages(),
                               assets_.assets->Service().Index());
    const auto readReference = [&](StringView key, bool& has,
                                   ObjectHandle& target) noexcept -> Result<void> {
        const JsonValue found = value.Find(key);
        if (!found.IsValid()) {
            return Result<void>::Success();
        }

        has = true;
        if (found.IsNull()) {
            target = ObjectHandle{};
            return Result<void>::Success();
        }

        if (!found.IsString()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        FieldValue resolved(allocator_);
        if (auto done = resolver.Resolve(found.GetString(), ObjectTypeIdOf<MaterialBase>(),
                                         reflection_text::TextReferenceKind::Hard, resolved);
            !done) {
            return done;
        }

        target = resolved.reference;
        return Result<void>::Success();
    };
    if (auto read = readReference(MaterialKey, out.hasMaterial, out.material); !read) {
        return read;
    }

    return readReference(OverlayKey, out.hasOverlay, out.overlay);
}

void MeshDetailsLayout::ApplyPasted(Span<const PastedSlot> pasted, uint32 first,
                                    StringView title) noexcept {
    const StringView fields[] = {"materialSlots"};
    Edit(fields, title,
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
             StructRefArray<MeshMaterialSlot>& slots = *view.slots;
             ObjectRegistry& registry = document_->History().Registry();
             const ObjectAccessContext& access = document_->History().Access();
             bool changed = false;
             for (usize index = 0; index < pasted.Size() && first + index < slots.Size(); ++index) {
                 const usize at = first + index;
                 const PastedSlot& value = pasted[index];
                 if (value.hasMaterial) {
                     auto written = WriteElementReference(registry, access, mesh_, slots, at,
                                                          slots[at].material, value.material);
                     if (!written) {
                         return written;
                     }

                     changed = changed || written.Value();
                 }

                 if (value.hasOverlay) {
                     auto written = WriteElementReference(registry, access, mesh_, slots, at,
                                                          slots[at].overlayMaterial, value.overlay);
                     if (!written) {
                         return written;
                     }

                     changed = changed || written.Value();
                 }
             }

             return Result<bool>::Success(changed);
         }));
}

void MeshDetailsLayout::CopySlot(uint32 slot) noexcept {
    if (!started_ || rowUi_.platform.writeClipboardText == nullptr) {
        Warn("copy the material slot", started_ ? ErrorCode::Unsupported : ErrorCode::NotReady);
        return;
    }

    StringBuilder<> text(allocator_);
    JsonWriter writer(text);
    auto written = VisitMesh(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                                 if (slot >= view.slots->Size()) {
                                     return Result<bool>::Failure(ErrorCode::InvalidArgument);
                                 }

                                 auto one = WriteSlotJson(writer, (*view.slots)[slot]);
                                 return one ? Result<bool>::Success(false)
                                            : Result<bool>::Failure(one.Error());
                             }));
    if (!written || !writer.Finish()) {
        Warn("copy the material slot", !written ? written.Error() : ErrorCode::InvalidArgument);
        return;
    }

    if (auto copied = rowUi_.platform.writeClipboardText(text.View()); !copied) {
        Warn("copy the material slot", copied.Error());
    }
}

void MeshDetailsLayout::CopyList() noexcept {
    if (!started_ || rowUi_.platform.writeClipboardText == nullptr) {
        Warn("copy the material slots", started_ ? ErrorCode::Unsupported : ErrorCode::NotReady);
        return;
    }

    StringBuilder<> text(allocator_);
    JsonWriter writer(text);
    auto written = VisitMesh(
        false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
            if (auto begun = writer.BeginArray(); !begun) {
                return Result<bool>::Failure(begun.Error());
            }

            for (usize index = 0; index < view.slots->Size(); ++index) {
                if (auto one = WriteSlotJson(writer, (*view.slots)[index]); !one) {
                    return Result<bool>::Failure(one.Error());
                }
            }

            auto ended = writer.EndArray();
            return ended ? Result<bool>::Success(false) : Result<bool>::Failure(ended.Error());
        }));
    if (!written || !writer.Finish()) {
        Warn("copy the material slots", !written ? written.Error() : ErrorCode::InvalidArgument);
        return;
    }

    if (auto copied = rowUi_.platform.writeClipboardText(text.View()); !copied) {
        Warn("copy the material slots", copied.Error());
    }
}

void MeshDetailsLayout::PasteSlot(uint32 slot) noexcept {
    if (!started_ || rowUi_.platform.readClipboardText == nullptr) {
        Warn("paste the material slot", started_ ? ErrorCode::Unsupported : ErrorCode::NotReady);
        return;
    }

    String text(allocator_);
    JsonDocument document(allocator_);
    if (auto read = rowUi_.platform.readClipboardText(text); !read) {
        Warn("paste the material slot", read.Error());
        return;
    }

    PastedSlot pasted;
    if (!document.Parse(text.View()).Succeeded()) {
        Warn("paste the material slot", ErrorCode::InvalidArgument);
        return;
    }

    if (auto parsed = ReadPastedSlot(document.Root(), pasted); !parsed) {
        Warn("paste the material slot", parsed.Error());
        return;
    }

    ApplyPasted(
        Span<const PastedSlot>(&pasted, 1), slot,
        Title("Persona editor: Pasted material item", "Staticmesh editor: Pasted material item"));
}

void MeshDetailsLayout::PasteList() noexcept {
    if (!started_ || rowUi_.platform.readClipboardText == nullptr) {
        Warn("paste the material slots", started_ ? ErrorCode::Unsupported : ErrorCode::NotReady);
        return;
    }

    String text(allocator_);
    JsonDocument document(allocator_);
    if (auto read = rowUi_.platform.readClipboardText(text); !read) {
        Warn("paste the material slots", read.Error());
        return;
    }

    if (!document.Parse(text.View()).Succeeded() || !document.Root().IsArray()) {
        Warn("paste the material slots", ErrorCode::InvalidArgument);
        return;
    }

    const JsonValue root = document.Root();
    Array<PastedSlot> pasted(allocator_);
    for (usize index = 0; index < root.Size(); ++index) {
        PastedSlot one;
        if (auto parsed = ReadPastedSlot(root.At(index), one); !parsed) {
            Warn("paste the material slots", parsed.Error());
            return;
        }

        if (!pasted.TryPushBack(one)) {
            Warn("paste the material slots", ErrorCode::OutOfMemory);
            return;
        }
    }

    ApplyPasted(
        pasted.View(), 0,
        Title("Persona editor: Pasted material list", "Staticmesh editor: Pasted material list"));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
