#include <Base/InitializerList.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include "InspectorFieldLookup.h"

namespace rocks::editor {

namespace {

// path가 tools를 점으로 이은 글인지다.
bool IsPathOf(StringView path, Span<const StringView> tools) noexcept {
    usize at = 0;
    for (usize index = 0; index < tools.Size(); ++index) {
        const StringView separator = index == 0 ? StringView() : StringView(".");
        for (const StringView part : {separator, tools[index]}) {
            if (path.ByteCount() - at < part.ByteCount() ||
                path.SliceBytes(at, part.ByteCount()) != part) {
                return false;
            }

            at += part.ByteCount();
        }
    }

    return at == path.ByteCount();
}

constexpr StringView LayoutCategorySeparator = "|";

// 빈 조각이 없는 묶음 경로인지다(빈 조각은 범주 Text를 만들지 못해 짓기 전체가 실패한다).
bool IsGroupPath(StringView path) noexcept {
    return !path.IsEmpty() &&
           !path.StartsWith(LayoutCategorySeparator, StringComparison::CaseSensitive) &&
           !path.EndsWith(LayoutCategorySeparator, StringComparison::CaseSensitive) &&
           !path.Contains("||", StringComparison::CaseSensitive);
}

} // namespace

InspectorLayoutBuilder::InspectorLayoutBuilder(Allocator& allocator, const TypeLease& base,
                                               Span<const ObjectHandle> targets,
                                               ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               StringView instance) noexcept
    : allocator_(allocator), base_(base), targets_(targets), registry_(registry), access_(access),
      instance_(instance), edits_(allocator), sections_(allocator), objectFields_(allocator),
      customs_(allocator) {
}

void InspectorRefreshRequest::Request() const noexcept {
    if (const SharedPtr<InspectorRefreshSignal> signal = signal_.Lock()) {
        signal->request.ExecuteIfBound();
    }
}

bool InspectorRefreshRequest::IsLive() const noexcept {
    const SharedPtr<InspectorRefreshSignal> signal = signal_.Lock();
    return signal && signal->request.IsBound();
}

Result<void> InspectorLayoutBuilder::EditCategory(StringView name,
                                                  InspectorCategoryPriority priority,
                                                  Text displayName) noexcept {
    return Record(EditKind::Category, name, priority, Move(displayName));
}

Result<void> InspectorLayoutBuilder::SetCategoryHeader(StringView category,
                                                       InspectorRowFactory make) noexcept {
    if (!make.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto recorded =
            Record(EditKind::CategoryHeader, category, InspectorCategoryPriority::Default, Text());
        !recorded) {
        return recorded;
    }

    edits_[edits_.Size() - 1].header = Move(make);
    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::SetShowAdvanced(StringView category, bool expanded) noexcept {
    if (auto recorded =
            Record(EditKind::ShowAdvanced, category, InspectorCategoryPriority::Default, Text());
        !recorded) {
        return recorded;
    }

    edits_[edits_.Size() - 1].expanded = expanded;
    return Result<void>::Success();
}

Optional<bool> InspectorLayoutBuilder::ShowAdvancedOf(StringView category) const noexcept {
    const Edit* const edit = LastEdit(EditKind::ShowAdvanced, category);
    return edit != nullptr ? Optional<bool>(edit->expanded) : Optional<bool>();
}

Result<void> InspectorLayoutBuilder::SetInitiallyCollapsed(StringView category) noexcept {
    return Record(EditKind::CollapsedCategory, category, InspectorCategoryPriority::Default,
                  Text());
}

bool InspectorLayoutBuilder::IsInitiallyCollapsed(StringView category) const noexcept {
    for (const Edit& edit : edits_) {
        if (edit.kind == EditKind::CollapsedCategory && edit.name.View() == category) {
            return true;
        }
    }

    return false;
}

Result<void> InspectorLayoutBuilder::TakeCategoryHeaders(Array<CategoryHeader>& out) noexcept {
    // 이름 사본을 먼저 만든다(공장은 실패할 일이 남지 않은 뒤 옮긴다).
    const usize first = out.Size();
    for (const Edit& edit : edits_) {
        if (edit.kind != EditKind::CategoryHeader) {
            continue;
        }

        CategoryHeader header{.category = String(allocator_)};
        auto recorded = header.category.TryAssign(edit.name.View());
        if (recorded) {
            recorded = out.TryPushBack(Move(header));
        }

        if (!recorded) {
            (void)out.TryRemoveAt(first, out.Size() - first);
            return recorded;
        }
    }

    usize next = first;
    for (Edit& edit : edits_) {
        if (edit.kind == EditKind::CategoryHeader) {
            out[next++].make = Move(edit.header);
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::HideCategory(StringView name) noexcept {
    return Record(EditKind::HiddenCategory, name, InspectorCategoryPriority::Default, Text());
}

Result<void> InspectorLayoutBuilder::HideField(StringView toolName) noexcept {
    return Record(EditKind::HiddenField, toolName, InspectorCategoryPriority::Default, Text());
}

Result<void> InspectorLayoutBuilder::RestrictFieldClass(StringView toolName, TypeId base) noexcept {
    if (base == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Record(EditKind::FieldClass, toolName, InspectorCategoryPriority::Default, Text(), base);
}

Result<void>
InspectorLayoutBuilder::FilterFieldClasses(StringView toolName,
                                           Delegate<bool(const TypeLease&)>&& accepts) noexcept {
    if (!accepts.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto kept = SharedPtr<Delegate<bool(const TypeLease&)>>::TryMake(allocator_);
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    if (auto recorded = Record(EditKind::FieldClassFilter, toolName,
                               InspectorCategoryPriority::Default, Text());
        !recorded) {
        return recorded;
    }

    *kept.Value() = Move(accepts);
    edits_[edits_.Size() - 1].classFilter = Move(kept.Value());
    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::RestrictFieldAsset(StringView toolName, TypeId base) noexcept {
    if (base == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Record(EditKind::FieldAsset, toolName, InspectorCategoryPriority::Default, Text(), base);
}

Result<void> InspectorLayoutBuilder::SetFieldToggle(StringView toolName,
                                                    InspectorFieldToggle&& toggle) noexcept {
    if (!toggle.state.IsBound() || !toggle.change.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto kept = SharedPtr<InspectorFieldToggle>::TryMake(allocator_);
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    if (auto recorded =
            Record(EditKind::FieldToggle, toolName, InspectorCategoryPriority::Default, Text());
        !recorded) {
        return recorded;
    }

    *kept.Value() = Move(toggle);
    edits_[edits_.Size() - 1].toggle = Move(kept.Value());
    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::SetFieldNote(StringView toolName, Text note) noexcept {
    if (note.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Record(EditKind::FieldNote, toolName, InspectorCategoryPriority::Default, Move(note));
}

Result<void> InspectorLayoutBuilder::SetFieldOptions(StringView path,
                                                     InspectorFieldOptions&& options) noexcept {
    if (!options.list.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto kept = SharedPtr<InspectorFieldOptions>::TryMake(allocator_);
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    if (auto recorded =
            Record(EditKind::FieldOptions, path, InspectorCategoryPriority::Default, Text());
        !recorded) {
        return recorded;
    }

    *kept.Value() = Move(options);
    edits_[edits_.Size() - 1].options = Move(kept.Value());
    return Result<void>::Success();
}

const InspectorLayoutBuilder::Edit*
InspectorLayoutBuilder::LastEdit(EditKind kind, StringView name) const noexcept {
    for (usize index = edits_.Size(); index > 0; --index) {
        const Edit& edit = edits_[index - 1];
        if (edit.kind == kind && edit.name.View() == name) {
            return &edit;
        }
    }

    return nullptr;
}

SharedPtr<InspectorFieldToggle>
InspectorLayoutBuilder::FieldToggleOf(StringView toolName) const noexcept {
    const Edit* const edit = LastEdit(EditKind::FieldToggle, toolName);
    return edit != nullptr ? edit->toggle : SharedPtr<InspectorFieldToggle>();
}

SharedPtr<InspectorFieldOptions>
InspectorLayoutBuilder::FieldOptionsOf(Span<const StringView> tools) const noexcept {
    for (usize index = edits_.Size(); index > 0; --index) {
        const Edit& edit = edits_[index - 1];
        if (edit.kind == EditKind::FieldOptions && IsPathOf(edit.name.View(), tools)) {
            return edit.options;
        }
    }

    return {};
}

const Text* InspectorLayoutBuilder::FieldNoteOf(StringView toolName) const noexcept {
    const Edit* const edit = LastEdit(EditKind::FieldNote, toolName);
    return edit != nullptr ? &edit->displayName : nullptr;
}

Result<void> InspectorLayoutBuilder::Record(EditKind kind, StringView name,
                                            InspectorCategoryPriority priority, Text displayName,
                                            TypeId type) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (edits_.Size() >= InspectorMaxLayoutEdits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Edit edit{.kind = kind,
              .priority = priority,
              .name = String(allocator_),
              .displayName = Move(displayName),
              .type = type};
    if (auto named = edit.name.TryAssign(name); !named) {
        return named;
    }

    return edits_.TryPushBack(Move(edit));
}

InspectorCategoryPriority InspectorLayoutBuilder::PriorityOf(StringView category) const noexcept {
    return FindPriority(category).ValueOr(InspectorCategoryPriority::Default);
}

Optional<InspectorCategoryPriority>
InspectorLayoutBuilder::FindPriority(StringView category) const noexcept {
    const Edit* const edit = LastEdit(EditKind::Category, category);
    return edit != nullptr ? Optional<InspectorCategoryPriority>(edit->priority)
                           : Optional<InspectorCategoryPriority>();
}

const Text* InspectorLayoutBuilder::CategoryDisplayNameOf(StringView category) const noexcept {
    // 비지 않은 표시 이름의 마지막 기록이 이긴다(우선순위만 바꾼 파생 배치가 부모 이름을 지우지
    // 않는다).
    for (usize index = edits_.Size(); index > 0; --index) {
        const Edit& edit = edits_[index - 1];
        if (edit.kind == EditKind::Category && edit.name.View() == category &&
            !edit.displayName.IsEmpty()) {
            return &edit.displayName;
        }
    }

    return nullptr;
}

bool InspectorLayoutBuilder::IsCategoryHidden(StringView category) const noexcept {
    for (const Edit& edit : edits_) {
        if (edit.kind == EditKind::HiddenCategory && edit.name.View() == category) {
            return true;
        }
    }

    return false;
}

bool InspectorLayoutBuilder::IsFieldHidden(StringView toolName) const noexcept {
    for (const Edit& edit : edits_) {
        if (edit.kind == EditKind::HiddenField && edit.name.View() == toolName) {
            return true;
        }
    }

    return false;
}

TypeId InspectorLayoutBuilder::FieldClassOf(StringView toolName) const noexcept {
    const Edit* const edit = LastEdit(EditKind::FieldClass, toolName);
    return edit != nullptr ? edit->type : TypeId{};
}

SharedPtr<Delegate<bool(const TypeLease&)>>
InspectorLayoutBuilder::FieldClassFilterOf(StringView toolName) const noexcept {
    const Edit* const edit = LastEdit(EditKind::FieldClassFilter, toolName);
    return edit != nullptr ? edit->classFilter : SharedPtr<Delegate<bool(const TypeLease&)>>();
}

TypeId InspectorLayoutBuilder::FieldAssetOf(StringView toolName) const noexcept {
    const Edit* const edit = LastEdit(EditKind::FieldAsset, toolName);
    return edit != nullptr ? edit->type : TypeId{};
}

Result<void>
InspectorLayoutBuilder::AddObjectSection(const InspectorObjectSection& section) noexcept {
    if (section.category.IsEmpty() || section.field.IsEmpty() || section.objects.IsEmpty() ||
        section.rows.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const InspectorSectionRow& row : section.rows) {
        if (row.member.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (sections_.Size() >= InspectorMaxObjectSections ||
        section.rows.Size() > InspectorMaxSectionRows ||
        section.objects.Size() > InspectorMaxTargets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Section recorded{.category = String(allocator_),
                     .objects = Array<ObjectHandle>(allocator_),
                     .field = String(allocator_),
                     .rows = Array<SectionRow>(allocator_)};
    if (auto named = recorded.category.TryAssign(section.category); !named) {
        return named;
    }

    if (auto named = recorded.field.TryAssign(section.field); !named) {
        return named;
    }

    if (auto copied = recorded.objects.TryAppend(section.objects); !copied) {
        return copied;
    }

    for (const InspectorSectionRow& row : section.rows) {
        SectionRow copy{
            .member = String(allocator_), .name = row.name, .keepsRatio = row.keepsRatio};
        if (auto named = copy.member.TryAssign(row.member); !named) {
            return named;
        }

        if (auto pushed = recorded.rows.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return sections_.TryPushBack(Move(recorded));
}

Result<void> InspectorLayoutBuilder::AddObjectFields(const InspectorObjectFields& fields) noexcept {
    if (fields.field.IsEmpty() || fields.objects.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!instance_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize field = FindFieldByToolName(base_.Schema(), fields.field);
    if (field == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (const ObjectFields& recorded : objectFields_) {
        if (recorded.field == field) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (objectFields_.Size() >= InspectorMaxObjectFields ||
        fields.objects.Size() > InspectorMaxTargets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ObjectFields recorded{.field = field, .objects = Array<ObjectHandle>(allocator_)};
    if (auto copied = recorded.objects.TryAppend(fields.objects); !copied) {
        return copied;
    }

    return objectFields_.TryPushBack(Move(recorded));
}

Result<void> InspectorLayoutBuilder::SortCategories(Span<const StringView> names) noexcept {
    for (const StringView name : names) {
        if (name.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (edits_.Size() + names.Size() + 1 > InspectorMaxLayoutEdits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 시작 기록 뒤 이름들이다(이름 없는 시작 기록은 Record를 거치지 않는다 — 빈 이름 검사).
    const Marker mark = Mark();
    Edit start{.kind = EditKind::SortStart, .name = String(allocator_)};
    if (auto pushed = edits_.TryPushBack(Move(start)); !pushed) {
        return pushed;
    }

    for (const StringView name : names) {
        if (auto recorded =
                Record(EditKind::SortedCategory, name, InspectorCategoryPriority::Default, Text());
            !recorded) {
            Rollback(mark);
            return recorded;
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::SortedCategories(Array<StringView>& out) const noexcept {
    out.Clear();
    usize start = edits_.Size();
    for (usize index = edits_.Size(); index > 0; --index) {
        if (edits_[index - 1].kind == EditKind::SortStart) {
            start = index;
            break;
        }
    }

    for (usize index = start; index < edits_.Size(); ++index) {
        if (edits_[index].kind == EditKind::SortedCategory) {
            if (auto pushed = out.TryPushBack(edits_[index].name.View()); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::CheckFieldRow(const InspectorCustomRow& row) noexcept {
    // 필드 행이 이미 갖는 동작이라 함께 주면 어느 쪽인지 모호하다(29장 ST6d7). 값 칸만 바꿀 수
    // 있다.
    const bool factories = row.makeName.IsBound() || row.makeWholeRow.IsBound();
    const bool copies = row.copy.IsBound() || row.canCopy.IsBound();
    const bool pastes = row.paste.IsBound() || row.canPaste.IsBound();
    const bool resets = row.reset.IsBound() || row.resetVisible.IsBound();
    if (factories || copies || pastes || resets || !row.menuItems.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void>
InspectorLayoutBuilder::CheckMenuItems(Span<const InspectorRowMenuItem> items) noexcept {
    for (const InspectorRowMenuItem& item : items) {
        if (!item.label.IsValid() || !item.execute.IsBound()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return items.Size() > InspectorMaxRowMenuItems
               ? Result<void>::Failure(ErrorCode::CapacityExceeded)
               : Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::CheckCustomRow(const InspectorCustomRow& row,
                                                    bool needsFactory) noexcept {
    // '/'는 persistId 구분자다.
    if (row.tag.IsEmpty() || row.tag.Contains("/")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (row.objects.Size() > InspectorMaxTargets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!row.fieldGroup.IsEmpty() &&
        (!row.field.IsEmpty() || row.afterFields || !IsGroupPath(row.fieldGroup))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 필드 경로 행은 빈 이름이면 필드 표시 이름이다.
    if (!row.field.IsEmpty()) {
        return CheckFieldRow(row);
    }

    // 값을 배치가 대는 행에는 대상도, 필드 칸의 모양도 뜻이 없다.
    if (!row.objects.IsEmpty() || row.slider || !row.childNames.IsEmpty() ||
        row.acceptsAsset.IsBound() || row.hidesToggle || row.hidesValueActions ||
        row.makeAfterValue.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름 없는 마디는 짓기 전체를 실패시킨다(InspectorBuilder — 행 이름 Text 필수).
    if (!row.name.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (needsFactory && !row.makeValue.IsBound() && !row.makeWholeRow.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return CheckMenuItems(row.menuItems);
}

Result<void> InspectorLayoutBuilder::CheckCustomCategory(StringView category) noexcept {
    // 맨 위 범주 이름만 받는다(범주 경로 "A|B"는 짓기가 새 맨 위 범주로 만든다).
    if (category.IsEmpty() || category.Contains("|")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::TakeCustoms(Array<Custom>& out) noexcept {
    if (auto reserved = out.TryReserve(out.Size() + customs_.Size()); !reserved) {
        return reserved;
    }

    for (Custom& custom : customs_) {
        // 예약했으므로 실패하지 않는다.
        (void)out.TryPushBack(Move(custom));
    }

    customs_.Clear();
    return Result<void>::Success();
}

bool InspectorLayoutBuilder::HasCustomTag(StringView category, StringView tag) const noexcept {
    for (const Custom& custom : customs_) {
        if ((custom.group || custom.parent == NoCustomParent) &&
            custom.category.View() == category && custom.tag.View() == tag) {
            return true;
        }
    }

    return false;
}

uint32 InspectorLayoutBuilder::FindCustomGroup(StringView category, StringView tag) const noexcept {
    for (usize index = 0; index < customs_.Size(); ++index) {
        const Custom& custom = customs_[index];
        if (custom.group && custom.category.View() == category && custom.tag.View() == tag) {
            return static_cast<uint32>(index);
        }
    }

    return NoCustomParent;
}

bool InspectorLayoutBuilder::HasChildTag(uint32 parent, StringView tag) const noexcept {
    for (const Custom& custom : customs_) {
        if (custom.parent == parent && custom.tag.View() == tag) {
            return true;
        }
    }

    return false;
}

usize InspectorLayoutBuilder::CustomRowCount() const noexcept {
    usize count = 0;
    for (const Custom& custom : customs_) {
        count += custom.group || custom.inPlace ? 0 : 1;
    }

    return count;
}

usize InspectorLayoutBuilder::CustomGroupCount() const noexcept {
    usize count = 0;
    for (const Custom& custom : customs_) {
        count += custom.group ? 1 : 0;
    }

    return count;
}

void InspectorLayoutBuilder::MoveRow(InspectorCustomRow&& from, Custom& to) noexcept {
    for (InspectorRowMenuItem& item : from.menuItems) {
        // 호출자가 예약했으므로 실패하지 않는다.
        (void)to.menuItems.TryPushBack(Move(item));
    }

    for (Text& name : from.childNames) {
        (void)to.childNames.TryPushBack(Move(name));
    }

    // tag·field·묶음 경로는 기록의 String이, 객체와 메뉴 항목은 기록의 배열이 쥔다(호출자 저장소를
    // 가리키지 않는다).
    to.row = Move(from);
    to.row.tag = StringView{};
    to.row.field = StringView{};
    to.row.fieldGroup = StringView{};
    to.row.objects = {};
    to.row.menuItems = {};
    to.row.childNames = {};
}

Result<void> InspectorLayoutBuilder::AddCustomRow(StringView category,
                                                  InspectorCustomRow&& row) noexcept {
    if (auto checked = CheckCustomCategory(category); !checked) {
        return checked;
    }

    if (auto checked = CheckCustomRow(row, true); !checked) {
        return checked;
    }

    if (HasCustomTag(category, row.tag)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (CustomRowCount() >= InspectorMaxCustomRows) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Custom custom{.category = String(allocator_),
                  .tag = String(allocator_),
                  .field = String(allocator_),
                  .groupPath = String(allocator_),
                  .menuItems = Array<InspectorRowMenuItem>(allocator_),
                  .objects = Array<ObjectHandle>(allocator_),
                  .childNames = Array<Text>(allocator_)};
    if (auto named = custom.category.TryAssign(category); !named) {
        return named;
    }

    if (auto tagged = custom.tag.TryAssign(row.tag); !tagged) {
        return tagged;
    }

    if (auto kept = custom.field.TryAssign(row.field); !kept) {
        return kept;
    }

    if (!row.fieldGroup.IsEmpty()) {
        const StringView parts[] = {category, LayoutCategorySeparator, row.fieldGroup};
        for (const StringView part : parts) {
            if (auto kept = custom.groupPath.TryAppend(part); !kept) {
                return kept;
            }
        }
    }

    if (auto reserved = custom.menuItems.TryReserve(row.menuItems.Size()); !reserved) {
        return reserved;
    }

    if (auto copied = custom.objects.TryAppend(row.objects); !copied) {
        return copied;
    }

    if (auto reserved = custom.childNames.TryReserve(row.childNames.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = customs_.TryEnsureCapacity(customs_.Size() + 1); !reserved) {
        return reserved;
    }

    // 실패할 일이 남지 않은 뒤 옮긴다(실패하면 row는 그대로다).
    MoveRow(Move(row), custom);
    return customs_.TryPushBack(Move(custom));
}

Result<void> InspectorLayoutBuilder::AddCustomGroup(StringView category,
                                                    InspectorCustomGroup&& group) noexcept {
    if (auto checked = CheckCustomCategory(category); !checked) {
        return checked;
    }

    // 머리 행은 이름만 있어도 된다(격자 Group 항목 — 한 행 전체는 선택).
    InspectorCustomRow header;
    header.tag = group.tag;
    header.name = group.name.Clone();
    if (auto checked = CheckCustomRow(header, false); !checked) {
        return checked;
    }

    if (auto checked = CheckMenuItems(group.menuItems); !checked) {
        return checked;
    }

    // 자리는 맨 위 묶음이 정한다.
    if (group.afterFields && !group.parent.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < group.rows.Size(); ++index) {
        if (auto checked = CheckCustomRow(group.rows[index], true); !checked) {
            return checked;
        }

        // 자리와 범주는 묶음의 것이다.
        const InspectorCustomRow& child = group.rows[index];
        if (child.afterFields || !child.fieldGroup.IsEmpty() || !child.categoryName.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (group.rows[other].tag == group.rows[index].tag) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    const uint32 outer =
        group.parent.IsEmpty() ? NoCustomParent : FindCustomGroup(category, group.parent);
    if (!group.parent.IsEmpty() && outer == NoCustomParent) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (HasCustomTag(category, group.tag) ||
        (outer != NoCustomParent && HasChildTag(outer, group.tag))) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (CustomGroupCount() >= InspectorMaxCustomGroups ||
        CustomRowCount() + group.rows.Size() > InspectorMaxCustomRows) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 이름 사본을 먼저 모두 만든다(옮기기 전에 할당 실패를 끝낸다).
    Array<Custom> made(allocator_);
    if (auto reserved = made.TryReserve(group.rows.Size() + 1); !reserved) {
        return reserved;
    }

    for (usize index = 0; index <= group.rows.Size(); ++index) {
        const StringView tag = index == 0 ? group.tag : group.rows[index - 1].tag;
        Custom custom{.category = String(allocator_),
                      .tag = String(allocator_),
                      .field = String(allocator_),
                      .groupPath = String(allocator_),
                      .menuItems = Array<InspectorRowMenuItem>(allocator_),
                      .objects = Array<ObjectHandle>(allocator_),
                      .childNames = Array<Text>(allocator_)};
        if (auto named = custom.category.TryAssign(category); !named) {
            return named;
        }

        if (auto tagged = custom.tag.TryAssign(tag); !tagged) {
            return tagged;
        }

        const StringView field = index == 0 ? StringView() : group.rows[index - 1].field;
        if (auto kept = custom.field.TryAssign(field); !kept) {
            return kept;
        }

        if (index != 0) {
            if (auto copied = custom.objects.TryAppend(group.rows[index - 1].objects); !copied) {
                return copied;
            }

            const usize childNames = group.rows[index - 1].childNames.Size();
            if (auto reserved = custom.childNames.TryReserve(childNames); !reserved) {
                return reserved;
            }
        }

        const usize menuItems =
            index == 0 ? group.menuItems.Size() : group.rows[index - 1].menuItems.Size();
        if (auto reserved = custom.menuItems.TryReserve(menuItems); !reserved) {
            return reserved;
        }

        if (auto pushed = made.TryPushBack(Move(custom)); !pushed) {
            return pushed;
        }
    }

    if (auto reserved = customs_.TryEnsureCapacity(customs_.Size() + made.Size()); !reserved) {
        return reserved;
    }

    const auto groupIndex = static_cast<uint32>(customs_.Size());
    made[0].group = true;
    made[0].parent = outer;
    made[0].initiallyCollapsed = group.initiallyCollapsed;
    made[0].expandOnBuild = group.expandOnBuild;
    made[0].currentName = Move(group.currentName);
    made[0].row.name = Move(group.name);
    made[0].row.filterText = Move(group.filterText);
    made[0].row.advanced = group.advanced;
    made[0].row.afterFields = group.afterFields;
    made[0].row.makeWholeRow = Move(group.makeWholeRow);
    made[0].row.copy = Move(group.copy);
    made[0].row.canCopy = Move(group.canCopy);
    made[0].row.paste = Move(group.paste);
    made[0].row.canPaste = Move(group.canPaste);
    for (InspectorRowMenuItem& item : group.menuItems) {
        // 예약했으므로 실패하지 않는다.
        (void)made[0].menuItems.TryPushBack(Move(item));
    }

    for (usize index = 0; index < group.rows.Size(); ++index) {
        Custom& child = made[index + 1];
        child.parent = groupIndex;
        MoveRow(Move(group.rows[index]), child);
    }

    for (Custom& custom : made) {
        // 예약했으므로 실패하지 않는다.
        (void)customs_.TryPushBack(Move(custom));
    }

    return Result<void>::Success();
}

Result<void> InspectorLayoutBuilder::EditField(StringView path,
                                               InspectorFieldEdit&& edit) noexcept {
    // 원소만 숨기면 나머지 원소의 번호가 어긋나 보인다.
    if (path.IsEmpty() || (edit.hidden && path.EndsWith("]"))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize edits = 0;
    for (const Custom& custom : customs_) {
        if (!custom.inPlace) {
            continue;
        }

        if (custom.field.View() == path) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        ++edits;
    }

    if (edits >= InspectorMaxFieldEdits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Custom custom{.category = String(allocator_),
                  .tag = String(allocator_),
                  .field = String(allocator_),
                  .groupPath = String(allocator_),
                  .inPlace = true,
                  .hidden = edit.hidden,
                  .menuItems = Array<InspectorRowMenuItem>(allocator_),
                  .objects = Array<ObjectHandle>(allocator_),
                  .childNames = Array<Text>(allocator_)};
    if (auto kept = custom.field.TryAssign(path); !kept) {
        return kept;
    }

    if (auto reserved = customs_.TryEnsureCapacity(customs_.Size() + 1); !reserved) {
        return reserved;
    }

    // 실패할 일이 남지 않은 뒤 옮긴다.
    custom.row.name = Move(edit.name);
    custom.row.toolTip = Move(edit.toolTip);
    custom.row.nameNote = Move(edit.nameNote);
    custom.row.nameWarning = Move(edit.nameWarning);
    custom.row.nameWarningIsError = edit.nameWarningIsError;
    custom.row.subdued = edit.subdued;
    custom.row.slider = edit.slider;
    custom.row.enabled = Move(edit.enabled);
    custom.row.acceptsAsset = Move(edit.acceptsAsset);
    custom.row.makeAfterValue = Move(edit.makeAfterValue);
    return customs_.TryPushBack(Move(custom));
}

void InspectorLayoutBuilder::Rollback(Marker mark) noexcept {
    // 범위 안 삭제라 실패하지 않는다.
    if (mark.edits < edits_.Size()) {
        (void)edits_.TryRemoveAt(mark.edits, edits_.Size() - mark.edits);
    }

    if (mark.sections < sections_.Size()) {
        (void)sections_.TryRemoveAt(mark.sections, sections_.Size() - mark.sections);
    }

    if (mark.objectFields < objectFields_.Size()) {
        (void)objectFields_.TryRemoveAt(mark.objectFields,
                                        objectFields_.Size() - mark.objectFields);
    }

    if (mark.customs < customs_.Size()) {
        (void)customs_.TryRemoveAt(mark.customs, customs_.Size() - mark.customs);
    }
}

} // namespace rocks::editor
