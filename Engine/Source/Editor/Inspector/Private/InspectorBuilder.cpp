#include "InspectorBuilder.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/StringBuilder.h>
#include <Inspector/InspectorClassLayout.h>
#include <Localization/Loc.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorCategories.h>
#include <Object/EditorDisplayText.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueText.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

namespace rocks::editor {

namespace {

// 키 씨앗 표지다(범주 경로와 필드 경로가 같은 해시 입력에서 겹치지 않게 — 29.4절 2).
constexpr uint64 CategoryKeyTag = 0x43415447ull;
constexpr uint64 FieldKeyTag = 0x4649454cull;
// 범주 경로 마디 구분자(UiToolkit 7.3 (d))·범주 목록 구분자(EditorMetadata 2.9절)·persistId
// 구분자다.
constexpr StringView CategorySeparator = "|";
constexpr char CategoryListSeparator = ';';
constexpr StringView PersistSeparator = "/";
// 객체 구획 행 persistId의 필드·멤버 사이 글자다("relativeTransform.translation").
constexpr StringView SectionMemberSeparator = ".";
// 원소 행 상한 뒤 남은 원소 수 행(More)의 키 씨앗 표지·persistId 끝 마디·표시 이름 끝이다
// (29.4절 2 — "{Count} more elements").
constexpr uint64 MoreKeyTag = 0x4d4f5245ull;
// 사용자 정의 행·묶음 키 씨앗 표시다(29장 ST6d4 — "CUST").
constexpr uint64 CustomKeyTag = 0x43555354ull;
// 필드 경로 행 키 씨앗 표시다(29장 ST6d7 — "PATH").
constexpr uint64 PathKeyTag = 0x50415448ull;
// 제자리에서 꾸미는 기록의 Warning 표시다(29장 ST6d25 — "EDIT").
constexpr uint64 EditKeyTag = 0x45444954ull;
// 객체 필드 묶음 행의 키 씨앗 표지다(47장 CT2 — "INST").
constexpr uint64 InstanceKeyTag = 0x494e5354ull;
// 고급 필드를 모은 묶음 행의 키 씨앗 표지("ADVN")와 persistId 끝 글자다.
constexpr uint64 AdvancedKeyTag = 0x4144564eull;
constexpr StringView AdvancedPersistSuffix = ".advanced";
constexpr StringView MorePersistName = "more";
// 남은 원소 수 행의 표시 문구다(Docs/Design/Localization 6.2절 LZ5a3b1).
constexpr TextLiteral MoreElementsText = Loc(
    "Inspector.Rows.MoreElements", "{Count, plural, one {# more element} other {# more elements}}");

StringView BuilderTextView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

Span<const char> SpanOf(StringView text) noexcept {
    return Span<const char>(text.Data(), text.ByteCount());
}

// out을 parts(StringView로 바뀌는 값)를 차례로 이은 글자로 바꾼다(parts는 out을 가리키지 않는다).
template <class... Parts>
Result<void> AssignJoined(String& out, const Parts&... parts) noexcept {
    out.Clear();
    const StringView views[] = {StringView(parts)...};
    for (const StringView part : views) {
        if (auto appended = out.TryAppend(part); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// Map 키 글자의 빈 값 표기다(null ClassRef·Soft 참조 키, None Name 키 — UE "None").
constexpr StringView NoneKeyText = "None";

// Set·Map 필드인지다(원소가 키로 놓인다 — 29장 ST6b3b 세부 4).
bool IsKeyedField(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Set || field.value.kind == ValueKind::Map;
}

// 배열·정적 배열·Set·Map 필드인지다(Container 마디 — 29장 ST6b3b 세부 3·4).
bool IsContainerField(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Array || field.value.kind == ValueKind::StaticArray ||
           IsKeyedField(field);
}

// 마디로 보이는 필드인지다: 노출(Edit·DisplayOnly)된 단일 값·struct·배열·정적 배열·Set·Map·
// Optional·InstancedStruct 필드. Event·노출 없음·Opaque는 아니다.
bool IsShownField(const FieldSchema& field) noexcept {
    if (field.kind == FieldKind::Event || field.editor == nullptr ||
        field.editor->exposure == EditExposure::None) {
        return false;
    }

    // 인라인 토글 bool은 자기 행이 없다(짝 필드 행의 체크 상자 — EditorMetadata 3.5절).
    if (HasFlag(field.editor->flags, FieldEditFlags::InlineToggle)) {
        return false;
    }

    // PropertyBag은 읽기 전용 요약 행이다(리플렉션 28.6절 B9n4b — 묶음 편집기는 StateTree 편집
    // 단계).
    return field.value.kind == ValueKind::Struct || field.value.kind == ValueKind::Optional ||
           field.value.kind == ValueKind::InstancedStruct ||
           field.value.kind == ValueKind::PropertyBag || IsContainerField(field) ||
           HasValueKindProperty(field.value.kind, ValueKindProperty::WholeFieldValue);
}

// bool 연산만 쓰는 편집 조건 식을 그 bool 필드 값 toggle로 계산한다(29장 ST6c1 세부 5). 다른
// 연산이 있거나 표가 깨졌으면 값 없음이다.
Optional<bool> EvaluateToggleProgram(Span<const EditConditionOp> ops, bool toggle) noexcept {
    bool stack[MaxEditConditionOps];
    usize depth = 0;
    for (const EditConditionOp& op : ops) {
        if (depth >= MaxEditConditionOps) {
            return {};
        }

        switch (op.code) {
        case EditConditionOpCode::LoadField:
            stack[depth++] = toggle;
            break;
        case EditConditionOpCode::PushBool:
            stack[depth++] = op.boolean;
            break;
        case EditConditionOpCode::Not:
            if (depth < 1) {
                return {};
            }

            stack[depth - 1] = !stack[depth - 1];
            break;
        case EditConditionOpCode::Equal:
        case EditConditionOpCode::NotEqual:
        case EditConditionOpCode::And:
        case EditConditionOpCode::Or: {
            if (depth < 2) {
                return {};
            }

            const bool right = stack[--depth];
            const bool left = stack[depth - 1];
            switch (op.code) {
            case EditConditionOpCode::Equal:
                stack[depth - 1] = left == right;
                break;
            case EditConditionOpCode::NotEqual:
                stack[depth - 1] = left != right;
                break;
            case EditConditionOpCode::And:
                stack[depth - 1] = left && right;
                break;
            default:
                stack[depth - 1] = left || right;
                break;
            }

            break;
        }
        default:
            return {};
        }
    }

    if (depth != 1) {
        return {};
    }

    return stack[0];
}

// field의 EnableIf가 owner의 인라인 토글 bool 하나만 읽는 bool 식이면 그 bool 필드다(29장 ST6c1
// 세부 5 — UE GetSingleBoolProperty). whenTrue는 그 bool이 참일 때 식 값이다. NoInlineToggle,
// 다른 필드·함수·숫자 연산, 그 bool에 따라 바뀌지 않는 식은 토글이 아니다(null).
const FieldSchema* InlineToggleOf(const FieldSchema& field, const TypeSchema& owner,
                                  bool& whenTrue) noexcept {
    const FieldEditorMeta& meta = *field.editor;
    if (HasFlag(meta.flags, FieldEditFlags::NoInlineToggle) || meta.enableIf.ops.IsEmpty()) {
        return nullptr;
    }

    Guid toggleId{};
    for (const EditConditionOp& op : meta.enableIf.ops) {
        if (op.code != EditConditionOpCode::LoadField) {
            continue;
        }

        if (toggleId == Guid{}) {
            toggleId = op.field;
        } else if (toggleId != op.field) {
            return nullptr;
        }
    }

    if (toggleId == Guid{}) {
        return nullptr;
    }

    const FieldSchema* toggle = nullptr;
    for (const FieldSchema& candidate : owner.fields) {
        if (candidate.id == toggleId) {
            toggle = &candidate;
            break;
        }
    }

    if (toggle == nullptr || toggle->editor == nullptr || toggle->value.kind != ValueKind::Bool ||
        !HasFlag(toggle->editor->flags, FieldEditFlags::InlineToggle)) {
        return nullptr;
    }

    const Optional<bool> on = EvaluateToggleProgram(meta.enableIf.ops, true);
    const Optional<bool> off = EvaluateToggleProgram(meta.enableIf.ops, false);
    if (!on || !off || on.Value() == off.Value()) {
        return nullptr;
    }

    whenTrue = on.Value();
    return toggle;
}

// 원소 행 표시 이름·persistId 끝 마디다(번호 — UE FItemPropertyNode FText::AsNumber).
Result<void> AppendIndex(String& out, uint32 index) noexcept {
    char digits[16];
    usize count = 0;
    do {
        digits[count++] = static_cast<char>('0' + index % 10);
        index /= 10;
    } while (index != 0);

    while (count > 0) {
        if (auto appended = out.TryAppend(StringView(&digits[--count], 1)); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 범주 경로의 첫 마디다.
StringView TopCategory(StringView path) noexcept {
    StringView left;
    StringView right;
    if (path.Split(CategorySeparator, left, right, StringComparison::CaseSensitive)) {
        return left;
    }

    return path;
}

// order(항목 번호 — 선언 순서)를 DisplayAfter로 다시 놓는다(EditorMetadata 2장 DisplayAfter — 같은
// 목록 안 대상 뒤, 같은 대상을 고른 항목끼리는 선언 순서). 대상이 목록에 없으면 제자리다. 서로를
// 가리키는 고리는 남은 순서대로 끝에 둔다.
template <class FieldAt>
Result<void> ApplyDisplayAfter(Array<uint32>& order, const FieldAt& fieldAt,
                               Allocator& allocator) noexcept {
    auto inOrder = [&](Guid id) noexcept {
        for (const uint32 item : order) {
            if (fieldAt(item).id == id) {
                return true;
            }
        }

        return false;
    };

    Array<uint32> placed(allocator);
    Array<uint32> later(allocator);
    for (const uint32 item : order) {
        const Guid target = fieldAt(item).editor->displayAfter;
        auto pushed = target != Guid{} && inOrder(target) ? later.TryPushBack(item)
                                                          : placed.TryPushBack(item);
        if (!pushed) {
            return pushed;
        }
    }

    while (!later.IsEmpty()) {
        bool progressed = false;
        for (usize index = 0; index < later.Size();) {
            const Guid target = fieldAt(later[index]).editor->displayAfter;
            usize position = 0;
            bool found = false;
            for (usize at = 0; at < placed.Size(); ++at) {
                if (fieldAt(placed[at]).id == target) {
                    position = at + 1;
                    found = true;
                    break;
                }
            }

            if (!found) {
                ++index;
                continue;
            }

            // 같은 대상을 먼저 고른 항목 뒤에 둔다.
            while (position < placed.Size() &&
                   fieldAt(placed[position]).editor->displayAfter == target) {
                ++position;
            }

            if (auto inserted = placed.TryInsert(later[index], position); !inserted) {
                return inserted;
            }

            (void)later.TryRemoveAt(index);
            progressed = true;
        }

        if (!progressed) {
            if (auto appended = placed.TryAppend(later.View()); !appended) {
                return appended;
            }

            break;
        }
    }

    order = Move(placed);
    return Result<void>::Success();
}

// 필드 표(fieldCount개)의 표시 순서를 order에 둔다(EditorMetadata 2.2절): metas(기반부터의 타입
// 편집 블록 — null 허용)의 선언 순서 목록을 차례로, 그 뒤 어느 목록에도 없는 필드(순서 정보 없는
// 타입 — 수동 등록·실행 중 발급자)를 필드 표 순서로. find는 필드 ID → 필드 번호(없으면
// IndexNone)다.
template <class Find>
Result<void> FieldDisplayOrder(usize fieldCount, Span<const TypeEditorMeta* const> metas,
                               const Find& find, Array<uint32>& order,
                               Allocator& allocator) noexcept {
    order.Clear();
    Array<uint8> placed(allocator);
    if (auto sized = placed.TryResize(fieldCount); !sized) {
        return sized;
    }

    for (usize index = 0; index < fieldCount; ++index) {
        placed[index] = 0;
    }

    for (const TypeEditorMeta* meta : metas) {
        if (meta == nullptr) {
            continue;
        }

        for (const Guid id : meta->fieldOrder) {
            const usize index = find(id);
            if (index == IndexNone || placed[index] != 0) {
                continue;
            }

            placed[index] = 1;
            if (auto pushed = order.TryPushBack(static_cast<uint32>(index)); !pushed) {
                return pushed;
            }
        }
    }

    for (usize index = 0; index < fieldCount; ++index) {
        if (placed[index] == 0) {
            if (auto pushed = order.TryPushBack(static_cast<uint32>(index)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// struct view 멤버의 표시 순서다(struct 편집 블록의 선언 순서 목록).
Result<void> MemberOrder(StructView view, Array<uint32>& order, Allocator& allocator) noexcept {
    const TypeSchema& schema = view.Schema();
    const TypeEditorMeta* metas[] = {schema.editor};
    return FieldDisplayOrder(
        schema.fields.Size(), Span<const TypeEditorMeta* const>(metas, 1),
        [&](Guid id) noexcept {
            const usize index = view.FieldIndex(id);
            return index == StructView::NoField ? IndexNone : index;
        },
        order, allocator);
}

} // namespace

// 범주에 놓일 필드 하나다: 필드, 그 struct view, 그 자리까지의 경로·상태(FlattenStruct로 올린
// 멤버면 struct 단계를 지난다), 범주 경로.
struct InspectorBuilder::Entry {
    const FieldSchema* field = nullptr;
    // 이 필드를 낸 source 번호다(0은 보기 대상).
    uint32 source = 0;
    // field를 가진 타입이다(기준 클래스, FlattenStruct로 올린 멤버면 그 struct).
    const TypeSchema* owner = nullptr;
    StructView fieldStruct{};
    Frame frame{};
    String category;
    // category가 선언 타입 표시 이름 범주이면 그 타입이다(범주 행 Text — TypeDisplayName).
    const TypeSchema* categoryType = nullptr;
};

Result<void> InspectorBuilder::Build(const TypeLease& base) noexcept {
    table_.Clear();
    truncated_ = false;
    auto built = BuildTable(base);
    sources_.Clear();
    currentSource_ = 0;
    currentGroup_ = 0;
    if (!built) {
        table_.Clear();
        return built;
    }

    // 모든 마디는 만들 때 이름 Text를 받는다(LZ5a3b1). 빠진 마디는 짓기 코드의 잘못이다 — 원문
    // 글자로 대신하지 않고 짓기를 실패시킨다.
    for (const InspectorNode& node : table_.nodes) {
        if (!node.nameText.IsValid()) {
            Log::Error(LogInspector, "The Inspector built a row without a name text ({Name})",
                       node.displayName.View());
            table_.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return built;
}

Result<void> InspectorBuilder::BuildTable(const TypeLease& base) noexcept {
    const TypeSchema& schema = base.Schema();
    typeHash_ = Hash<Guid>{}(base.Id());
    typeTool_ = BuilderTextView(schema.toolName.Size() != 0 ? schema.toolName : schema.name);
    sources_.Clear();
    currentSource_ = 0;
    currentGroup_ = 0;
    if (auto added = AddSource(base, layout_, 0, nullptr); !added) {
        return added;
    }

    for (const InspectorBuildObject& object : objects_) {
        if (auto added =
                AddSource(*object.type, object.layout, object.group, &schema.fields[object.field]);
            !added) {
            return added;
        }
    }

    // 숨긴 필드는 모으지 않으므로 먼저 푼다.
    if (auto resolved = ResolveFieldEdits(); !resolved) {
        return resolved;
    }

    // 보이는 순서로 모은다 — 같은 범주의 행 순서와 처음 나온 범주 순서가 여기서 정해진다.
    Array<Entry> entries(allocator_);
    for (usize position = 0; position < sources_.Size(); ++position) {
        currentSource_ = ShownSource(position);
        if (auto collected = CollectFields(entries); !collected) {
            return collected;
        }
    }

    currentSource_ = 0;
    Array<StringView> tops(allocator_);
    if (auto collected = CollectTops(entries.View(), tops); !collected) {
        return collected;
    }

    if (auto sorted = SortTops(tops); !sorted) {
        return sorted;
    }

    for (const StringView top : tops) {
        if (auto added = AddCategoryFields(top, entries.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::AddSource(const TypeLease& type,
                                         const InspectorLayoutBuilder* layout, uint32 group,
                                         const FieldSchema* field) noexcept {
    Source source(allocator_);
    source.type = &type;
    source.layout = layout;
    source.group = group;
    source.field = field;
    if (field != nullptr) {
        source.instance = BuilderTextView(EffectiveToolName(*field));
    }

    auto first = type.Clone();
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (auto pushed = source.ancestors.TryPushBack(Move(first.Value())); !pushed) {
        return pushed;
    }

    while (source.ancestors.Last().Schema().baseType != TypeId{}) {
        auto parent = types_.Acquire(source.ancestors.Last().Schema().baseType);
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        if (auto pushed = source.ancestors.TryPushBack(Move(parent.Value())); !pushed) {
            return pushed;
        }
    }

    return sources_.TryPushBack(Move(source));
}

Result<void> InspectorBuilder::CollectFields(Array<Entry>& entries) noexcept {
    const Source& source = sources_[currentSource_];
    const TypeLease& type = *source.type;
    const TypeSchema& schema = type.Schema();
    Array<uint32> order(allocator_);
    if (auto ordered = ClassOrder(type, order); !ordered) {
        return ordered;
    }

    String category(allocator_);
    for (const uint32 index : order) {
        const FieldSchema& field = schema.fields[index];
        Frame frame;
        frame.group = source.group;
        if (!HasRow(field, frame)) {
            continue;
        }

        const StringView tool = BuilderTextView(EffectiveToolName(field));
        if (source.layout != nullptr && source.layout->IsFieldHidden(tool)) {
            continue;
        }

        auto named = CategoryOf(field, category);
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        const RuntimeFieldOps* ops = type.FieldOps(index);
        frame.topSetter = ops != nullptr && ops->setter != nullptr;
        if (source.layout != nullptr) {
            frame.fieldClass = source.layout->FieldClassOf(tool);
            frame.classFilter = source.layout->FieldClassFilterOf(tool);
            frame.fieldAsset = source.layout->FieldAssetOf(tool);
        }

        if (auto collected = CollectEntry(field, schema, type.FieldStruct(index), frame,
                                          category.View(), named.Value(), entries);
            !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::CollectTops(Span<const Entry> entries,
                                           Array<StringView>& tops) noexcept {
    // 범주 순서: PrioritizeCategories 목록 순서(필드가 있는 범주만), 그 뒤 처음 나온 순서.
    auto addTop = [&](StringView top) noexcept {
        for (const StringView known : tops) {
            if (known == top) {
                return Result<void>::Success();
            }
        }

        return tops.TryPushBack(top);
    };

    for (const Source& source : sources_) {
        const TypeEditorMeta* meta = source.type->Schema().editor;
        if (meta == nullptr) {
            continue;
        }

        const StringView list = BuilderTextView(meta->prioritizeCategories);
        usize start = 0;
        while (start < list.ByteCount()) {
            usize end = start;
            while (end < list.ByteCount() && list.Data()[end] != CategoryListSeparator) {
                ++end;
            }

            const StringView item = list.SliceBytes(start, end - start);
            for (const Entry& entry : entries) {
                if (TopCategory(entry.category.View()) == item) {
                    if (auto added = addTop(item); !added) {
                        return added;
                    }

                    break;
                }
            }

            start = end + 1;
        }
    }

    for (const Entry& entry : entries) {
        if (auto added = addTop(TopCategory(entry.category.View())); !added) {
            return added;
        }
    }

    if (auto resolved = ResolvePathRows(); !resolved) {
        return resolved;
    }

    // 객체 구획만 있는 범주는 필드 범주 뒤다(우선순위 정렬이 자리를 정한다).
    for (const InspectorBuildSection& section : sections_) {
        if (CategoryHidden(section.source, section.category)) {
            continue;
        }

        if (auto added = addTop(section.category); !added) {
            return added;
        }
    }

    // 사용자 정의 행·묶음만 있는 범주도 그 뒤다(29장 ST6d4 — 필드 없는 새 범주).
    for (uint32 index = 0; index < customs_.Size(); ++index) {
        const InspectorBuildCustom& custom = customs_[index];
        if (custom.parent != InspectorNoCustom || !CustomVisible(index) ||
            CategoryHidden(custom.source, CustomCategory(index))) {
            continue;
        }

        if (auto added = addTop(custom.category); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::SortTops(Array<StringView>& tops) noexcept {
    // 배치 우선순위로 안정 정렬한다(같은 우선순위는 위 순서 — 29장 ST6d 세부 2). 범주 수가 적어
    // 삽입 정렬이다.
    for (usize index = 1; index < tops.Size(); ++index) {
        const StringView moving = tops[index];
        const InspectorCategoryPriority priority = PriorityOf(moving);
        usize slot = index;
        while (slot > 0 && priority < PriorityOf(tops[slot - 1])) {
            tops[slot] = tops[slot - 1];
            --slot;
        }

        tops[slot] = moving;
    }

    // SortCategories로 나열한 범주를 그 순서로 맨 앞에 둔다(29장 ST6d4 — 없는 이름은 무시,
    // 나머지는 지금 순서). 보기 대상 배치의 목록 뒤에 객체 필드 묶음 배치의 목록이 온다.
    usize front = 0;
    Array<StringView> sorted(allocator_);
    for (const Source& source : sources_) {
        if (source.layout == nullptr) {
            continue;
        }

        if (auto read = source.layout->SortedCategories(sorted); !read) {
            return read;
        }

        for (const StringView name : sorted) {
            for (usize index = front; index < tops.Size(); ++index) {
                if (tops[index] != name) {
                    continue;
                }

                const StringView moving = tops[index];
                for (usize slot = index; slot > front; --slot) {
                    tops[slot] = tops[slot - 1];
                }

                tops[front] = moving;
                ++front;
                break;
            }
        }
    }

    return Result<void>::Success();
}

InspectorCategoryPriority InspectorBuilder::PriorityOf(StringView top) const noexcept {
    for (const Source& source : sources_) {
        if (source.layout == nullptr) {
            continue;
        }

        if (const auto priority = source.layout->FindPriority(top)) {
            return priority.Value();
        }
    }

    return InspectorCategoryPriority::Default;
}

const Text* InspectorBuilder::CategoryNameOf(StringView top) const noexcept {
    for (const Source& source : sources_) {
        const Text* name =
            source.layout != nullptr ? source.layout->CategoryDisplayNameOf(top) : nullptr;
        if (name != nullptr) {
            return name;
        }
    }

    return nullptr;
}

Optional<bool> InspectorBuilder::ShowAdvancedOf(StringView top) const noexcept {
    for (const Source& source : sources_) {
        if (source.layout == nullptr) {
            continue;
        }

        if (const auto shown = source.layout->ShowAdvancedOf(top)) {
            return shown;
        }
    }

    return {};
}

bool InspectorBuilder::IsInitiallyCollapsed(StringView top) const noexcept {
    for (const Source& source : sources_) {
        if (source.layout != nullptr && source.layout->IsInitiallyCollapsed(top)) {
            return true;
        }
    }

    return false;
}

Result<const TypeSchema*> InspectorBuilder::CategoryOf(const FieldSchema& field,
                                                       String& out) noexcept {
    const StringView text = FieldCategorySource(field);
    if (!text.IsEmpty()) {
        if (auto assigned = out.TryAssign(text); !assigned) {
            return Result<const TypeSchema*>::Failure(assigned.Error());
        }

        return Result<const TypeSchema*>::Success(nullptr);
    }

    // 범주가 없으면 선언한 타입(그 필드를 가진 가장 먼 조상)의 표시 이름이다.
    const TypeSchema& declaring = DeclaringAncestor(field, 0);
    if (auto named = TypeDisplayNameSource(declaring, out); !named) {
        return Result<const TypeSchema*>::Failure(named.Error());
    }

    return Result<const TypeSchema*>::Success(&declaring);
}

const TypeSchema& InspectorBuilder::DeclaringAncestor(const FieldSchema& field,
                                                      usize from) const noexcept {
    const Array<TypeLease>& ancestors = sources_[currentSource_].ancestors;
    const TypeSchema* declaring = &ancestors[from].Schema();
    for (usize index = from + 1; index < ancestors.Size(); ++index) {
        if (ancestors[index].FieldIndex(field.id) == TypeLease::NoField) {
            break;
        }

        declaring = &ancestors[index].Schema();
    }

    return *declaring;
}

Result<void> InspectorBuilder::FillFieldTexts(InspectorNode& node, const FieldSchema& field,
                                              const TypeSchema& owner) noexcept {
    // 상속 필드는 그 필드를 가진 가장 먼 조상이 선언 타입이다(파생마다 id가 달라지지 않게 —
    // 수집기 GatherMetadataTexts와 같은 타입). 기준 클래스 사슬은 쥔 조상 lease로 찾는다.
    const Array<TypeLease>& ancestors = sources_[currentSource_].ancestors;
    const TypeSchema* declaring = &owner;
    TypeLease held;
    usize ancestor = 0;
    while (ancestor < ancestors.Size() && &ancestors[ancestor].Schema() != &owner) {
        ++ancestor;
    }

    if (ancestor < ancestors.Size()) {
        declaring = &DeclaringAncestor(field, ancestor);
    } else {
        // struct 멤버(펼침·FlattenStruct·객체 구획·InstancedStruct)는 기반 struct 사슬을 연다.
        while (declaring->baseType != TypeId{}) {
            auto base = types_.AcquireValueType(declaring->baseType, TypeKind::Struct);
            if (!base) {
                return Result<void>::Failure(base.Error());
            }

            if (base.Value().FieldIndex(field.id) == TypeLease::NoField) {
                break;
            }

            held = Move(base.Value());
            declaring = &held.Schema();
        }
    }

    auto name = FieldDisplayName(*declaring, field);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto help = FieldHelp(*declaring, field);
    if (!help) {
        return Result<void>::Failure(help.Error());
    }

    node.nameText = Move(name.Value());
    node.toolTipText = Move(help.Value());
    return Result<void>::Success();
}

Result<void> InspectorBuilder::ClassOrder(const TypeLease& base,
                                          Array<uint32>& order) const noexcept {
    // 기반부터 각 타입의 선언 순서 목록을 잇는다(ancestors는 기준 타입부터 위로).
    const Array<TypeLease>& ancestors = sources_[currentSource_].ancestors;
    Array<const TypeEditorMeta*> metas(allocator_);
    for (usize index = ancestors.Size(); index-- > 0;) {
        if (auto pushed = metas.TryPushBack(ancestors[index].Schema().editor); !pushed) {
            return pushed;
        }
    }

    return FieldDisplayOrder(
        base.Schema().fields.Size(), Span<const TypeEditorMeta* const>(metas.Data(), metas.Size()),
        [&](Guid id) noexcept {
            const usize index = base.FieldIndex(id);
            return index == TypeLease::NoField ? IndexNone : index;
        },
        order, allocator_);
}

bool InspectorBuilder::Shown(const FieldSchema& field, const Frame& frame) const noexcept {
    if (!IsShownField(field)) {
        return false;
    }

    if (queries_.shown == nullptr) {
        return true;
    }

    const PropertyPath owner{Span<const PathStep>(frame.steps, frame.depth),
                             Span<const PathKey>(frame.keys, frame.keyCount)};
    return queries_.shown(queries_.user, frame.group, field, owner);
}

Result<void> InspectorBuilder::CollectEntry(const FieldSchema& field, const TypeSchema& owner,
                                            StructView fieldStruct, Frame frame,
                                            StringView category, const TypeSchema* categoryType,
                                            Array<Entry>& entries) noexcept {
    const bool instanced = field.value.kind == ValueKind::InstancedStruct;
    const bool flatten = (field.value.kind == ValueKind::Struct || instanced) &&
                         HasFlag(field.editor->flags, FieldEditFlags::FlattenStruct);
    if (!flatten) {
        if (CategoryHidden(currentSource_, category)) {
            return Result<void>::Success();
        }

        Entry entry{.field = &field,
                    .source = currentSource_,
                    .owner = &owner,
                    .fieldStruct = fieldStruct,
                    .frame = frame,
                    .category = String(allocator_),
                    .categoryType = categoryType};
        if (auto named = entry.category.TryAssign(category); !named) {
            return named;
        }

        return entries.TryPushBack(Move(entry));
    }

    // FlattenStruct(UE ShowOnlyInnerProperties): 멤버를 범주 자리로 올린다. 멤버는 자기 범주에,
    // 범주가 없거나 struct 표시 이름이면 바깥 필드 범주에 보인다(EditorMetadata 2.2절).
    if ((!instanced && fieldStruct.IsEmpty()) || frame.depth >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    frame.steps[frame.depth] = PathStep{.fieldId = field.id};
    frame.tools[frame.depth] = BuilderTextView(EffectiveToolName(field));
    ++frame.depth;
    if (instanced) {
        // InstancedStruct(RocksStrata 31장 STD129 — 설정 화면 대리 객체): 모든 대상이 같은 형으로
        // 차 있으면 담긴 struct의 멤버를 올린다(멤버 경로는 그 struct 필드 단계 — AddInstanced와
        // 같다). 비었거나 대상마다 다르면 행이 없다. 표가 lease를 쥐어 멤버 스키마를 지키고, 지을
        // 때 모양을 기록해 다시 읽기가 형 바뀜을 본다(자기 마디가 없다).
        const PropertyPath path{Span<const PathStep>(frame.steps, frame.depth),
                                Span<const PathKey>(frame.keys, frame.keyCount)};
        auto content = FlatContent(frame.group, path);
        if (!content) {
            return Result<void>::Failure(content.Error());
        }

        if (content.Value().IsEmpty()) {
            return Result<void>::Success();
        }

        fieldStruct = content.Value();
    }

    frame.displayOnly = frame.displayOnly || field.editor->exposure == EditExposure::DisplayOnly;
    frame.flagReadOnly = frame.flagReadOnly || HasFlag(field.flags, FieldFlags::ReadOnly);
    String structName(allocator_);
    if (auto named = TypeDisplayNameSource(fieldStruct.Schema(), structName); !named) {
        return named;
    }

    Array<uint32> order(allocator_);
    if (auto ordered = MemberOrder(fieldStruct, order, allocator_); !ordered) {
        return ordered;
    }

    const TypeSchema& schema = fieldStruct.Schema();
    for (const uint32 index : order) {
        const FieldSchema& member = schema.fields[index];
        if (!HasRow(member, frame)) {
            continue;
        }

        const StringView own = FieldCategorySource(member);
        const bool inherits = own.IsEmpty() || own == structName.View();
        const StringView memberCategory = inherits ? category : own;
        if (auto collected =
                CollectEntry(member, schema, fieldStruct.FieldStruct(index), frame, memberCategory,
                             inherits ? categoryType : nullptr, entries);
            !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<StructView> InspectorBuilder::FlatContent(uint32 group, PropertyPath path) noexcept {
    InspectorShape shape;
    TypeLease lease;
    if (queries_.shape != nullptr) {
        queries_.shape(queries_.user, group, path, ValueKind::InstancedStruct, false, shape, lease);
    }

    const InspectorFlatShape flat{.group = group,
                                  .pathStart = static_cast<uint32>(table_.steps.Size()),
                                  .pathCount = static_cast<uint32>(path.steps.Size()),
                                  .keyStart = static_cast<uint32>(table_.keys.Size()),
                                  .keyCount = static_cast<uint32>(path.keys.Size()),
                                  .shape = shape};
    auto stored = table_.steps.TryAppend(path.steps);
    if (stored) {
        stored = table_.keys.TryAppend(path.keys);
    }

    if (stored) {
        stored = table_.flatShapes.TryPushBack(flat);
    }

    if (!stored) {
        return Result<StructView>::Failure(stored.Error());
    }

    if (shape.state != InspectorShapeState::Same || !shape.set || !lease.IsValid()) {
        return Result<StructView>::Success(StructView{});
    }

    const StructView content = lease.Struct();
    if (auto kept = table_.leases.TryPushBack(Move(lease)); !kept) {
        return Result<StructView>::Failure(kept.Error());
    }

    return Result<StructView>::Success(content);
}

bool InspectorBuilder::CategoryHidden(uint32 source, StringView category) const noexcept {
    // 배치 함수가 숨긴 맨 위 범주는 메타 보임 목록보다 먼저다(코드로 정한 배치가 이긴다). 객체 필드
    // 묶음은 자기 배치와 보기 대상 배치를 모두 본다(47.5.1절 3).
    const StringView top = TopCategory(category);
    const InspectorLayoutBuilder* own = sources_[source].layout;
    if ((own != nullptr && own->IsCategoryHidden(top)) ||
        (layout_ != nullptr && layout_->IsCategoryHidden(top))) {
        return true;
    }

    const TypeEditorMeta* meta = sources_[source].type->Schema().editor;
    if (meta == nullptr) {
        return false;
    }

    // 가장 긴 경로부터 올라가며 처음 걸리는 목록이 정한다(보임 목록은 숨긴 상위 범주 아래를 다시
    // 보인다 — EditorMetadata 2.9절).
    StringView current = category;
    while (true) {
        if (CategoryListContains(meta->showCategories, SpanOf(current))) {
            return false;
        }

        if (CategoryListContains(meta->hideCategories, SpanOf(current))) {
            return true;
        }

        StringView left;
        StringView right;
        if (!current.Split(CategorySeparator, left, right, StringComparison::CaseSensitive,
                           StringSearchDirection::FromEnd)) {
            return false;
        }

        current = left;
    }
}

bool InspectorBuilder::HasRows(uint32 source, StringView top,
                               Span<const Entry> entries) const noexcept {
    for (const Entry& entry : entries) {
        if (entry.source == source && TopCategory(entry.category.View()) == top) {
            return true;
        }
    }

    return HasLayoutRows(source, top);
}

bool InspectorBuilder::HasLayoutRows(uint32 source, StringView top) const noexcept {
    const bool hidden = CategoryHidden(source, top);
    for (const InspectorBuildSection& section : sections_) {
        if (!hidden && section.source == source && section.category == top) {
            return true;
        }
    }

    for (uint32 index = 0; index < customs_.Size(); ++index) {
        const InspectorBuildCustom& custom = customs_[index];
        if (custom.source == source && custom.parent == InspectorNoCustom && CustomVisible(index) &&
            custom.category == top && !CategoryHidden(source, CustomCategory(index))) {
            return true;
        }
    }

    return false;
}

Result<void> InspectorBuilder::AddCategoryFields(StringView top,
                                                 Span<const Entry> entries) noexcept {
    const uint64 seed = HashCombine(HashCombine(typeHash_, CategoryKeyTag), HashStringBytes(top));
    auto category = AddNode(InspectorNodeKind::Category, InspectorNoNode, seed);
    if (!category || category.Value() == InspectorNoNode) {
        return category ? Result<void>::Success() : Result<void>::Failure(category.Error());
    }

    if (auto filled = FillCategory(category.Value(), top, entries); !filled) {
        return filled;
    }

    // 객체 필드 묶음이 둘 이상이면 어느 컴포넌트의 행인지 묶음 행으로 가른다(UE
    // FDetailLayoutMap::ShouldShowGroup — 보기 대상은 세지 않는다).
    usize instances = 0;
    for (uint32 source = 1; source < sources_.Size(); ++source) {
        instances += HasRows(source, top, entries) ? 1 : 0;
    }

    const bool grouped = instances > 1;
    for (usize position = 0; position < sources_.Size(); ++position) {
        currentSource_ = ShownSource(position);
        auto added = AddSourceRows(top, category.Value(), grouped, entries);
        currentSource_ = 0;
        currentGroup_ = 0;
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::FillCategory(uint32 category, StringView top,
                                            Span<const Entry> entries) noexcept {
    // 범주 행 Text: 배치가 EditCategory로 준 표시 이름이 먼저다(LZ5a3d — UE
    // NewLocalizedDisplayName). 없으면 범주 없는 필드의 범주(선언 타입 표시 이름)는
    // TypeDisplayName, 그 밖은 CategoryText(맨 위 조각)다. 같은 맨 위 범주의 첫 항목이
    // 정한다(LZ5a3b1).
    const Entry* first = nullptr;
    for (const Entry& entry : entries) {
        if (TopCategory(entry.category.View()) == top) {
            first = &entry;
            break;
        }
    }

    bool sectioned = false;
    for (const InspectorBuildSection& section : sections_) {
        sectioned = sectioned || section.category == top;
    }

    Text headingText;
    if (const Text* layoutName = CategoryNameOf(top); layoutName != nullptr) {
        headingText = layoutName->Clone();
    } else if (const Text* rowName = CustomCategoryName(top);
               first == nullptr && !sectioned && rowName != nullptr) {
        headingText = rowName->Clone();
    } else if (first == nullptr && !sectioned) {
        // 사용자 정의 행만 있는 범주에 표시 이름이 없다 — 수집된 범주 Text가 없으므로 이름을
        // 그대로 보이고 알린다(29장 ST6d4 — 배치가 EditCategory로 Loc을 줘야 한다). 다시
        // 짓기마다 되풀이하지 않는다.
        bool fresh = true;
        if (warned_ != nullptr) {
            auto added = warned_->Add(HashCombine(typeHash_, HashStringBytes(top)));
            fresh = !added || added.Value() == InsertOutcome::Inserted;
        }

        if (fresh) {
            Log::Warning(LogInspector,
                         "The Inspector category {Category} of {Type} has only custom rows and "
                         "no display name; it shows its name",
                         top, typeTool_);
        }

        headingText = Text::FromValue(top);
    } else {
        const TypeSchema* categoryType = first != nullptr ? first->categoryType : nullptr;
        auto heading = categoryType != nullptr ? TypeDisplayName(*categoryType) : CategoryText(top);
        if (!heading) {
            return Result<void>::Failure(heading.Error());
        }

        headingText = Move(heading.Value());
    }

    InspectorNode& node = table_.nodes[category];
    node.nameText = Move(headingText);
    node.showAdvanced = ShowAdvancedOf(top);
    node.initiallyCollapsed = IsInitiallyCollapsed(top);
    if (auto named = node.displayName.TryAssign(top); !named) {
        return named;
    }

    return AssignJoined(node.persistId, typeTool_, PersistSeparator, top);
}

Result<uint32> InspectorBuilder::AddInstanceGroup(StringView top, uint32 category,
                                                  bool advanced) noexcept {
    const Source& source = sources_[currentSource_];
    const uint64 seed =
        HashCombine(HashCombine(HashCombine(typeHash_, InstanceKeyTag), HashStringBytes(top)),
                    HashStringBytes(source.instance));
    auto added = AddNode(InspectorNodeKind::Group, category,
                         advanced ? HashCombine(seed, AdvancedKeyTag) : seed);
    if (!added || added.Value() == InspectorNoNode) {
        return added;
    }

    // 묶음 행 이름은 컴포넌트를 담은 Actor 필드의 표시 이름이다. 그 필드는 보기 대상 타입의 것이라
    // 선언 타입도 거기서 찾는다.
    const Array<TypeLease>& ancestors = sources_[0].ancestors;
    const TypeSchema* declaring = &ancestors[0].Schema();
    for (usize index = 1; index < ancestors.Size(); ++index) {
        if (ancestors[index].FieldIndex(source.field->id) == TypeLease::NoField) {
            break;
        }

        declaring = &ancestors[index].Schema();
    }

    auto name = FieldDisplayName(*declaring, *source.field);
    if (!name) {
        return Result<uint32>::Failure(name.Error());
    }

    InspectorNode& node = table_.nodes[added.Value()];
    node.instanceGroup = true;
    node.advanced = advanced;
    node.nameText = Move(name.Value());
    if (auto named = node.displayName.TryAssign(source.instance); !named) {
        return Result<uint32>::Failure(named.Error());
    }

    auto persisted = AssignCategoryPath(node.persistId, top);
    if (persisted && advanced) {
        persisted = node.persistId.TryAppend(AdvancedPersistSuffix);
    }

    if (!persisted) {
        return Result<uint32>::Failure(persisted.Error());
    }

    return added;
}

Result<void> InspectorBuilder::AssignCategoryPath(String& out, StringView category) const noexcept {
    const StringView instance = sources_[currentSource_].instance;
    return instance.IsEmpty() ? AssignJoined(out, typeTool_, PersistSeparator, category)
                              : AssignJoined(out, typeTool_, PersistSeparator, category,
                                             PersistSeparator, instance);
}

Result<void> InspectorBuilder::AddSourceRows(StringView top, uint32 category, bool grouped,
                                             Span<const Entry> entries) noexcept {
    if (!HasRows(currentSource_, top, entries)) {
        return Result<void>::Success();
    }

    Array<uint32> order(allocator_);
    for (uint32 index = 0; index < entries.Size(); ++index) {
        const Entry& entry = entries[index];
        if (entry.source == currentSource_ && TopCategory(entry.category.View()) == top) {
            if (auto pushed = order.TryPushBack(index); !pushed) {
                return pushed;
            }
        }
    }

    auto fieldAt = [&](uint32 item) noexcept -> const FieldSchema& { return *entries[item].field; };

    if (auto ordered = ApplyDisplayAfter(order, fieldAt, allocator_); !ordered) {
        return ordered;
    }

    // 격자는 범주 바로 아래의 고급 행만 고급 자리로 옮긴다. 묶음 행을 쓰면 고급 필드는 고급 묶음 행
    // 아래에 따로 둔다(UE GenerateChildrenForLayouts — instance마다 보통·고급 묶음).
    const bool split = grouped && currentSource_ != 0;
    const auto goesAdvanced = [&](const Entry& entry) noexcept {
        return split && entry.category.View() == top &&
               HasFlag(entry.field->editor->flags, FieldEditFlags::Advanced);
    };
    const bool layoutRows = HasLayoutRows(currentSource_, top);
    bool plainRows = layoutRows;
    for (const uint32 item : order) {
        plainRows = plainRows || !goesAdvanced(entries[item]);
    }

    uint32 parent = category;
    if (split && plainRows) {
        auto group = AddInstanceGroup(top, category, false);
        if (!group || group.Value() == InspectorNoNode) {
            return group ? Result<void>::Success() : Result<void>::Failure(group.Error());
        }

        parent = group.Value();
    }

    // 맨 위 범주를 숨겨도 다시 보이게 한 하위 묶음의 행은 남는다.
    const bool topRows = layoutRows && !CategoryHidden(currentSource_, top);
    if (topRows) {
        if (auto added = AddSections(top, parent); !added) {
            return added;
        }
    }

    const usize firstCustom = table_.nodes[parent].children.Size();
    if (topRows) {
        if (auto added = AddCustoms(top, parent, false); !added) {
            return added;
        }
    }

    const usize customEnd = table_.nodes[parent].children.Size();
    uint32 advancedParent = InspectorNoNode;
    for (const uint32 item : order) {
        const Entry& entry = entries[item];
        const bool advanced = goesAdvanced(entry);
        if (advanced && advancedParent == InspectorNoNode) {
            auto group = AddInstanceGroup(top, category, true);
            if (!group || group.Value() == InspectorNoNode) {
                return group ? Result<void>::Success() : Result<void>::Failure(group.Error());
            }

            advancedParent = group.Value();
        }

        auto place = FindOrAddGroups(advanced ? advancedParent : parent, entry.category.View());
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        if (place.Value() == InspectorNoNode) {
            return Result<void>::Success();
        }

        Frame frame = entry.frame;
        frame.category = entry.category.View();
        currentGroup_ = frame.group;
        auto added =
            AddField(*entry.field, *entry.owner, entry.fieldStruct, place.Value(), frame, true);
        currentGroup_ = 0;
        if (!added) {
            return added;
        }
    }

    if (layoutRows) {
        if (auto added = AddGroupedCustoms(top, parent); !added) {
            return added;
        }
    }

    const usize fieldEnd = table_.nodes[parent].children.Size();
    if (topRows) {
        if (auto added = AddCustoms(top, parent, true); !added) {
            return added;
        }
    }

    // 사용자 정의 tag가 같은 범주 필드 행 persistId와 겹치면 알린다(29장 ST6d4 — FindKey·펼침
    // 기억이 앞의 행으로 간다).
    const InspectorNode& heading = table_.nodes[parent];
    for (usize custom = firstCustom; custom < heading.children.Size(); ++custom) {
        if (custom >= customEnd && custom < fieldEnd) {
            continue;
        }

        const InspectorNode& row = table_.nodes[heading.children[custom]];
        for (usize field = customEnd; field < fieldEnd; ++field) {
            if (table_.nodes[heading.children[field]].persistId.View() == row.persistId.View()) {
                Log::Warning(LogInspector,
                             "The Inspector custom row {Row} has the persist id of a field row",
                             row.persistId.View());
                break;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::AddCustoms(StringView top, uint32 parent,
                                          bool afterFields) noexcept {
    for (uint32 index = 0; index < customs_.Size(); ++index) {
        const InspectorBuildCustom& custom = customs_[index];
        if (custom.source != currentSource_ || custom.parent != InspectorNoCustom ||
            !CustomVisible(index) || custom.category != top || !custom.groupPath.IsEmpty() ||
            custom.row->afterFields != afterFields) {
            continue;
        }

        auto added = AddCustomTree(index, parent, top, StringView());
        if (!added || !added.Value()) {
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::AddGroupedCustoms(StringView top, uint32 parent) noexcept {
    for (uint32 index = 0; index < customs_.Size(); ++index) {
        const InspectorBuildCustom& custom = customs_[index];
        if (custom.source != currentSource_ || custom.groupPath.IsEmpty() ||
            !CustomVisible(index) || custom.category != top ||
            CategoryHidden(custom.source, custom.groupPath)) {
            continue;
        }

        auto place = FindOrAddGroups(parent, custom.groupPath);
        if (!place || place.Value() == InspectorNoNode) {
            return place ? Result<void>::Success() : Result<void>::Failure(place.Error());
        }

        auto added = AddCustomNode(index, place.Value(), top, StringView());
        if (!added || added.Value() == InspectorNoNode) {
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }

        // 끝에 더한 마디를 앞선 사용자 정의 행 바로 뒤로 옮긴다.
        Array<uint32>& children = table_.nodes[place.Value()].children;
        const usize last = children.Size() - 1;
        usize front = 0;
        while (front < last && table_.nodes[children[front]].kind == InspectorNodeKind::Custom) {
            ++front;
        }

        for (usize slot = last; slot > front; --slot) {
            children[slot] = children[slot - 1];
        }

        children[front] = added.Value();
    }

    return Result<void>::Success();
}

StringView InspectorBuilder::CustomCategory(uint32 custom) const noexcept {
    const InspectorBuildCustom& built = customs_[custom];
    return built.groupPath.IsEmpty() ? built.category : built.groupPath;
}

const Text* InspectorBuilder::CustomCategoryName(StringView top) const noexcept {
    for (const InspectorBuildCustom& custom : customs_) {
        if (custom.category == top && !custom.row->categoryName.IsEmpty()) {
            return &custom.row->categoryName;
        }
    }

    return nullptr;
}

Result<bool> InspectorBuilder::AddCustomTree(uint32 custom, uint32 parent, StringView top,
                                             StringView groupTag) noexcept {
    auto added = AddCustomNode(custom, parent, top, groupTag);
    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    if (added.Value() == InspectorNoNode) {
        return Result<bool>::Success(false);
    }

    if (!customs_[custom].group) {
        return Result<bool>::Success(true);
    }

    // 묶음의 자식은 늘 뒤 번호다. 묶음 수가 InspectorMaxCustomGroups로 막혀 있어 깊이도 그 안이다.
    for (uint32 child = custom + 1; child < customs_.Size(); ++child) {
        if (customs_[child].parent != custom || !CustomVisible(child)) {
            continue;
        }

        auto made = AddCustomTree(child, added.Value(), top, customs_[custom].tag);
        if (!made || !made.Value()) {
            return made;
        }
    }

    return Result<bool>::Success(true);
}

Result<uint32> InspectorBuilder::AddCustomNode(uint32 custom, uint32 parent, StringView top,
                                               StringView groupTag) noexcept {
    const InspectorBuildCustom& built = customs_[custom];
    if (!built.field.IsEmpty()) {
        return AddPathNode(custom, parent, top, groupTag);
    }

    auto added = AddNode(built.group ? InspectorNodeKind::CustomGroup : InspectorNodeKind::Custom,
                         parent, CustomSeed(CustomKeyTag, custom, top, groupTag));
    if (!added || added.Value() == InspectorNoNode) {
        return added;
    }

    InspectorNode& node = table_.nodes[added.Value()];
    node.custom = custom;
    node.advanced = built.row->advanced;
    node.nameText = built.row->name.Clone();
    auto named = node.displayName.TryAssign(built.tag);
    // "{범주 자리}/{tag}"(묶음 자식은 "{범주 자리}/{묶음 tag}/{tag}")다.
    if (named) {
        named = CustomPersistId(custom, top, groupTag, node.persistId);
    }

    if (!named) {
        return Result<uint32>::Failure(named.Error());
    }

    return added;
}

uint64 InspectorBuilder::CustomSeed(uint64 keyTag, uint32 custom, StringView top,
                                    StringView groupTag) const noexcept {
    uint64 seed = HashCombine(HashCombine(typeHash_, keyTag), HashStringBytes(top));
    if (const StringView instance = sources_[customs_[custom].source].instance;
        !instance.IsEmpty()) {
        seed = HashCombine(seed, HashStringBytes(instance));
    }

    if (!groupTag.IsEmpty()) {
        seed = HashCombine(seed, HashStringBytes(groupTag));
    }

    return HashCombine(seed, HashStringBytes(customs_[custom].tag));
}

Result<void> InspectorBuilder::CustomPersistId(uint32 custom, StringView top, StringView groupTag,
                                               String& out) const noexcept {
    auto named = AssignCategoryPath(out, top);
    const StringView tags[] = {groupTag, customs_[custom].tag};
    for (const StringView tag : tags) {
        if (tag.IsEmpty()) {
            continue;
        }

        if (named) {
            named = out.TryAppend(PersistSeparator);
        }

        if (named) {
            named = out.TryAppend(tag);
        }
    }

    return named;
}

bool InspectorBuilder::CustomVisible(uint32 custom) const noexcept {
    const InspectorBuildCustom& built = customs_[custom];
    return built.shown && (built.field.IsEmpty() || pathSlots_[custom] != NoPathRow);
}

void InspectorBuilder::WarnPathRow(uint32 custom, StringView reason) noexcept {
    const InspectorBuildCustom& built = customs_[custom];
    const StringView groupTag =
        built.parent != InspectorNoCustom ? customs_[built.parent].tag : StringView();
    if (warned_ != nullptr) {
        // 다시 짓기마다 되풀이하지 않는다.
        auto added = warned_->Add(CustomSeed(PathKeyTag, custom, built.category, groupTag));
        if (added && added.Value() == InsertOutcome::AlreadyPresent) {
            return;
        }
    }

    const TypeSchema& owner = sources_[built.source].type->Schema();
    Log::Warning(LogInspector,
                 "The Inspector field row {Row} of {Type} in {Category} is not shown; {Path} "
                 "{Reason}",
                 built.tag,
                 BuilderTextView(owner.toolName.Size() != 0 ? owner.toolName : owner.name),
                 built.category, built.field, reason);
}

Result<void> InspectorBuilder::ResolvePathRows() noexcept {
    pathRows_.Clear();
    pathSlots_.Clear();
    if (auto reserved = pathSlots_.TryReserve(customs_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < customs_.Size(); ++index) {
        // 예약했으므로 실패하지 않는다.
        (void)pathSlots_.TryPushBack(NoPathRow);
        const InspectorBuildCustom& custom = customs_[index];
        if (custom.field.IsEmpty() || custom.inPlace || !custom.shown ||
            CategoryHidden(custom.source, custom.category)) {
            continue;
        }

        if (auto resolved = ResolvePathRow(index); !resolved) {
            return resolved;
        }
    }

    return Result<void>::Success();
}

// 경로 행의 경로 글을 푸는 동안 InstancedStruct 자리마다 지금 담긴 struct를 준다. 모양은 표에
// 남으므로 행을 만들지 못해도 담긴 형이 바뀌면 다시 짓는다.
class InspectorBuilder::PathContents final : public PathInstancedTypeResolver {
public:
    PathContents(InspectorBuilder& builder, uint32 group) noexcept
        : builder_(builder), group_(group) {
    }

    Result<void> InstancedType(PropertyPath prefix, TypeLease& out) noexcept override {
        out = TypeLease{};
        auto content = builder_.FlatContent(group_, prefix);
        if (!content) {
            failure_ = content.Error();
            return Result<void>::Failure(failure_);
        }

        if (content.Value().IsEmpty()) {
            unset_ = true;
            return Result<void>::Success();
        }

        // 표가 방금 쥔 lease다. 해석기에는 사본을 준다.
        auto cloned = builder_.table_.leases[builder_.table_.leases.Size() - 1].Clone();
        if (!cloned) {
            failure_ = cloned.Error();
            return Result<void>::Failure(failure_);
        }

        contents_[prefix.steps.Size() - 1] = content.Value();
        out = Move(cloned.Value());
        return Result<void>::Success();
    }

    // step번째 단계의 InstancedStruct에 담긴 struct다(그 자리가 아니면 빈 view).
    StructView At(usize step) const noexcept {
        return contents_[step];
    }

    // 비었거나 대상마다 달라 담긴 struct를 정하지 못한 자리가 있었는지다.
    bool Unset() const noexcept {
        return unset_;
    }

    // 할당·lease 실패다(없으면 None).
    ErrorCode Failure() const noexcept {
        return failure_;
    }

private:
    InspectorBuilder& builder_;
    uint32 group_ = 0;
    StructView contents_[MaxPropertyPathSteps]{};
    ErrorCode failure_ = ErrorCode::None;
    bool unset_ = false;
};

Result<void> InspectorBuilder::ResolvePathRow(uint32 custom) noexcept {
    // 경로는 제 대상의 타입에서, 없으면 행을 기록한 작성기의 타입에서 푼다(컴포넌트 배치의 행이면
    // 그 컴포넌트).
    const Source& source = sources_[customs_[custom].source];
    const bool ownTargets = customs_[custom].type != nullptr;
    const TypeLease& base = ownTargets ? *customs_[custom].type : *source.type;
    const uint32 group = ownTargets ? customs_[custom].targets : source.group;
    PropertyPathBuffer path;
    PathContents contents(*this, group);
    if (auto parsed =
            ParsePropertyPath(base, customs_[custom].field, path, nullptr, nullptr, &contents);
        !parsed) {
        if (contents.Failure() != ErrorCode::None) {
            return Result<void>::Failure(contents.Failure());
        }

        // 담긴 struct가 없는 것은 값의 상태다(29장 ST6d9 — 알리지 않는다).
        if (contents.Unset()) {
            return Result<void>::Success();
        }

        WarnPathRow(custom, "is not a path of fields and array indices");
        return Result<void>::Success();
    }

    PathRow row;
    Frame& frame = row.frame;
    frame.group = group;
    StructView view;
    for (uint32 step = 0; step < path.count; ++step) {
        const PathStep& at = path.steps[step];
        const TypeSchema& owner = step == 0 ? base.Schema() : view.Schema();
        // 해석기가 찾은 필드다.
        const usize index = step == 0 ? base.FieldIndex(at.fieldId) : view.FieldIndex(at.fieldId);
        const FieldSchema& field = owner.fields[index];
        if (!IsShownField(field)) {
            WarnPathRow(custom, "passes a field that has no row");
            return Result<void>::Success();
        }

        // 편집 위치·ShowIf로 숨은 필드는 보통 필드 행처럼 조용히 숨는다.
        if (!Shown(field, frame)) {
            return Result<void>::Success();
        }

        const StringView tool = BuilderTextView(EffectiveToolName(field));
        if (step == 0) {
            const RuntimeFieldOps* ops = base.FieldOps(index);
            frame.topSetter = ops != nullptr && ops->setter != nullptr;
            const InspectorLayoutBuilder* const narrowing = ownTargets ? nullptr : source.layout;
            frame.fieldClass = narrowing != nullptr ? narrowing->FieldClassOf(tool) : TypeId{};
            frame.classFilter = narrowing != nullptr
                                    ? narrowing->FieldClassFilterOf(tool)
                                    : SharedPtr<Delegate<bool(const TypeLease&)>>();
            frame.fieldAsset = narrowing != nullptr ? narrowing->FieldAssetOf(tool) : TypeId{};
        }

        StructView inner = step == 0 ? base.FieldStruct(index) : view.FieldStruct(index);
        if (step + 1 == path.count) {
            if (at.selector != PathSelector::None) {
                WarnPathRow(custom, "ends at an element; it must end at a field");
                return Result<void>::Success();
            }

            row.field = &field;
            row.owner = &owner;
            row.fieldStruct = inner;
            break;
        }

        // 지나는 필드의 상태를 보통 struct 멤버처럼 잇는다.
        frame.steps[step] = PathStep{.fieldId = at.fieldId};
        frame.tools[step] = tool;
        frame.depth = step + 1;
        frame.displayOnly =
            frame.displayOnly || field.editor->exposure == EditExposure::DisplayOnly;
        frame.flagReadOnly = frame.flagReadOnly || HasFlag(field.flags, FieldFlags::ReadOnly);
        const bool array =
            field.value.kind == ValueKind::Array || field.value.kind == ValueKind::StaticArray;
        const bool element =
            at.selector == PathSelector::Index && array && field.element.kind == ValueKind::Struct;
        const bool instanced =
            at.selector == PathSelector::None && field.value.kind == ValueKind::InstancedStruct;
        const bool member = instanced || (at.selector == PathSelector::None &&
                                          field.value.kind == ValueKind::Struct);
        if (instanced) {
            frame.insideInstanced = true;
            inner = contents.At(step);
        }

        if ((!element && !member) || inner.IsEmpty()) {
            WarnPathRow(custom, "passes a value that is not a struct or an array element");
            return Result<void>::Success();
        }

        if (element) {
            auto present = CheckPathIndex(field, at.index, custom, row);
            if (!present) {
                return Result<void>::Failure(present.Error());
            }

            if (!present.Value()) {
                WarnPathRow(custom, "names an element that some object does not have");
                return Result<void>::Success();
            }

            frame.steps[step].selector = PathSelector::Index;
            frame.steps[step].index = at.index;
            frame.elements[step] = at.index;
        }

        row.insideAtomic = row.insideAtomic || HasFlag(inner.Schema().flags, TypeFlags::Atomic);
        view = inner;
    }

    pathSlots_[custom] = static_cast<uint32>(pathRows_.Size());
    return pathRows_.TryPushBack(row);
}

// 제자리 기록의 경로 글을 푸는 동안 InstancedStruct 자리마다 지금 담긴 struct를 준다. 그 자리의
// 모양은 자기 마디나 올린 필드가 이미 기록하므로 표에는 남기지 않는다.
class InspectorBuilder::EditContents final : public PathInstancedTypeResolver {
public:
    EditContents(const InspectorBuilder& builder, uint32 group) noexcept
        : builder_(builder), group_(group) {
    }

    Result<void> InstancedType(PropertyPath prefix, TypeLease& out) noexcept override {
        out = TypeLease{};
        InspectorShape shape;
        TypeLease lease;
        if (builder_.queries_.shape != nullptr) {
            builder_.queries_.shape(builder_.queries_.user, group_, prefix,
                                    ValueKind::InstancedStruct, false, shape, lease);
        }

        if (shape.state != InspectorShapeState::Same || !shape.set || !lease.IsValid()) {
            unset_ = true;
            return Result<void>::Success();
        }

        out = Move(lease);
        return Result<void>::Success();
    }

    // 비었거나 대상마다 달라 담긴 struct를 정하지 못한 자리가 있었는지다.
    bool Unset() const noexcept {
        return unset_;
    }

private:
    const InspectorBuilder& builder_;
    uint32 group_ = 0;
    bool unset_ = false;
};

Result<void> InspectorBuilder::ResolveFieldEdits() noexcept {
    fieldEdits_.Clear();
    editSteps_.Clear();
    for (uint32 index = 0; index < customs_.Size(); ++index) {
        if (!customs_[index].inPlace) {
            continue;
        }

        if (auto resolved = ResolveFieldEdit(index); !resolved) {
            return resolved;
        }
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::ResolveFieldEdit(uint32 custom) noexcept {
    const Source& source = sources_[customs_[custom].source];
    PropertyPathBuffer path;
    EditContents contents(*this, source.group);
    if (auto parsed = ParsePropertyPath(*source.type, customs_[custom].field, path, nullptr,
                                        nullptr, &contents);
        !parsed) {
        if (parsed.Error() == ErrorCode::OutOfMemory) {
            return parsed;
        }

        // 담긴 struct가 없는 것은 값의 상태다.
        if (!contents.Unset()) {
            WarnFieldEdit(custom, "is not a path of fields and array indices");
        }

        return Result<void>::Success();
    }

    if (path.KeyCount() != 0) {
        WarnFieldEdit(custom, "passes a key of a set or a map");
        return Result<void>::Success();
    }

    const FieldEdit edit{.custom = custom,
                         .group = source.group,
                         .stepStart = static_cast<uint32>(editSteps_.Size()),
                         .stepCount = static_cast<uint32>(path.count)};
    if (auto kept = editSteps_.TryAppend(Span<const PathStep>(path.steps, path.count)); !kept) {
        return kept;
    }

    return fieldEdits_.TryPushBack(edit);
}

uint32 InspectorBuilder::FindFieldEdit(uint32 group, Span<const PathStep> path) const noexcept {
    for (const FieldEdit& edit : fieldEdits_) {
        if (edit.group != group || edit.stepCount != path.Size()) {
            continue;
        }

        // 끝 단계부터 본다(배치 하나의 경로는 앞쪽이 대개 같다).
        uint32 left = edit.stepCount;
        while (left > 0) {
            const PathStep& wanted = editSteps_[edit.stepStart + left - 1];
            const PathStep& step = path[left - 1];
            if (wanted.selector != step.selector || wanted.index != step.index ||
                wanted.fieldId != step.fieldId) {
                break;
            }

            --left;
        }

        if (left == 0) {
            return edit.custom;
        }
    }

    return InspectorNoCustom;
}

void InspectorBuilder::ApplyFieldEdit(uint32 index) noexcept {
    InspectorNode& node = table_.nodes[index];
    const uint32 custom = FindFieldEdit(
        node.group, Span<const PathStep>(table_.steps.Data() + node.pathStart, node.pathCount));
    if (custom == InspectorNoCustom) {
        return;
    }

    node.pathCustom = custom;
    node.editedInPlace = true;
    if (const Text& name = customs_[custom].row->name; name.IsValid()) {
        node.nameText = name.Clone();
    }
}

bool InspectorBuilder::HasRow(const FieldSchema& field, const Frame& frame) const noexcept {
    if (!Shown(field, frame)) {
        return false;
    }

    if (fieldEdits_.IsEmpty() || frame.depth >= MaxPropertyPathSteps) {
        return true;
    }

    PathStep path[MaxPropertyPathSteps];
    for (uint32 step = 0; step < frame.depth; ++step) {
        path[step] = frame.steps[step];
    }

    path[frame.depth] = PathStep{.fieldId = field.id};
    const uint32 custom = FindFieldEdit(frame.group, Span<const PathStep>(path, frame.depth + 1));
    return custom == InspectorNoCustom || !customs_[custom].hidden;
}

void InspectorBuilder::WarnFieldEdit(uint32 custom, StringView reason) noexcept {
    const InspectorBuildCustom& built = customs_[custom];
    if (warned_ != nullptr) {
        // 다시 짓기마다 되풀이하지 않는다.
        const uint64 key =
            HashCombine(HashCombine(typeHash_, EditKeyTag), HashStringBytes(built.field));
        auto added = warned_->Add(key);
        if (added && added.Value() == InsertOutcome::AlreadyPresent) {
            return;
        }
    }

    const TypeSchema& owner = sources_[built.source].type->Schema();
    Log::Warning(LogInspector,
                 "The Inspector cannot edit the field row {Path} of {Type}; it {Reason}",
                 built.field,
                 BuilderTextView(owner.toolName.Size() != 0 ? owner.toolName : owner.name), reason);
}

Result<bool> InspectorBuilder::CheckPathIndex(const FieldSchema& field, uint32 index, uint32 custom,
                                              PathRow& row) noexcept {
    // 정적 배열은 원소 수가 고정이다.
    if (field.value.kind == ValueKind::StaticArray) {
        return Result<bool>::Success(index < field.maxElements);
    }

    if (queries_.array == nullptr) {
        return Result<bool>::Success(false);
    }

    const Span<const PathStep> steps(row.frame.steps, row.frame.depth);
    InspectorArrayCounts counts;
    queries_.array(queries_.user, row.frame.group, PropertyPath{steps, Span<const PathKey>()},
                   counts);
    // 번호가 없어도 남긴다 — 원소가 생기면 다시 짓는다.
    const InspectorPathArray array{.custom = custom,
                                   .group = row.frame.group,
                                   .pathStart = static_cast<uint32>(table_.steps.Size()),
                                   .pathCount = row.frame.depth,
                                   .counts = counts.hash};
    auto stored = table_.steps.TryAppend(steps);
    if (stored) {
        stored = table_.pathArrays.TryPushBack(array);
    }

    if (!stored) {
        return Result<bool>::Failure(stored.Error());
    }

    row.counts = HashCombine(row.counts, counts.hash);
    return Result<bool>::Success(index < counts.least);
}

Result<uint32> InspectorBuilder::AddPathNode(uint32 custom, uint32 parent, StringView top,
                                             StringView groupTag) noexcept {
    const PathRow& row = pathRows_[pathSlots_[custom]];
    String persistId(allocator_);
    if (auto named = CustomPersistId(custom, top, groupTag, persistId); !named) {
        return Result<uint32>::Failure(named.Error());
    }

    Frame frame = row.frame;
    frame.category = top;
    frame.rowDepth = frame.depth + 1;
    // 원소 수를 섞어, 원소가 지워진 뒤 옛 칸의 쓰기가 같은 번호의 다른 원소에 닿지 않게 한다.
    frame.rowSeed = HashCombine(CustomSeed(PathKeyTag, custom, top, groupTag), row.counts);
    frame.rowPersist = persistId.View();
    const usize first = table_.nodes.Size();
    currentGroup_ = frame.group;
    auto added = AddField(*row.field, *row.owner, row.fieldStruct, parent, frame, false);
    currentGroup_ = 0;
    if (!added) {
        return Result<uint32>::Failure(added.Error());
    }

    // 마디 상한에 닿았다.
    if (first >= table_.nodes.Size()) {
        return Result<uint32>::Success(InspectorNoNode);
    }

    InspectorNode& node = table_.nodes[first];
    const InspectorCustomRow& record = *customs_[custom].row;
    node.pathCustom = custom;
    node.editedInPlace = false;
    node.insideAtomic = row.insideAtomic;
    node.advanced = record.advanced;
    if (record.name.IsValid()) {
        node.nameText = record.name.Clone();
    }

    const Span<const Text> childNames = customs_[custom].childNames;
    for (usize index = 0; index < childNames.Size() && index < node.children.Size(); ++index) {
        if (childNames[index].IsValid()) {
            table_.nodes[node.children[index]].nameText = childNames[index].Clone();
        }
    }

    return Result<uint32>::Success(static_cast<uint32>(first));
}

Result<void> InspectorBuilder::AddSections(StringView top, uint32 parent) noexcept {
    for (const InspectorBuildSection& section : sections_) {
        if (section.source != currentSource_ || section.category != top ||
            section.field == nullptr || section.fieldStruct.IsEmpty()) {
            continue;
        }

        // 구획 행은 묶음 객체의 field 멤버다(경로 field → member — 바깥 field의 DisplayOnly·
        // ReadOnly·setter를 보통 struct 멤버처럼 잇는다).
        const FieldSchema& field = *section.field;
        Frame frame;
        frame.group = section.group;
        frame.steps[0] = PathStep{.fieldId = field.id};
        frame.tools[0] = BuilderTextView(EffectiveToolName(field));
        frame.depth = 1;
        frame.category = top;
        frame.displayOnly = field.editor->exposure == EditExposure::DisplayOnly;
        frame.flagReadOnly = HasFlag(field.flags, FieldFlags::ReadOnly);
        frame.topSetter = section.topSetter;
        const TypeSchema& schema = section.fieldStruct.Schema();
        currentGroup_ = section.group;
        for (const InspectorBuildSectionRow& row : section.rows) {
            const FieldSchema& member = schema.fields[row.member];
            if (!Shown(member, frame)) {
                continue;
            }

            const usize first = table_.nodes.Size();
            if (auto added = AddField(member, schema, section.fieldStruct.FieldStruct(row.member),
                                      parent, frame, false);
                !added) {
                currentGroup_ = 0;
                return added;
            }

            // 멤버 마디(FlattenStruct 멤버가 아니면 첫 새 마디)에 행 이름·persistId를 둔다.
            if (first >= table_.nodes.Size() || table_.nodes[first].field != &member ||
                table_.nodes[first].parent != parent) {
                continue;
            }

            InspectorNode& node = table_.nodes[first];
            node.sectionRow = true;
            node.keepsRatio = row.keepsRatio;
            node.nameText = row.text.Clone();
            auto named = node.displayName.TryAssign(row.name);
            if (named) {
                // "{범주 자리}/{field}.{member}"다(대상 필드 행과 겹치지 않는다).
                named = AssignCategoryPath(node.persistId, top);
            }

            const StringView parts[] = {PersistSeparator, frame.tools[0], SectionMemberSeparator,
                                        BuilderTextView(EffectiveToolName(member))};
            for (const StringView part : parts) {
                if (named) {
                    named = node.persistId.TryAppend(part);
                }
            }

            if (!named) {
                currentGroup_ = 0;
                return named;
            }
        }

        currentGroup_ = 0;
    }

    return Result<void>::Success();
}

Result<uint32> InspectorBuilder::FindOrAddGroups(uint32 parent, StringView path) noexcept {
    StringView head;
    StringView rest;
    if (!path.Split(CategorySeparator, head, rest, StringComparison::CaseSensitive)) {
        return Result<uint32>::Success(parent);
    }

    // instance 묶음 행 아래의 하위 범주는 그 instance의 것이다(다른 컴포넌트와 이름이 같아도 키와
    // 펼침 기억이 갈린다).
    const bool owned = table_.nodes[parent].instanceGroup;
    uint32 current = parent;
    usize consumed = head.ByteCount();
    while (true) {
        StringView segment;
        StringView next;
        const bool more =
            rest.Split(CategorySeparator, segment, next, StringComparison::CaseSensitive);
        if (!more) {
            segment = rest;
        }

        consumed += CategorySeparator.ByteCount() + segment.ByteCount();
        const StringView prefix = path.SliceBytes(0, consumed);
        uint32 found = InspectorNoNode;
        for (const uint32 child : table_.nodes[current].children) {
            const InspectorNode& node = table_.nodes[child];
            if (node.kind == InspectorNodeKind::Group && !node.instanceGroup &&
                node.displayName.View() == segment) {
                found = child;
                break;
            }
        }

        if (found == InspectorNoNode) {
            uint64 seed =
                HashCombine(HashCombine(typeHash_, CategoryKeyTag), HashStringBytes(prefix));
            if (owned) {
                seed = HashCombine(seed, HashStringBytes(sources_[currentSource_].instance));
            }

            auto added = AddNode(InspectorNodeKind::Group, current, seed);
            if (!added || added.Value() == InspectorNoNode) {
                return added;
            }

            // 묶음 행 Text는 그 묶음까지의 경로 Text다(LZ5a3b1 — "Behavior|Limits").
            auto heading = CategoryText(prefix);
            if (!heading) {
                return Result<uint32>::Failure(heading.Error());
            }

            found = added.Value();
            InspectorNode& node = table_.nodes[found];
            node.nameText = Move(heading.Value());
            if (auto named = node.displayName.TryAssign(segment); !named) {
                return Result<uint32>::Failure(named.Error());
            }

            auto persisted =
                owned ? AssignCategoryPath(node.persistId, prefix)
                      : AssignJoined(node.persistId, typeTool_, PersistSeparator, prefix);
            if (!persisted) {
                return Result<uint32>::Failure(persisted.Error());
            }
        }

        current = found;
        if (!more) {
            return Result<uint32>::Success(current);
        }

        rest = next;
    }
}

Result<void> InspectorBuilder::AddField(const FieldSchema& field, const TypeSchema& owner,
                                        StructView fieldStruct, uint32 parent, Frame& frame,
                                        bool topLevel) noexcept {
    if (frame.depth >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const FieldEditorMeta& meta = *field.editor;
    const bool savedDisplayOnly = frame.displayOnly;
    const bool savedReadOnly = frame.flagReadOnly;
    frame.steps[frame.depth] = PathStep{.fieldId = field.id};
    frame.tools[frame.depth] = BuilderTextView(EffectiveToolName(field));
    ++frame.depth;
    frame.displayOnly = frame.displayOnly || meta.exposure == EditExposure::DisplayOnly;
    frame.flagReadOnly = frame.flagReadOnly || HasFlag(field.flags, FieldFlags::ReadOnly);

    Result<void> done = Result<void>::Success();
    const bool structField = field.value.kind == ValueKind::Struct;
    // 필드 경로 행 자신은 FlattenStruct여도 이름 있는 행 하나다(배치가 그 필드를 골랐다).
    const bool pathRow = frame.depth == frame.rowDepth;
    if (structField && !pathRow && HasFlag(meta.flags, FieldEditFlags::FlattenStruct)) {
        // struct 안의 FlattenStruct(UE ShowOnlyInnerProperties): 바깥 마디 없이 멤버를 이 자리에
        // 둔다(경로는 struct를 지난다). 범주 자리의 FlattenStruct는 CollectEntry가 먼저 펼친다.
        done = AddMembers(fieldStruct, parent, frame);
    } else {
        // 원소 안 멤버는 원소 번호도 씨앗에 넣는다(원소마다 키가 정해진다 — 다시 지어도 같다).
        uint64 seed = HashCombine(frame.rowDepth != 0 ? frame.rowSeed : typeHash_, FieldKeyTag);
        for (uint32 step = 0; step < frame.depth; ++step) {
            seed = HashCombine(seed, Hash<Guid>{}(frame.steps[step].fieldId));
            if (frame.steps[step].selector != PathSelector::None) {
                seed = HashCombine(seed, static_cast<uint64>(frame.elements[step]));
            }
        }

        // 플랫폼별 값은 기본값 칸과 덮어쓰기 행이다(29장 ST6d8 — Default·perPlatform 멤버 행을
        // 만들지 않는다).
        InspectorPlatformFields platforms;
        const bool platformField = structField && queries_.platforms != nullptr &&
                                   FindPlatformFields(field.value, fieldStruct, platforms);
        const bool arrayField = IsContainerField(field);
        const bool optionalField = field.value.kind == ValueKind::Optional;
        const bool instancedField = field.value.kind == ValueKind::InstancedStruct;
        const InspectorNodeKind kind = platformField    ? InspectorNodeKind::Value
                                       : structField    ? InspectorNodeKind::Struct
                                       : arrayField     ? InspectorNodeKind::Container
                                       : optionalField  ? InspectorNodeKind::Optional
                                       : instancedField ? InspectorNodeKind::Instanced
                                                        : InspectorNodeKind::Value;
        auto added = AddNode(kind, parent, seed);
        if (!added) {
            done = Result<void>::Failure(added.Error());
        } else if (added.Value() != InspectorNoNode) {
            done = FillFieldNode(added.Value(), field, owner, frame, topLevel);
            if (done && platformField) {
                done = AddPlatforms(added.Value(), platforms, seed, frame);
            } else if (done && structField) {
                done = AddMembers(fieldStruct, added.Value(), frame);
            } else if (done && arrayField) {
                done = AddElements(field, fieldStruct, added.Value(), seed, frame);
            } else if (done && optionalField) {
                done = AddOptional(field, fieldStruct, added.Value(), seed, frame);
            } else if (done && instancedField) {
                done = AddInstanced(added.Value(), frame);
            }
        }
    }

    --frame.depth;
    frame.displayOnly = savedDisplayOnly;
    frame.flagReadOnly = savedReadOnly;
    return done;
}

Result<void> InspectorBuilder::StorePath(InspectorNode& node, const Frame& frame) noexcept {
    const auto pathStart = static_cast<uint32>(table_.steps.Size());
    const auto keyStart = static_cast<uint32>(table_.keys.Size());
    if (auto stored = table_.steps.TryAppend(Span<const PathStep>(frame.steps, frame.depth));
        !stored) {
        return stored;
    }

    if (auto stored = table_.keys.TryAppend(Span<const PathKey>(frame.keys, frame.keyCount));
        !stored) {
        return stored;
    }

    node.pathStart = pathStart;
    node.pathCount = frame.depth;
    node.keyStart = keyStart;
    node.keyCount = frame.keyCount;
    node.fieldClass = frame.fieldClass;
    node.classFilter = frame.classFilter;
    node.fieldAsset = frame.fieldAsset;
    return Result<void>::Success();
}

SharedPtr<InspectorFieldOptions>
InspectorBuilder::LayoutOptionsOf(const Frame& frame) const noexcept {
    const InspectorLayoutBuilder* const layout = sources_[currentSource_].layout;
    if (layout == nullptr || frame.insideInstanced) {
        return {};
    }

    for (uint32 step = 0; step < frame.depth; ++step) {
        if (frame.steps[step].selector != PathSelector::None) {
            return {};
        }
    }

    return layout->FieldOptionsOf(Span<const StringView>(frame.tools, frame.depth));
}

Result<void> InspectorBuilder::FillFieldNode(uint32 index, const FieldSchema& field,
                                             const TypeSchema& owner, const Frame& frame,
                                             bool topLevel) noexcept {
    InspectorNode& node = table_.nodes[index];
    if (auto stored = StorePath(node, frame); !stored) {
        return stored;
    }

    node.field = &field;
    if (const InspectorLayoutBuilder* layout = sources_[currentSource_].layout;
        layout != nullptr && frame.depth == 1) {
        const StringView tool = BuilderTextView(EffectiveToolName(field));
        node.layoutToggle = layout->FieldToggleOf(tool);
        if (const Text* note = layout->FieldNoteOf(tool)) {
            node.layoutNote = note->Clone();
        }
    }

    node.layoutOptions = LayoutOptionsOf(frame);
    // 배치의 체크 상자가 있으면 필드 자신의 토글 상자를 대신한다(29장 ST6d14).
    node.toggle = node.layoutToggle ? nullptr : InlineToggleOf(field, owner, node.toggleWhenTrue);
    node.value = field.value;
    node.internalName = BuilderTextView(EffectiveToolName(field));
    node.advanced = topLevel && HasFlag(field.editor->flags, FieldEditFlags::Advanced);
    // PropertyBag 행은 늘 읽기 전용이다(요약만 — 28.6절 B9n4b).
    node.readOnly = frame.displayOnly || (frame.flagReadOnly && !frame.topSetter) ||
                    field.value.kind == ValueKind::PropertyBag;
    if (auto named = FieldDisplayNameSource(field, node.displayName); !named) {
        return named;
    }

    if (auto texts = FillFieldTexts(node, field, owner); !texts) {
        return texts;
    }

    // persistId는 "타입 도구 이름/범주 경로[/instance]/필드/멤버…"다(29.4절 2, 47.5.1절 6). 필드
    // 경로 행은 배치가 정한 persistId가 그 행 필드까지를 대신하고 자식 마디가 뒤를 잇는다(29장
    // ST6d7).
    const bool inPathRow = frame.rowDepth != 0;
    auto persisted = inPathRow ? AssignJoined(node.persistId, frame.rowPersist)
                               : AssignCategoryPath(node.persistId, frame.category);
    if (!persisted) {
        return persisted;
    }

    const uint32 rowStep = inPathRow ? frame.rowDepth - 1 : 0;
    for (uint32 step = rowStep; step < frame.depth; ++step) {
        if (!inPathRow || step != rowStep) {
            if (auto separated = node.persistId.TryAppend(PersistSeparator); !separated) {
                return separated;
            }

            if (auto appended = node.persistId.TryAppend(frame.tools[step]); !appended) {
                return appended;
            }
        }

        // 원소 안 멤버는 원소 번호 마디가 따른다(".../entries/1/weight" — 원소 행과 같은 모양,
        // Set·Map은 삽입 순번).
        if (frame.steps[step].selector != PathSelector::None && step + 1 < frame.depth) {
            if (auto separated = node.persistId.TryAppend(PersistSeparator); !separated) {
                return separated;
            }

            if (auto appended = AppendIndex(node.persistId, frame.elements[step]); !appended) {
                return appended;
            }
        }
    }

    // 필드 경로 행 자신은 제 기록을 따른다(AddPathNode가 단다).
    if (!inPathRow || frame.depth != frame.rowDepth) {
        ApplyFieldEdit(index);
    }

    return Result<void>::Success();
}

Result<void> InspectorBuilder::AddOptional(const FieldSchema& field, StructView innerStruct,
                                           uint32 index, uint64 seed, Frame& frame) noexcept {
    // 행 값 형식은 안쪽 형식이다(모든 대상이 set이면 단일 값은 이 마디로 읽고 쓴다 — PathRead의
    // present).
    const bool structInner = field.element.kind == ValueKind::Struct;
    InspectorShape shape;
    if (queries_.shape != nullptr) {
        TypeLease unused;
        queries_.shape(queries_.user, frame.group, table_.PathOf(table_.nodes[index]),
                       ValueKind::Optional, structInner, shape, unused);
    }

    InspectorNode& node = table_.nodes[index];
    node.value = field.element;
    node.shape = shape;
    if (!structInner || shape.state != InspectorShapeState::Same || !shape.set) {
        return Result<void>::Success();
    }

    // 안쪽 플랫폼별 값은 기본값이 이 마디의 값이다(29장 ST6d8).
    InspectorPlatformFields platforms;
    if (queries_.platforms != nullptr &&
        FindPlatformFields(field.element, innerStruct, platforms)) {
        return AddPlatforms(index, platforms, seed, frame);
    }

    return AddMembers(innerStruct, index, frame);
}

Result<void> InspectorBuilder::AddPlatforms(uint32 index, const InspectorPlatformFields& fields,
                                            uint64 seed, Frame& frame) noexcept {
    if (frame.depth >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 last = frame.depth++;
    const uint32 savedKeys = frame.keyCount;
    frame.steps[last] = PathStep{.fieldId = fields.overrides->id};
    InspectorPlatformNames overrides(allocator_);
    const PropertyPath mapPath{Span<const PathStep>(frame.steps, frame.depth),
                               Span<const PathKey>(frame.keys, frame.keyCount)};
    const bool known = queries_.platforms(queries_.user, frame.group, mapPath, overrides);
    if (!known) {
        overrides.names.Clear();
    }

    // 행의 값은 기본값이다(메타 — 범위·단위·도움말 — 와 이름·persistId는 바깥 필드 것 그대로).
    frame.steps[last] = PathStep{.fieldId = fields.defaultValue->id};
    InspectorNode& head = table_.nodes[index];
    Result<void> done = StorePath(head, frame);
    head.value = fields.defaultValue->value;
    head.platformHeader = true;
    head.platformMap = fields.overrides;
    head.platformNames = known ? overrides.hash : 0;
    if (done && !overrides.names.IsEmpty() && savedKeys >= MaxPropertyPathSteps) {
        done = Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (InspectorPlatformName& entry : overrides.names) {
        if (!done) {
            break;
        }

        // 표가 키 wire를 쥔다(바깥 배열이 자라도 안쪽 버퍼 주소는 그대로다).
        done = table_.keyWires.TryPushBack(Move(entry.wire));
        if (!done) {
            break;
        }

        const Array<uint8>& wire = table_.keyWires[table_.keyWires.Size() - 1];
        frame.keys[savedKeys] = PathKey{.kind = ValueKind::Name, .wire = wire.View()};
        frame.keyCount = savedKeys + 1;
        frame.steps[last] = PathStep{
            .fieldId = fields.overrides->id, .index = savedKeys, .selector = PathSelector::Key};
        auto name = ReadPathKey(frame.keys[savedKeys]);
        if (!name) {
            done = Result<void>::Failure(name.Error());
            break;
        }

        const StringView text = name.Value().text.IsEmpty() ? NoneKeyText : name.Value().text;
        auto added =
            AddPlatformOverride(index, *fields.overrides, text, entry.partial, seed, frame);
        if (!added) {
            done = Result<void>::Failure(added.Error());
        } else if (!added.Value()) {
            break;
        }
    }

    frame.keyCount = savedKeys;
    --frame.depth;
    return done;
}

Result<bool> InspectorBuilder::AddPlatformOverride(uint32 head, const FieldSchema& map,
                                                   StringView name, bool partial, uint64 seed,
                                                   const Frame& frame) noexcept {
    auto added = AddNode(InspectorNodeKind::Value, head,
                         HashCombine(seed, HashStringBytesIgnoringAsciiCase(name)));
    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    if (added.Value() == InspectorNoNode) {
        return Result<bool>::Success(false);
    }

    const InspectorNode& owner = table_.nodes[head];
    InspectorNode& node = table_.nodes[added.Value()];
    auto done = StorePath(node, frame);
    node.field = owner.field;
    node.value = map.element;
    node.readOnly = owner.readOnly;
    node.platformOverride = true;
    node.platformPartial = partial;
    if (done) {
        done = node.displayName.TryAssign(name);
    }

    if (done) {
        done = AssignJoined(node.persistId, owner.persistId.View(), PersistSeparator, name);
    }

    if (!done) {
        return Result<bool>::Failure(done.Error());
    }

    // 이름은 TargetProfile id다(번역하지 않는다).
    node.nameText = Text::FromValue(name);
    return node.nameText.IsValid() ? Result<bool>::Success(true)
                                   : Result<bool>::Failure(ErrorCode::OutOfMemory);
}

Result<void> InspectorBuilder::AddInstanced(uint32 index, Frame& frame) noexcept {
    // 모든 대상이 같은 형으로 차 있으면 담긴 struct 멤버가 자식이다(멤버 경로는 그 struct 필드
    // 단계 — 리플렉션 B9j). 표가 그 lease를 쥐어 멤버 스키마를 지킨다.
    InspectorShape shape;
    TypeLease lease;
    if (queries_.shape != nullptr) {
        queries_.shape(queries_.user, frame.group, table_.PathOf(table_.nodes[index]),
                       ValueKind::InstancedStruct, false, shape, lease);
    }

    table_.nodes[index].shape = shape;
    if (shape.state != InspectorShapeState::Same || !shape.set || !lease.IsValid()) {
        return Result<void>::Success();
    }

    const StructView view = lease.Struct();
    if (auto kept = table_.leases.TryPushBack(Move(lease)); !kept) {
        return kept;
    }

    const bool wasInside = frame.insideInstanced;
    frame.insideInstanced = true;
    auto added = AddMembers(view, index, frame);
    frame.insideInstanced = wasInside;
    return added;
}

Result<void> InspectorBuilder::AddElements(const FieldSchema& field, StructView elementStruct,
                                           uint32 container, uint64 seed, Frame& frame) noexcept {
    // 원소 수(Set·Map은 키도)는 정적 배열이면 고정, 아니면 원본에 묻는다(대상마다 다르면 원소 행
    // 없음 — 29장 ST6b3b 세부 3·4).
    const bool keyed = IsKeyedField(field);
    const bool set = field.value.kind == ValueKind::Set;
    InspectorElements elements(allocator_);
    bool known = false;
    if (field.value.kind == ValueKind::StaticArray) {
        elements.count = field.maxElements;
        known = true;
    } else if (queries_.count != nullptr) {
        known = queries_.count(queries_.user, frame.group, table_.PathOf(table_.nodes[container]),
                               keyed, elements);
    }

    // 원본은 Set·Map 키를 원소 수만큼 준다(아니면 계약 위반).
    if (known && keyed && elements.wires.Size() != elements.count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = known ? elements.count : 0;
    table_.nodes[container].countKnown = known;
    table_.nodes[container].count = count;
    if (!known) {
        return Result<void>::Success();
    }

    const uint32 shown = count < InspectorMaxElementRows ? count : InspectorMaxElementRows;
    // 보일 원소의 키를 표로 옮긴다(키마다 자기 버퍼라 옮겨도 wire 주소가 그대로다).
    const auto wireBase = static_cast<uint32>(table_.keyWires.Size());
    for (uint32 index = 0; keyed && index < shown; ++index) {
        if (auto moved = table_.keyWires.TryPushBack(Move(elements.wires[index])); !moved) {
            return moved;
        }
    }

    // Set 원소는 키뿐이라 Key 마디, Map 값·배열 원소는 값 종류대로다.
    const ValueType keyType = set ? field.element : field.key;
    // 플랫폼별 값 원소·Map 값은 기본값이 그 행의 값이다(29장 ST6d8).
    InspectorPlatformFields platforms;
    const bool platformElement = !set && queries_.platforms != nullptr &&
                                 FindPlatformFields(field.element, elementStruct, platforms);
    const bool structElement = field.element.kind == ValueKind::Struct && !platformElement;
    const bool instancedElement = field.element.kind == ValueKind::InstancedStruct;
    const InspectorNodeKind kind = set                ? InspectorNodeKind::Key
                                   : structElement    ? InspectorNodeKind::Struct
                                   : instancedElement ? InspectorNodeKind::Instanced
                                                      : InspectorNodeKind::Value;
    const uint32 last = frame.depth - 1;
    const PathStep saved = frame.steps[last];
    const uint32 savedKeys = frame.keyCount;
    if (keyed && savedKeys >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Result<void> done = Result<void>::Success();
    for (uint32 index = 0; index < shown && done; ++index) {
        frame.elements[last] = index;
        if (keyed) {
            frame.steps[last] =
                PathStep{.fieldId = field.id, .index = savedKeys, .selector = PathSelector::Key};
            frame.keys[savedKeys] =
                PathKey{.kind = keyType.kind, .wire = table_.keyWires[wireBase + index].View()};
            frame.keyCount = savedKeys + 1;
        } else {
            frame.steps[last] =
                PathStep{.fieldId = field.id, .index = index, .selector = PathSelector::Index};
        }

        const uint64 elementSeed = HashCombine(seed, static_cast<uint64>(index));
        auto added = AddNode(kind, container, elementSeed);
        if (!added) {
            done = Result<void>::Failure(added.Error());
            break;
        }

        if (added.Value() == InspectorNoNode) {
            break;
        }

        done = FillElementNode(added.Value(), container, index, frame);
        // Map 원소 이름은 키 글자다(UE Map 원소 행은 키가 이름 칸). Set 원소는 번호 이름이고 값
        // 칸이 키 글자다.
        if (done && keyed) {
            InspectorNode& node = table_.nodes[added.Value()];
            String& text = set ? node.keyText : node.displayName;
            text.Clear();
            done = KeyText(keyType, frame.keys[savedKeys], text);
        }

        // 원소 행 이름은 값 글자다(번호·Map 키 — 번역하지 않는다, LZ5a3b1).
        if (done) {
            InspectorNode& node = table_.nodes[added.Value()];
            node.nameText = Text::FromValue(node.displayName.View());
            if (!node.nameText.IsValid()) {
                done = Result<void>::Failure(ErrorCode::OutOfMemory);
            } else {
                ApplyFieldEdit(added.Value());
            }
        }

        if (done && platformElement) {
            done = AddPlatforms(added.Value(), platforms, elementSeed, frame);
        } else if (done && structElement) {
            done = AddMembers(elementStruct, added.Value(), frame);
        } else if (done && instancedElement) {
            done = AddInstanced(added.Value(), frame);
        }
    }

    frame.steps[last] = saved;
    frame.keyCount = savedKeys;
    if (!done || count <= shown) {
        return done;
    }

    auto added = AddNode(InspectorNodeKind::More, container, HashCombine(seed, MoreKeyTag));
    if (!added || added.Value() == InspectorNoNode) {
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    // "{Count} more elements"(읽기 전용 — 경로는 머리 것).
    const InspectorNode& head = table_.nodes[container];
    InspectorNode& more = table_.nodes[added.Value()];
    more.pathStart = head.pathStart;
    more.pathCount = head.pathCount;
    more.keyStart = head.keyStart;
    more.keyCount = head.keyCount;
    more.field = head.field;
    more.value = head.field->element;
    more.count = count - shown;
    more.readOnly = true;
    more.nameText = MoreElementsText.Format({{"Count", static_cast<int64>(more.count)}});
    if (!more.nameText.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return AssignJoined(more.persistId, head.persistId.View(), PersistSeparator, MorePersistName);
}

Result<void> InspectorBuilder::FillElementNode(uint32 index, uint32 container, uint32 element,
                                               const Frame& frame) noexcept {
    // 원소 행의 메타(노출·범위·도움말)는 컨테이너 필드 것이다(UE 배열 원소와 같다).
    const InspectorNode& head = table_.nodes[container];
    InspectorNode& node = table_.nodes[index];
    if (auto stored = StorePath(node, frame); !stored) {
        return stored;
    }

    node.field = head.field;
    node.value = head.field->element;
    node.element = element;
    node.internalName = head.internalName;
    node.toolTipText = head.toolTipText.Clone();
    // PropertyBag 원소·Map 값 행은 늘 읽기 전용이다(머리 행은 컨테이너 편집이 된다 — 28.6절 B9n4b).
    node.readOnly = head.readOnly || node.value.kind == ValueKind::PropertyBag;
    if (auto named = AppendIndex(node.displayName, element); !named) {
        return named;
    }

    if (auto persisted = AssignJoined(node.persistId, head.persistId.View(), PersistSeparator);
        !persisted) {
        return persisted;
    }

    return AppendIndex(node.persistId, element);
}

Result<void> InspectorBuilder::KeyText(ValueType keyType, const PathKey& key,
                                       String& out) noexcept {
    auto read = ReadPathKey(key);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const PathKeyValue& value = read.Value();
    StringBuilder<> text(allocator_);
    Result<void> written = Result<void>::Success();
    switch (keyType.kind) {
    case ValueKind::ClassReference: {
        if (value.guid == Guid{}) {
            return out.TryAssign(NoneKeyText);
        }

        auto type = types_.Acquire(value.guid);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        return TypeDisplayNameSource(type.Value().Schema(), out);
    }
    case ValueKind::SoftObjectReference:
        return out.TryAssign(value.text.IsEmpty() ? NoneKeyText : value.text);
    case ValueKind::Name:
        // None은 빈 표시 문자열로 저장된다(PathKey.h) — 이름 칸은 UE처럼 "None"이다.
        return out.TryAssign(value.text.IsEmpty() ? NoneKeyText : value.text);
    case ValueKind::Enum: {
        auto lease = types_.AcquireValueType(keyType.type, TypeKind::Enum);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        written = AppendScalarText(keyType, &lease.Value().Enum(), value, text);
        if (!written && written.Error() == ErrorCode::Unsupported) {
            // 이름 있는 열거자가 아닌 값(옛 데이터)은 정수로 보이고 알린다.
            Log::Warning(LogInspector,
                         "The Inspector shows a set or map key of {Enum} as the number {Value}; no "
                         "enumerator has that value",
                         lease.Value().Name(), value.signedInteger);
            StringBuilder<> number(allocator_);
            if (auto formatted = number.TryAppendFormat("{}", value.signedInteger); !formatted) {
                return formatted;
            }

            return out.TryAssign(number.View());
        }

        break;
    }
    default:
        written = AppendScalarText(keyType, nullptr, value, text);
        break;
    }

    if (!written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Result<void> InspectorBuilder::AddMembers(StructView view, uint32 parent, Frame& frame) noexcept {
    // struct 필드는 등록이 struct를 의존으로 붙잡으므로 view가 늘 있다(없으면 스키마 계약 위반).
    if (view.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TypeSchema& schema = view.Schema();
    Array<uint32> all(allocator_);
    if (auto ordered = MemberOrder(view, all, allocator_); !ordered) {
        return ordered;
    }

    Array<uint32> order(allocator_);
    for (const uint32 index : all) {
        if (HasRow(schema.fields[index], frame)) {
            if (auto pushed = order.TryPushBack(index); !pushed) {
                return pushed;
            }
        }
    }

    auto fieldAt = [&](uint32 item) noexcept -> const FieldSchema& { return schema.fields[item]; };

    if (auto ordered = ApplyDisplayAfter(order, fieldAt, allocator_); !ordered) {
        return ordered;
    }

    for (const uint32 item : order) {
        if (auto added =
                AddField(schema.fields[item], schema, view.FieldStruct(item), parent, frame, false);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<uint32> InspectorBuilder::AddNode(InspectorNodeKind kind, uint32 parent,
                                         uint64 seed) noexcept {
    if (table_.nodes.Size() >= InspectorMaxNodes) {
        truncated_ = true;
        return Result<uint32>::Success(InspectorNoNode);
    }

    const uint32 index = static_cast<uint32>(table_.nodes.Size());
    InspectorNode node(allocator_);
    // 묶음 마디는 묶음 번호를 씨앗에 섞는다(묶음 객체 기준 경로가 대상 경로와 같아도 키가 다르다).
    node.key = UniqueKey(currentGroup_ != 0 ? HashCombine(seed, currentGroup_) : seed);
    node.kind = kind;
    node.parent = parent;
    node.group = currentGroup_;
    const uint64 key = node.key;
    if (auto pushed = table_.nodes.TryPushBack(Move(node)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    if (auto indexed = table_.index.Insert(key, index); !indexed) {
        return Result<uint32>::Failure(indexed.Error());
    }

    auto linked = parent == InspectorNoNode ? table_.roots.TryPushBack(index)
                                            : table_.nodes[parent].children.TryPushBack(index);
    if (!linked) {
        return Result<uint32>::Failure(linked.Error());
    }

    return Result<uint32>::Success(index);
}

uint64 InspectorBuilder::UniqueKey(uint64 seed) const noexcept {
    // 격자 키 규칙(0 아님, 고급 펼침 비트 없음 — PropertyGrid)에 맞추고, 드물게 겹치면 같은
    // 씨앗에서 정해진 다음 값으로 옮긴다(다시 지어도 같은 순서면 같은 키다).
    uint64 key = MixHash(seed) & ~ui::PropertyGridAdvancedKeyBit;
    while (key == 0 || table_.index.Contains(key)) {
        key = MixHash(key + 1) & ~ui::PropertyGridAdvancedKeyBit;
    }

    return key;
}

} // namespace rocks::editor
