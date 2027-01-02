#include "InspectorSource.h"

#include "Editors/ValueEditorSupport.h"
#include "InspectorAssetLookup.h"
#include "InspectorLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/InlineObjects/FieldTypeFilters.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/StackLayout.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 사용자 정의 행·묶음·범주 머리와 다시 짓기 요청이다(Docs/Design/RocksStrata 29장 ST6d 세부 6
// ST6d4·세부 8 ST6d6), 필드 경로 행·고급 펼침(세부 9 ST6d7)이다.
namespace rocks::editor {

static_assert(InspectorNoCustom == InspectorLayoutBuilder::NoCustomParent);

Result<void> InspectorSource::SetRefreshWake(Delegate<void(bool)>&& wake) noexcept {
    if (!refreshSignal_) {
        auto made = SharedPtr<InspectorRefreshSignal>::TryMake(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        refreshSignal_ = Move(made.Value());
    }

    // 요청은 표시만 하고 보기를 깨운다(다시 읽기가 구조 바뀜으로 다시 짓는다). 사용자 정의
    // delegate 안이면 바로 다시 읽지 않는다(표·기록을 쓰는 중이다).
    refreshWake_ = Move(wake);
    refreshSignal_->request = Delegate<void()>::CreateLambda([this]() noexcept {
        refreshRequested_ = true;
        refreshWake_.ExecuteIfBound(customCallDepth_ == 0);
    });
    return Result<void>::Success();
}

void InspectorSource::ReleaseCustoms() noexcept {
    customShown_.Clear();
    customOff_.Clear();
    categoryHeaders_.Reset();
    customs_.Reset();
}

Result<void> InspectorSource::TakeCustoms(Span<InspectorLayoutBuilder* const> layouts,
                                          Array<InspectorBuildCustom>& out) noexcept {
    ReleaseCustoms();
    auto records =
        SharedPtr<Array<InspectorLayoutBuilder::Custom>>::TryMake(allocator_, allocator_);
    if (!records) {
        return Result<void>::Failure(records.Error());
    }

    // 배치마다 끝 번호다. 묶음 번호는 그 배치 안 번호이므로 저장소 번호로 옮긴다.
    Array<usize> ends(allocator_);
    Array<InspectorLayoutBuilder::Custom>& taking = *records.Value();
    for (InspectorLayoutBuilder* layout : layouts) {
        const auto start = static_cast<uint32>(taking.Size());
        if (auto taken = layout->TakeCustoms(taking); !taken) {
            return taken;
        }

        for (usize index = start; index < taking.Size(); ++index) {
            if (taking[index].parent != InspectorLayoutBuilder::NoCustomParent) {
                taking[index].parent += start;
            }
        }

        if (auto pushed = ends.TryPushBack(taking.Size()); !pushed) {
            return pushed;
        }
    }

    if (!records.Value()->IsEmpty()) {
        customs_ = Move(records.Value());
    }

    auto headers =
        SharedPtr<Array<InspectorLayoutBuilder::CategoryHeader>>::TryMake(allocator_, allocator_);
    if (!headers) {
        return Result<void>::Failure(headers.Error());
    }

    // 같은 범주의 머리는 마지막 기록이 이긴다. 보기 대상(0번) 배치를 끝에 넣어 컴포넌트보다
    // 앞세운다.
    for (usize index = layouts.Size(); index > 0; --index) {
        if (auto taken = layouts[index - 1]->TakeCategoryHeaders(*headers.Value()); !taken) {
            return taken;
        }
    }

    if (!headers.Value()->IsEmpty()) {
        categoryHeaders_ = Move(headers.Value());
    }

    const Span<const InspectorLayoutBuilder::Custom> customs = Customs();
    if (auto reserved = customShown_.TryReserve(customs.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = customOff_.TryReserve(customs.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.TryReserve(customs.Size()); !reserved) {
        return reserved;
    }

    uint32 source = 0;
    for (uint32 index = 0; index < customs.Size(); ++index) {
        while (index >= ends[source]) {
            ++source;
        }

        const InspectorLayoutBuilder::Custom& custom = customs[index];
        const bool shown = CustomShown(index);
        // 예약했으므로 실패하지 않는다.
        (void)customShown_.TryPushBack(static_cast<uint8>(shown));
        (void)customOff_.TryPushBack(uint8{0});
        (void)out.TryPushBack(InspectorBuildCustom{.category = custom.category.View(),
                                                   .source = source,
                                                   .tag = custom.tag.View(),
                                                   .field = custom.field.View(),
                                                   .groupPath = custom.groupPath.View(),
                                                   .parent = custom.parent,
                                                   .group = custom.group,
                                                   .initiallyCollapsed = custom.initiallyCollapsed,
                                                   .inPlace = custom.inPlace,
                                                   .hidden = custom.hidden,
                                                   .shown = shown,
                                                   .row = &custom.row,
                                                   .childNames = custom.childNames.View()});
    }

    return ResolveRowTargets(out);
}

Result<void> InspectorSource::ResolveRowTargets(Array<InspectorBuildCustom>& customs) noexcept {
    const Span<const InspectorLayoutBuilder::Custom> records = Customs();
    for (usize index = 0; index < customs.Size() && index < records.Size(); ++index) {
        const InspectorLayoutBuilder::Custom& record = records[index];
        if (record.objects.IsEmpty() || !customs[index].shown) {
            continue;
        }

        TargetGroup group{.objects = Array<ObjectHandle>(allocator_), .type = TypeLease{}};
        auto filled = FillGroup(record.objects.View(), record.tag.View(), group);
        if (!filled) {
            return Result<void>::Failure(filled.Error());
        }

        if (!filled.Value()) {
            customs[index].shown = false;
            continue;
        }

        if (auto kept = groups_.TryPushBack(Move(group)); !kept) {
            return kept;
        }

        customs[index].targets = static_cast<uint32>(groups_.Size());
    }

    // 묶음이 다 모인 뒤에 가리킨다(배열이 자라면 옮겨진다).
    for (InspectorBuildCustom& custom : customs) {
        custom.type = custom.targets != 0 ? &groups_[custom.targets - 1].type : nullptr;
    }

    return Result<void>::Success();
}

bool InspectorSource::TakesDoubleClicks() const noexcept {
    for (const InspectorLayoutBuilder::Custom& custom : Customs()) {
        if (custom.row.onDoubleClicked.IsBound()) {
            return true;
        }
    }

    return false;
}

void InspectorSource::DoubleClick(uint64 key) noexcept {
    const CustomCall call(*this);
    const InspectorNode* node = table_.Find(key);
    while (node != nullptr) {
        // 경로 행은 필드 마디라 pathCustom이 기록을 가리킨다.
        const uint32 custom =
            node->pathCustom != InspectorNoCustom ? node->pathCustom : node->custom;
        if (custom != InspectorNoCustom && custom < Customs().Size() &&
            Customs()[custom].row.onDoubleClicked.IsBound()) {
            Customs()[custom].row.onDoubleClicked.Execute();
            return;
        }

        node = node->parent != InspectorNoNode ? &table_.nodes[node->parent] : nullptr;
    }
}

bool InspectorSource::CustomShown(uint32 custom) const noexcept {
    // 부모까지 같은 묶음에서 읽는다(visible이 표를 다시 지으면 번호가 다른 기록을 가리킨다).
    const CustomCall call(*this);
    const Span<const InspectorLayoutBuilder::Custom> customs = Customs();
    for (uint32 at = custom; at != InspectorLayoutBuilder::NoCustomParent;
         at = customs[at].parent) {
        const Delegate<bool()>& visible = customs[at].row.visible;
        if (visible.IsBound() && !visible.Execute()) {
            return false;
        }
    }

    return true;
}

void InspectorSource::ReadCustoms() noexcept {
    // 요청은 실제로 다시 지을 때(SetTargets) 지운다 — 다시 짓지 않는 읽기가 끼어도 남는다.
    if (refreshRequested_) {
        structureChanged_ = true;
    }

    for (uint32 index = 0; index < Customs().Size() && index < customShown_.Size(); ++index) {
        if ((customShown_[index] != 0) != CustomShown(index)) {
            structureChanged_ = true;
            return;
        }
    }
}

bool InspectorSource::PathRowOff(uint32 custom) const noexcept {
    const CustomCall call(*this);
    const InspectorLayoutBuilder::Custom& record = Customs()[custom];
    return !record.field.IsEmpty() && !IsRowOn(record.row);
}

bool InspectorSource::IsRowOn(const InspectorCustomRow& row) const noexcept {
    return (!row.editsTargets || CanEdit()) && (!row.enabled.IsBound() || row.enabled.Execute());
}

void InspectorSource::ReadArrayCounts(uint32 group, PropertyPath path,
                                      InspectorArrayCounts& out) const noexcept {
    // 읽지 못한 대상은 어느 원소 수와도 다른 값으로 섞는다.
    constexpr uint64 UnreadableCount = NumericLimits<uint64>::Max();
    out = InspectorArrayCounts{};
    bool first = true;
    for (const ObjectHandle target : TargetsOf(group)) {
        auto read = PathCount(Registry(), Access(), target, path);
        const uint32 count = read ? static_cast<uint32>(read.Value()) : 0;
        out.least = first || count < out.least ? count : out.least;
        out.hash = HashCombine(out.hash, read ? static_cast<uint64>(count) : UnreadableCount);
        first = false;
    }
}

void InspectorSource::QueryArray(void* user, uint32 group, PropertyPath path,
                                 InspectorArrayCounts& out) noexcept {
    static_cast<const InspectorSource*>(user)->ReadArrayCounts(group, path, out);
}

void InspectorSource::ReadPathRows() noexcept {
    // enabled를 먼저 모두 묻는다(그 안에서 표를 다시 지을 수 있어 마디를 훑는 동안 부르지 않는다).
    for (uint32 index = 0; index < Customs().Size() && index < customOff_.Size(); ++index) {
        const bool off = PathRowOff(index);
        if (index < customOff_.Size()) {
            customOff_[index] = static_cast<uint8>(off);
        }
    }

    for (InspectorPathArray& array : table_.pathArrays) {
        InspectorArrayCounts counts;
        ReadArrayCounts(array.group, table_.PathOf(array), counts);
        array.changed = counts.hash != array.counts;
        structureChanged_ = structureChanged_ || array.changed;
    }

    // 부모가 앞 번호라 한 번 훑기로 상태가 자식에게 이어진다.
    for (InspectorNode& node : table_.nodes) {
        const InspectorNode* parent =
            node.parent != InspectorNoNode ? &table_.nodes[node.parent] : nullptr;
        node.pathStale = parent != nullptr && parent->pathStale;
        node.rowOff = parent != nullptr && parent->rowOff;
        if (node.pathCustom == InspectorNoCustom) {
            continue;
        }

        // 제자리에서 꾸민 행은 꺼진 행의 자식일 수 있다.
        node.rowOff = node.rowOff ||
                      (node.pathCustom < customOff_.Size() && customOff_[node.pathCustom] != 0);
        for (const InspectorPathArray& array : table_.pathArrays) {
            node.pathStale = node.pathStale || (array.custom == node.pathCustom && array.changed);
        }
    }
}

void InspectorSource::ApplyShowAdvanced(ui::PropertyGrid& grid) noexcept {
    if (!advancedPending_) {
        return;
    }

    advancedPending_ = false;
    applyingAdvanced_ = true;
    for (const uint32 root : table_.roots) {
        const InspectorNode& node = table_.nodes[root];
        if (!node.showAdvanced) {
            continue;
        }

        if (auto set = grid.SetAdvancedExpanded(node.key, node.showAdvanced.Value()); !set) {
            Log::Warning(LogInspector,
                         "The Inspector could not expand the advanced rows of {Category} ({Error})",
                         node.persistId.View(), ErrorCodeName(set.Error()));
        }
    }

    applyingAdvanced_ = false;
    for (const InspectorNode& node : table_.nodes) {
        const InspectorLayoutBuilder::Custom* custom = CustomOf(node.key);
        if (custom == nullptr || !custom->group || !custom->expandOnBuild) {
            continue;
        }

        // 검색에 걸러진 묶음은 격자에 없다.
        if (auto set = grid.SetExpanded(node.key, true);
            !set && set.Error() != ErrorCode::NotFound) {
            Log::Warning(LogInspector, "The Inspector could not expand the group {Group} ({Error})",
                         node.persistId.View(), ErrorCodeName(set.Error()));
        }
    }

    // 덮어쓰기를 더한 머리 행을 펼친다(29장 ST6d8 — UE RequestExpandItem, 사용자가 펼친 것처럼
    // 기억한다).
    const uint64 expanded = expandPlatform_;
    expandPlatform_ = 0;
    if (table_.Find(expanded) == nullptr) {
        return;
    }

    if (auto set = grid.SetExpanded(expanded, true); !set) {
        Log::Warning(LogInspector,
                     "The Inspector could not expand the platform overrides of {Field} ({Error})",
                     table_.Find(expanded)->persistId.View(), ErrorCodeName(set.Error()));
    }
}

const InspectorLayoutBuilder::Custom* InspectorSource::CustomOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || node->custom == InspectorNoCustom || node->custom >= Customs().Size()) {
        return nullptr;
    }

    return &Customs()[node->custom];
}

Optional<InspectorSliderRange> InspectorSource::RowSliderRange(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || node->pathCustom == InspectorNoCustom ||
        node->pathCustom >= Customs().Size()) {
        return {};
    }

    return Customs()[node->pathCustom].row.slider;
}

bool InspectorSource::IsAssetOfType(AssetId asset, TypeId base) const noexcept {
    if (!AssetLookupOpen(assets_)) {
        return false;
    }

    auto entry = assets_.assets->Service().Index().FindById(asset);
    if (!entry) {
        return false;
    }

    // 이 편집기가 모르는 형의 에셋은 고를 수 없다(후보 목록과 같다).
    auto lease = Registry().Types().Acquire(entry.Value()->type);
    return lease && MatchesTypeFilter(lease.Value(), base);
}

bool InspectorSource::RowAcceptsAsset(uint64 key, AssetId asset) const noexcept {
    const CustomCall call(*this);
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return true;
    }

    if (node->fieldAsset != TypeId{} && !IsAssetOfType(asset, node->fieldAsset)) {
        return false;
    }

    if (node->pathCustom == InspectorNoCustom || node->pathCustom >= Customs().Size()) {
        return true;
    }

    const Delegate<bool(AssetId)>& accepts = Customs()[node->pathCustom].row.acceptsAsset;
    return !accepts.IsBound() || accepts.Execute(asset);
}

Delegate<bool(AssetId)> InspectorSource::RowAssetGate(uint64 key) const noexcept {
    return Delegate<bool(AssetId)>::CreateLambda(
        [this, key](AssetId asset) noexcept { return RowAcceptsAsset(key, asset); });
}

void InspectorSource::DescribeCustom(const InspectorNode& node,
                                     ui::PropertyGridItem& out) const noexcept {
    if (node.pathCustom != InspectorNoCustom && node.pathCustom < Customs().Size()) {
        // 필드 경로 행은 필드 행 그대로고 검색 글·값 칸 폭만 배치를 따른다(29장 ST6d7). 이름을 바꾼
        // 행은 필드 표시 이름으로도 찾는다.
        const InspectorCustomRow& field = Customs()[node.pathCustom].row;
        out.subduedName = field.subdued;
        out.nameNote = field.nameNote.Clone();
        out.nameWarning = field.nameWarning.Clone();
        out.nameWarningIsError = field.nameWarningIsError;
        out.filterText = field.filterText.SourcePattern();
        if (out.filterText.IsEmpty() && field.name.IsValid()) {
            out.filterText = node.displayName.View();
        }

        if (field.toolTip.IsValid()) {
            out.toolTip = field.toolTip.Clone();
        }

        if (field.valueWidth) {
            out.valueWidth = field.valueWidth;
        }

        if (field.hidesToggle && out.editConditionToggle) {
            out.enabled = out.enabled && !node.conditionOff;
            out.editConditionToggle.Reset();
        }

        return;
    }

    const CustomCall call(*this);
    if (node.custom == InspectorNoCustom || node.custom >= Customs().Size()) {
        return;
    }

    const Delegate<Text()>& currentName = Customs()[node.custom].currentName;
    if (currentName.IsBound()) {
        if (Text name = currentName.Execute(); name.IsValid()) {
            out.displayName = Move(name);
        }
    }

    const InspectorCustomRow& row = Customs()[node.custom].row;
    // 검색 글자는 원문이다(격자 filterText는 문자열 — 내부 이름처럼 번역 화면에서도 영어로 찾는다,
    // 번역한 이름은 격자가 행 label 언어로 찾는다).
    out.filterText = row.filterText.SourcePattern();
    out.internalName = StringView();
    out.readOnly = false;
    out.enabled = IsRowOn(row);
    out.valueWidth = row.valueWidth;
    out.toolTip = row.toolTip.Clone();
    out.subduedName = row.subdued;
    out.nameNote = row.nameNote.Clone();
    out.nameWarning = row.nameWarning.Clone();
    out.nameWarningIsError = row.nameWarningIsError;
    // 되돌리기 화살표는 reset이 있고 resetVisible(비면 참)일 때다(29장 ST6d5 — UE
    // OverrideResetToDefault).
    out.customResetVisible = false;
    if (row.reset.IsBound()) {
        out.customResetVisible = true;
        if (row.resetVisible.IsBound()) {
            out.customResetVisible = row.resetVisible.Execute();
        }
    }
}

bool InspectorSource::ResetCustom(uint64 key) noexcept {
    const CustomCall call(*this);
    const InspectorLayoutBuilder::Custom* custom = CustomOf(key);
    if (custom == nullptr || custom->group) {
        return false;
    }

    const InspectorCustomRow& row = custom->row;
    bool shown = row.reset.IsBound();
    if (shown && row.resetVisible.IsBound()) {
        shown = row.resetVisible.Execute();
    }

    if (!shown || !IsRowOn(row)) {
        Log::Warning(LogInspector, "The Inspector row {Tag} cannot be reset", custom->tag.View());
        return true;
    }

    row.reset.Execute();
    return true;
}

Result<SharedPtr<ui::Element>>
InspectorSource::MakeCustomElement(const InspectorRowFactory& factory, Allocator& allocator,
                                   bool required) const noexcept {
    if (!factory.IsBound()) {
        return required ? Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument)
                        : Result<SharedPtr<ui::Element>>::Success({});
    }

    const CustomCall call(*this);
    auto made = factory.Execute(allocator);
    if (!made) {
        return made;
    }

    if (required && !made.Value()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    return made;
}

Result<SharedPtr<ui::Element>> InspectorSource::AddAfterValue(const InspectorRowFactory& factory,
                                                              const SharedPtr<ui::Element>& value,
                                                              Allocator& allocator) const noexcept {
    auto after = MakeCustomElement(factory, allocator, false);
    if (!after) {
        return after;
    }

    if (!after.Value()) {
        return Result<SharedPtr<ui::Element>>::Success(value);
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto added = row.Value()->TryAddSlot(value, ui::Fill(1.0f));
    if (added) {
        added = row.Value()->TryAddSlot(after.Value(), {.before = InspectorValueButtonGap,
                                                        .alignment = ui::StackAlignment::Center});
    }

    return added ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(added.Error());
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeNameElement(const ui::PropertyGridItem& item,
                                                                Allocator& allocator) noexcept {
    const CustomCall call(*this);
    const InspectorLayoutBuilder::Custom* custom = CustomOf(item.key);
    if (custom == nullptr || custom->group) {
        return Result<SharedPtr<ui::Element>>::Success({});
    }

    return MakeCustomElement(custom->row.makeName, allocator, false);
}

Result<SharedPtr<ui::Element>>
InspectorSource::MakeWholeRowElement(const ui::PropertyGridItem& item,
                                     Allocator& allocator) noexcept {
    const CustomCall call(*this);
    const InspectorLayoutBuilder::Custom* custom = CustomOf(item.key);
    if (custom == nullptr) {
        return Result<SharedPtr<ui::Element>>::Success({});
    }

    return MakeCustomElement(custom->row.makeWholeRow, allocator, false);
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeCategoryHeader(const ui::PropertyGridItem& item,
                                                                   Allocator& allocator) noexcept {
    // 공장이 표를 다시 지어도 기록이 살아 있도록 사본을 쥔다.
    const SharedPtr<Array<InspectorLayoutBuilder::CategoryHeader>> headers = categoryHeaders_;
    const InspectorNode* node = table_.Find(item.key);
    if (!headers || node == nullptr || node->kind != InspectorNodeKind::Category) {
        return Result<SharedPtr<ui::Element>>::Success({});
    }

    // 범주 마디의 displayName은 맨 위 범주 이름이다. 마지막 기록이 이긴다.
    for (usize index = headers->Size(); index > 0; --index) {
        const InspectorLayoutBuilder::CategoryHeader& header = (*headers)[index - 1];
        if (header.category.View() == node->displayName.View()) {
            return MakeCustomElement(header.make, allocator, false);
        }
    }

    return Result<SharedPtr<ui::Element>>::Success({});
}

const InspectorRowMenuItem* InspectorSource::MenuItemOf(uint64 key, usize index) const noexcept {
    const InspectorLayoutBuilder::Custom* custom = CustomOf(key);
    return custom != nullptr && index < custom->menuItems.Size() ? &custom->menuItems[index]
                                                                 : nullptr;
}

bool InspectorSource::CanRunMenuItem(uint64 key, usize index) const noexcept {
    const CustomCall call(*this);
    const InspectorRowMenuItem* item = MenuItemOf(key, index);
    if (item == nullptr) {
        return false;
    }

    const InspectorCustomRow& row = CustomOf(key)->row;
    return IsRowOn(row) && (!item->enabled.IsBound() || item->enabled.Execute());
}

void InspectorSource::RunMenuItem(uint64 key, usize index) noexcept {
    // 활성을 물은 뒤의 묶음을 쥔다(enabled가 표를 다시 지었을 수 있다).
    const bool allowed = CanRunMenuItem(key, index);
    const CustomCall call(*this);
    const InspectorRowMenuItem* item = allowed ? MenuItemOf(key, index) : nullptr;
    // 활성을 묻는 사이 다시 지어 항목이 없어졌을 수 있다.
    if (item == nullptr) {
        Log::Warning(LogInspector, "The Inspector row {Key} cannot run its menu item {Index}", key,
                     index);
        return;
    }

    item->execute.Execute();
}

void InspectorSource::CustomMenuItems(uint64 key, ui::MenuBuilder& menu) noexcept {
    const InspectorLayoutBuilder::Custom* custom = CustomOf(key);
    if (custom == nullptr) {
        return;
    }

    // 항목은 누를 때 키와 번호로 다시 찾는다(메뉴가 열린 채 다시 지을 수 있다).
    for (usize index = 0; index < custom->menuItems.Size(); ++index) {
        menu.AddEntry(custom->menuItems[index].label,
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, key, index]() noexcept { RunMenuItem(key, index); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this, key, index]() noexcept { return CanRunMenuItem(key, index); }),
                       .toolTip = custom->menuItems[index].toolTip.Clone()});
    }
}

} // namespace rocks::editor
