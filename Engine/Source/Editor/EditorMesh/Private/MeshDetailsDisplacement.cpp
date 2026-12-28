#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "MeshIconButton.h"
#include "MeshSettingNumbers.h"

#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/MeshDisplacementMap.generated.h>
#include <Mesh/StaticMesh/MeshDisplacementMap.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Polyte Settings 범주의 Displacement Maps 묶음이다(Docs/Design/MeshEditor 18.7절 7 — UE
// NaniteLayout.h가 배열 속성을 그대로 두는 자리). 모으기와 적용은 다른 Polyte 설정과 함께다
// (MeshDetailsStaged.cpp).
namespace rocks::editor {

namespace {

namespace mesh_details_displacement_file {

constexpr StringView GroupTag = "DisplacementMaps";
constexpr StringView MapsField = "displacementMaps";
constexpr StringView TextureField = "texture";
constexpr StringView MagnitudeField = "magnitude";
constexpr StringView CenterField = "center";

// 원소 하나의 행 수다(Texture, Magnitude, Center).
constexpr usize RowsPerMap = 3;
// 속성 격자의 배열 원소와 같은 이름이다. 괄호는 번역하지 않는다.
constexpr TextLiteral ElementNameFormat = Invariant("{Label} [{Number}]");
constexpr Vec2 MenuIconSize{12.0f, 12.0f};

const FieldSchema* FindField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

Result<Text> FieldName(const TypeSchema& schema, StringView name) noexcept {
    const FieldSchema* field = FindField(schema, name);
    return field != nullptr ? FieldDisplayName(schema, *field)
                            : Result<Text>::Failure(ErrorCode::NotFound);
}

Text ElementName(uint32 index) noexcept {
    return ElementNameFormat.Format(
        {{"Label", Text(ui::PropertyGridIndexLabel)}, {"Number", index}});
}

// 이름과 값을 격자의 처음 열 비율로 놓은 머리 줄이다(묶음 머리에는 값 칸이 없다).
Result<SharedPtr<ui::StackPanel>> MakeHeaderLine(Allocator& allocator, const InspectorRowUi& ui,
                                                 const Text& name,
                                                 const SharedPtr<ui::Element>& value) noexcept {
    using LineResult = Result<SharedPtr<ui::StackPanel>>;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, name, ui.fontSize);
    if (!line || !label) {
        return LineResult::Failure(!line ? line.Error() : label.Error());
    }

    auto made = ui::EnableEllipsis(*label.Value(), allocator, ui.shaper, ui.fontSize);
    if (made) {
        made = line.Value()->TryAddSlot(label.Value(),
                                        {.rule = ui::StackSizeRule::Fill,
                                         .weight = 1.0f - ui::PropertyGridValueColumnRatio,
                                         .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(value, {.rule = ui::StackSizeRule::Fill,
                                                .weight = ui::PropertyGridValueColumnRatio,
                                                .alignment = ui::StackAlignment::Center});
    }

    return made ? LineResult::Success(line.Value()) : LineResult::Failure(made.Error());
}

} // namespace mesh_details_displacement_file

} // namespace

using namespace mesh_details_displacement_file;

// ---- 읽기와 쓰기 ----

bool MeshDetailsLayout::DisplacementEntry::operator==(
    const DisplacementEntry& other) const noexcept {
    const auto same = [](float left, float right) noexcept {
        return left == right || (left != left && right != right);
    };
    return texture == other.texture && unknown == other.unknown &&
           same(magnitude, other.magnitude) && same(center, other.center);
}

bool MeshDetailsLayout::AreDisplacementMapsEqual(Span<const DisplacementEntry> left,
                                                 Span<const DisplacementEntry> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

Result<void> MeshDetailsLayout::CopyDisplacementMaps(const StaticMesh& mesh,
                                                     Array<DisplacementEntry>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < mesh.displacementMaps.Size(); ++index) {
        const MeshDisplacementMap& map = mesh.displacementMaps[index];
        if (auto added = out.TryPushBack({.unknown = map.texture.Handle(),
                                          .magnitude = map.magnitude,
                                          .center = map.center});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void MeshDetailsLayout::IdentifyDisplacementTextures(
    Array<DisplacementEntry>& maps) const noexcept {
    if (assets_.assets == nullptr) {
        return;
    }

    EditorPackageSet& set = assets_.assets->Packages();
    for (DisplacementEntry& map : maps) {
        if (map.unknown.IsNull()) {
            continue;
        }

        auto package = set.Registry().GetOutermost(set.Access(), map.unknown);
        const EditorPackageInfo* info = package ? set.FindByPackage(package.Value()) : nullptr;
        if (info != nullptr && !info->id.IsNull()) {
            map.texture = info->id;
            map.unknown = {};
        }
    }
}

Result<void> MeshDetailsLayout::OpenDisplacementTextures(Span<const DisplacementEntry> maps,
                                                         Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    for (const DisplacementEntry& map : maps) {
        ObjectHandle texture = map.unknown;
        if (!map.texture.IsNull()) {
            if (assets_.assets == nullptr) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            auto package = assets_.assets->Packages().Open(map.texture);
            if (!package) {
                return Result<void>::Failure(package.Error());
            }

            auto opened = registry.FindChild(access, package.Value(), StringView());
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            texture = opened.Value();
        }

        // id를 모르던 텍스처가 없어졌는지도 여기서 안다. 쓰는 도중에 실패하지 않는다.
        if (!texture.IsNull()) {
            auto type = registry.AcquireType(access, texture);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (!type.Value().IsA(ObjectTypeIdOf<Texture2D>())) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        }

        if (auto added = out.TryPushBack(texture); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool>
MeshDetailsLayout::WriteDisplacementMaps(StaticMesh& mesh, Span<const DisplacementEntry> maps,
                                         Span<const ObjectHandle> textures) const noexcept {
    StructRefArray<MeshDisplacementMap>& target = mesh.displacementMaps;
    bool same = target.Size() == maps.Size();
    for (usize index = 0; same && index < maps.Size(); ++index) {
        const MeshDisplacementMap& map = target[index];
        same = map.texture.Handle() == textures[index] && map.magnitude == maps[index].magnitude &&
               map.center == maps[index].center;
    }

    if (same) {
        return Result<bool>::Success(false);
    }

    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    if (auto cleared = registry.ClearElements(access, mesh_, target); !cleared) {
        return Result<bool>::Failure(cleared.Error());
    }

    for (usize index = 0; index < maps.Size(); ++index) {
        auto added = registry.AddElement(access, mesh_, target);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        MeshDisplacementMap& map = target[added.Value()];
        map.magnitude = maps[index].magnitude;
        map.center = maps[index].center;
        if (auto set = registry.SetElementReference(access, mesh_, target, added.Value(),
                                                    map.texture, textures[index]);
            !set) {
            return Result<bool>::Failure(set.Error());
        }
    }

    return Result<bool>::Success(true);
}

// ---- 모으기 ----

bool MeshDetailsLayout::CanEditPolyte() const noexcept {
    const VirtualGeometrySettings* polyte = CanEdit() ? FindPolyte() : nullptr;
    return polyte != nullptr && polyte->enabled;
}

Span<const MeshDetailsLayout::DisplacementEntry>
MeshDetailsLayout::FindDisplacementMaps() const noexcept {
    return displacementStaged_ ? stagedDisplacement_.View() : shape_.displacement.View();
}

void MeshDetailsLayout::ClearStagedDisplacement() noexcept {
    displacementStaged_ = false;
    stagedDisplacement_.Clear();
}

void MeshDetailsLayout::DropRemovedSlot(uint32 slot, Array<DisplacementEntry>& stored) noexcept {
    for (Array<DisplacementEntry>* maps : {&stored, &stagedDisplacement_}) {
        if (slot < maps->Size()) {
            (void)maps->TryRemoveAt(slot);
        }
    }

    if (AreDisplacementMapsEqual(stagedDisplacement_.View(), stored.View())) {
        ClearStagedDisplacement();
    }
}

bool MeshDetailsLayout::StageDisplacementMaps(Span<const DisplacementEntry> maps) noexcept {
    if (!started_) {
        return false;
    }

    constexpr StringView Action = "change the displacement maps";
    bool valid = kind_ == MeshEditorKind::Static && CanEdit() && maps.Size() <= MaxDisplacementMaps;
    for (usize index = 0; valid && index < maps.Size(); ++index) {
        valid = math::IsFinite(maps[index].magnitude) && math::IsFinite(maps[index].center);
    }

    if (!valid) {
        Warn(Action, ErrorCode::InvalidArgument);
        return false;
    }

    if (AreDisplacementMapsEqual(maps, shape_.displacement.View())) {
        ClearStagedDisplacement();
    } else {
        // maps가 모은 목록을 가리킬 수 있으므로 새로 만들어 바꾼다.
        Array<DisplacementEntry> next(allocator_);
        if (auto copied = next.TryAppend(maps); !copied) {
            Warn(Action, copied.Error());
            return false;
        }

        stagedDisplacement_ = Move(next);
        displacementStaged_ = true;
    }

    SyncDisplacement();
    SyncApplyButtons();
    return true;
}

void MeshDetailsLayout::AddDisplacementMap() noexcept {
    InsertDisplacementMap(static_cast<uint32>(FindDisplacementMaps().Size()));
}

void MeshDetailsLayout::InsertDisplacementMap(uint32 index) noexcept {
    Array<DisplacementEntry> next(allocator_);
    auto made = next.TryAppend(FindDisplacementMaps());
    if (made) {
        made = index <= next.Size() ? next.TryInsert(DisplacementEntry{}, index)
                                    : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!made) {
        Warn("insert a displacement map", made.Error());
        return;
    }

    (void)StageDisplacementMaps(next.View());
}

void MeshDetailsLayout::DuplicateDisplacementMap(uint32 index) noexcept {
    Array<DisplacementEntry> next(allocator_);
    auto made = next.TryAppend(FindDisplacementMaps());
    if (made) {
        made = index < next.Size() ? next.TryInsert(DisplacementEntry(next[index]), index + 1)
                                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!made) {
        Warn("duplicate a displacement map", made.Error());
        return;
    }

    (void)StageDisplacementMaps(next.View());
}

void MeshDetailsLayout::RemoveDisplacementMap(uint32 index) noexcept {
    Array<DisplacementEntry> next(allocator_);
    auto made = next.TryAppend(FindDisplacementMaps());
    if (made) {
        made = index < next.Size() ? next.TryRemoveAt(index)
                                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!made) {
        Warn("delete a displacement map", made.Error());
        return;
    }

    (void)StageDisplacementMaps(next.View());
}

void MeshDetailsLayout::ClearDisplacementMaps() noexcept {
    (void)StageDisplacementMaps({});
}

bool MeshDetailsLayout::IsDisplacementCurrent(uint32 generation, uint32 index) const noexcept {
    return started_ && generation == rowGeneration_ && displacementWidgets_.built &&
           index < displacementWidgets_.maps.Size();
}

bool MeshDetailsLayout::CanAddDisplacementMap() const noexcept {
    return CanEditPolyte() && FindDisplacementMaps().Size() < MaxDisplacementMaps;
}

void MeshDetailsLayout::CommitDisplacementTexture(uint32 generation, uint32 index,
                                                  AssetId texture) noexcept {
    if (!IsDisplacementCurrent(generation, index)) {
        return;
    }

    Array<DisplacementEntry> next(allocator_);
    if (auto copied = next.TryAppend(FindDisplacementMaps()); !copied) {
        Warn("change the texture of a displacement map", copied.Error());
        return;
    }

    next[index].texture = texture;
    next[index].unknown = {};
    if (!StageDisplacementMaps(next.View())) {
        SyncDisplacement();
    }
}

void MeshDetailsLayout::CommitDisplacementNumber(uint32 generation, uint32 index,
                                                 DisplacementNumber number,
                                                 const WeakPtr<ui::NumericEntryBox>& box,
                                                 double value) noexcept {
    if (!IsDisplacementCurrent(generation, index)) {
        return;
    }

    const usize column = static_cast<usize>(number);
    const SharedPtr<ui::NumericEntryBox> live =
        displacementWidgets_.maps[index].numbers[column].Lock();
    if (!live || !(live == box.Lock())) {
        return;
    }

    Array<DisplacementEntry> next(allocator_);
    if (auto copied = next.TryAppend(FindDisplacementMaps()); !copied) {
        Warn("change a displacement map", copied.Error());
        return;
    }

    float& target =
        number == DisplacementNumber::Magnitude ? next[index].magnitude : next[index].center;
    // 고치지 않은 글의 확정은 편집이 아니다.
    if (ShowsSameNumber(static_cast<double>(target), value, ui::NumericKind::Float, allocator_)) {
        return;
    }

    target = static_cast<float>(value);
    if (!StageDisplacementMaps(next.View())) {
        SyncDisplacement();
    }
}

// ---- 행 ----

usize MeshDetailsLayout::DisplacementRowCount() const noexcept {
    return FindDisplacementMaps().Size() * RowsPerMap;
}

Result<void> MeshDetailsLayout::AddDisplacementGroups(InspectorLayoutBuilder& layout,
                                                      StringView category) noexcept {
    displacementWidgets_.Reset();
    const usize count = FindDisplacementMaps().Size();
    if (!displacementWidgets_.maps.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto name = FieldName(GeneratedType<StaticMesh>::Schema(), MapsField);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    InspectorCustomGroup group;
    group.tag = GroupTag;
    group.filterText = name.Value().Clone();
    group.name = Move(name.Value());
    group.makeWholeRow =
        InspectorRowFactory::CreateLambda([weak = WeakFromThis()](Allocator& allocator) noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout ? layout->MakeDisplacementHeader(allocator)
                          : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    if (auto added = layout.AddCustomGroup(category, Move(group)); !added) {
        return added;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (auto added = AddDisplacementGroup(layout, category, index); !added) {
            return added;
        }
    }

    displacementWidgets_.built = true;
    return Result<void>::Success();
}

Result<void> MeshDetailsLayout::AddDisplacementGroup(InspectorLayoutBuilder& layout,
                                                     StringView category, uint32 index) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const TypeSchema& schema = GeneratedType<MeshDisplacementMap>::Schema();
    const StringView fields[RowsPerMap] = {TextureField, MagnitudeField, CenterField};
    InspectorCustomRow rows[RowsPerMap];
    for (usize at = 0; at < RowsPerMap; ++at) {
        auto name = FieldName(schema, fields[at]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        rows[at].tag = fields[at];
        rows[at].name = Move(name.Value());
        rows[at].enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout && layout->CanEditPolyte();
        });
        rows[at].makeValue =
            InspectorRowFactory::CreateLambda([weak, index, at](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (!layout) {
                    return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                }

                return at == 0
                           ? layout->MakeDisplacementTexture(allocator, index)
                           : layout->MakeDisplacementNumber(allocator, index,
                                                            at == 1 ? DisplacementNumber::Magnitude
                                                                    : DisplacementNumber::Center);
            });
    }

    const auto canAdd = [weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanAddDisplacementMap();
    };
    const auto canRemove = [weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanEditPolyte();
    };
    InspectorRowMenuItem items[] = {
        {.label = Text(ui::PropertyGridInsertElementLabel),
         .execute =
             DisplacementEdit(rowGeneration_, index, &MeshDetailsLayout::InsertDisplacementMap),
         .enabled = Delegate<bool()>::CreateLambda(canAdd)},
        {.label = Text(ui::CommonText::Delete),
         .execute =
             DisplacementEdit(rowGeneration_, index, &MeshDetailsLayout::RemoveDisplacementMap),
         .enabled = Delegate<bool()>::CreateLambda(canRemove)},
        {.label = Text(ui::CommonText::Duplicate),
         .execute =
             DisplacementEdit(rowGeneration_, index, &MeshDetailsLayout::DuplicateDisplacementMap),
         .enabled = Delegate<bool()>::CreateLambda(canAdd)},
    };
    StringBuilder<> tag(allocator_);
    if (auto written = tag.TryAppendFormat("DisplacementMap{}", index); !written) {
        return written;
    }

    InspectorCustomGroup group;
    group.tag = tag.View();
    group.parent = GroupTag;
    group.name = ElementName(index);
    group.makeWholeRow =
        InspectorRowFactory::CreateLambda([weak, index](Allocator& allocator) noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            return layout ? layout->MakeDisplacementElementHeader(allocator, index)
                          : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    group.menuItems = items;
    group.rows = rows;
    return layout.AddCustomGroup(category, Move(group));
}

Delegate<void()> MeshDetailsLayout::DisplacementEdit(uint32 generation, uint32 index,
                                                     DisplacementAction action) noexcept {
    return Delegate<void()>::CreateLambda(
        [weak = WeakFromThis(), generation, index, action]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            if (layout && layout->IsDisplacementCurrent(generation, index)) {
                (layout.Get()->*action)(index);
            }
        });
}

// ---- 칸 ----

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeDisplacementHeader(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || !displacementWidgets_.built) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto name = FieldName(GeneratedType<StaticMesh>::Schema(), MapsField);
    auto value =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    const uint64 count = FindDisplacementMaps().Size();
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper,
                           ui::PropertyGridArrayCount.Format({{"Count", count}}), rowUi_.fontSize);
    // 누를 때의 판을 본다: 원소 수가 바뀐 뒤 다시 짓기 전의 단추는 아무 일도 하지 않는다.
    const auto pressed = [this](void (MeshDetailsLayout::*action)() noexcept) noexcept {
        return Delegate<void()>::CreateLambda(
            [weak = WeakFromThis(), generation = rowGeneration_, action]() noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (layout && layout->started_ && layout->displacementWidgets_.built &&
                    layout->rowGeneration_ == generation) {
                    (layout.Get()->*action)();
                }
            });
    };
    auto add = MakeMeshIconButton(
        allocator, rowUi_.shaper, ui::icons::PlusCircle, Text(ui::PropertyGridAddElementToolTip),
        Text(ui::PropertyGridAddElementToolTip), pressed(&MeshDetailsLayout::AddDisplacementMap));
    auto clear = MakeMeshIconButton(allocator, rowUi_.shaper, ui::icons::Delete,
                                    Text(ui::PropertyGridClearElementsToolTip),
                                    Text(ui::PropertyGridClearElementsToolTip),
                                    pressed(&MeshDetailsLayout::ClearDisplacementMaps));
    if (!name || !value || !label || !add || !clear) {
        return ElementResult::Failure(!name    ? name.Error()
                                      : !value ? value.Error()
                                      : !label ? label.Error()
                                      : !add   ? add.Error()
                                               : clear.Error());
    }

    auto made = ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
    if (made) {
        made = value.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = value.Value()->TryAddSlot(add.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = value.Value()->TryAddSlot(clear.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    auto line = MakeHeaderLine(allocator, rowUi_, name.Value(), value.Value());
    if (!line) {
        return ElementResult::Failure(line.Error());
    }

    add.Value()->SetEnabled(CanAddDisplacementMap());
    clear.Value()->SetEnabled(CanEditPolyte() && count > 0);
    displacementWidgets_.add = add.Value();
    displacementWidgets_.clear = clear.Value();
    return ElementResult::Success(line.Value());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeDisplacementElementHeader(Allocator& allocator, uint32 index) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!IsDisplacementCurrent(rowGeneration_, index)) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto value =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!value || !anchor || !image) {
        return ElementResult::Failure(!value    ? value.Error()
                                      : !anchor ? anchor.Error()
                                                : image.Error());
    }

    image.Value()->SetDesiredSize(MenuIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto made = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::ChevronDown, MenuIconSize, ui::ThemeSlot::Foreground));
    // 메뉴 함수는 단추가 쥐므로 단추 주소는 늘 살아 있다.
    ui::MenuAnchor* owner = anchor.Value().Get();
    if (made) {
        made = owner->Construct(
            {.content = image.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                 [weak = WeakFromThis(), owner, generation = rowGeneration_, index]() noexcept {
                     const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                     return layout ? layout->MakeDisplacementMenu(*owner, generation, index)
                                   : ElementResult::Failure(ErrorCode::NotReady);
                 })});
    }

    if (made) {
        made = owner->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (made) {
        made = value.Value()->TryAddSlot(anchor.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    auto line = MakeHeaderLine(allocator, rowUi_, ElementName(index), value.Value());
    if (!line) {
        return ElementResult::Failure(line.Error());
    }

    anchor.Value()->SetEnabled(CanEditPolyte());
    displacementWidgets_.maps[index].menu = anchor.Value();
    return ElementResult::Success(line.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeDisplacementMenu(ui::MenuAnchor& anchor,
                                                                       uint32 generation,
                                                                       uint32 index) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!IsDisplacementCurrent(generation, index)) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, anchor, rowUi_.shaper, anchor);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    const auto canAdd = [weak = WeakFromThis()]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanAddDisplacementMap();
    };
    ui::MenuBuilder menu(context.Value(), &anchor);
    menu.BeginSection();
    menu.AddEntry(
        Text(ui::PropertyGridInsertElementLabel),
        {.execute = DisplacementEdit(generation, index, &MeshDetailsLayout::InsertDisplacementMap),
         .canExecute = Delegate<bool()>::CreateLambda(canAdd)});
    menu.AddEntry(
        Text(ui::CommonText::Delete),
        {.execute = DisplacementEdit(generation, index, &MeshDetailsLayout::RemoveDisplacementMap),
         .canExecute = Delegate<bool()>::CreateLambda([weak = WeakFromThis()]() noexcept {
             const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
             return layout && layout->CanEditPolyte();
         })});
    menu.AddEntry(Text(ui::CommonText::Duplicate),
                  {.execute = DisplacementEdit(generation, index,
                                               &MeshDetailsLayout::DuplicateDisplacementMap),
                   .canExecute = Delegate<bool()>::CreateLambda(canAdd)});
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeDisplacementTexture(Allocator& allocator,
                                                                          uint32 index) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!IsDisplacementCurrent(rowGeneration_, index)) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const uint32 generation = rowGeneration_;
    auto box = InspectorAssetEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = ObjectTypeIdOf<Texture2D>(),
         .current = Delegate<AssetId()>::CreateLambda([weak, generation, index]() noexcept {
             const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
             return layout && layout->IsDisplacementCurrent(generation, index)
                        ? layout->FindDisplacementMaps()[index].texture
                        : AssetId{};
         }),
         .onChanged =
             Delegate<void(AssetId)>::CreateLambda([weak, generation, index](AssetId id) noexcept {
                 if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                     layout->CommitDisplacementTexture(generation, index, id);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
             return layout && layout->CanEditPolyte();
         })});
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    displacementWidgets_.maps[index].texture = box.Value();
    return ElementResult::Success(box.Value());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeDisplacementNumber(Allocator& allocator, uint32 index,
                                          DisplacementNumber number) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!IsDisplacementCurrent(rowGeneration_, index)) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    const DisplacementEntry& map = FindDisplacementMaps()[index];
    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Float);
    }

    if (made) {
        made = entry.SetValue(static_cast<double>(
            number == DisplacementNumber::Magnitude ? map.magnitude : map.center));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    const auto commit = [weak = WeakFromThis(), own = WeakPtr<ui::NumericEntryBox>(box.Value()),
                         generation = rowGeneration_, index, number](double value) noexcept {
        if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
            layout->CommitDisplacementNumber(generation, index, number, own, value);
        }
    };
    // 끄는 동안의 값도 모은다(다른 Polyte 숫자 칸과 같다).
    entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda(commit));
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [commit](double value, ui::SpinCommitReason) noexcept { commit(value); }));
    DisplacementWidgets& widgets = displacementWidgets_.maps[index];
    widgets.numbers[static_cast<usize>(number)] = box.Value();
    widgets.shown = map;
    return ElementResult::Success(box.Value());
}

void MeshDetailsLayout::SyncDisplacement() noexcept {
    if (!displacementWidgets_.built) {
        return;
    }

    const Span<const DisplacementEntry> maps = FindDisplacementMaps();
    if (maps.Size() != displacementWidgets_.maps.Size()) {
        // 다시 짓기는 다음 프레임일 수 있다. 그동안 옛 칸이 번호가 다른 원소를 고치지 않게 한다.
        ++rowGeneration_;
        displacementWidgets_.Reset();
        refresh_.Request();
        return;
    }

    const bool editable = CanEditPolyte();
    if (const SharedPtr<ui::Button> add = displacementWidgets_.add.Lock()) {
        add->SetEnabled(CanAddDisplacementMap());
    }

    if (const SharedPtr<ui::Button> clear = displacementWidgets_.clear.Lock()) {
        clear->SetEnabled(editable && !maps.IsEmpty());
    }

    Result<void> made = Result<void>::Success();
    const auto keep = [&made](Result<void> next) noexcept {
        if (made && !next) {
            made = Move(next);
        }
    };
    for (usize index = 0; index < maps.Size(); ++index) {
        DisplacementWidgets& widgets = displacementWidgets_.maps[index];
        const DisplacementEntry& map = maps[index];
        if (const SharedPtr<ui::MenuAnchor> menu = widgets.menu.Lock()) {
            menu->SetEnabled(editable);
        }

        if (const SharedPtr<InspectorAssetEntryBox> box = widgets.texture.Lock()) {
            keep(box->Refresh());
        }

        const float shown[] = {widgets.shown.magnitude, widgets.shown.center};
        const float values[] = {map.magnitude, map.center};
        for (usize column = 0; column < 2; ++column) {
            if (const SharedPtr<ui::NumericEntryBox> box = widgets.numbers[column].Lock()) {
                keep(ShowNumber(*box, ui::NumericKind::Float, static_cast<double>(shown[column]),
                                static_cast<double>(values[column]), allocator_));
            }
        }

        widgets.shown = map;
    }

    if (!made) {
        Warn("refresh the displacement maps", made.Error());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
