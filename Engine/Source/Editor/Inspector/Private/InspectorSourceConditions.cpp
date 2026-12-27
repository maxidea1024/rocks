#include "Editors/ValueEditorSupport.h"
#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/EditorDisplayText.h>
#include <Object/PropertyPath.h>
#include <Object/ValueText.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Numeric/NumericUnitFormat.h>

// 편집 조건·숨김·검색 글자·펼침 기억이다(Docs/Design/RocksStrata 29장 ST6c1 세부 3–8).
namespace rocks::editor {

namespace {

// 인라인 토글 Transaction 제목 앞뒤다(UE "Set {0} edit condition state " — 끝 공백은 뺐다).
constexpr StringView ToggleTitlePrefix = "Set ";
constexpr StringView ToggleTitleSuffix = " edit condition state";

// 검색 값 글자 버퍼의 안쪽 크기다(넘으면 할당한다).
constexpr usize ValueTextInlineBytes = 64;

// 필드 도구 이름 글자다(조건 평가 로그용).
StringView ToolNameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

// 필드 마디인지다(편집 조건을 가진 자리 — 원소 행·범주·남은 수·Set 키 행·플랫폼 덮어쓰기 행이
// 아님).
bool IsFieldNode(const InspectorNode& node) noexcept {
    if (node.field == nullptr || node.element != InspectorNoElement || node.pathCount == 0 ||
        node.platformOverride) {
        return false;
    }

    switch (node.kind) {
    case InspectorNodeKind::Value:
    case InspectorNodeKind::Struct:
    case InspectorNodeKind::Container:
    case InspectorNodeKind::Optional:
    case InspectorNodeKind::Instanced:
        return true;
    default:
        return false;
    }
}

// 숫자 종류가 정수인지다.
bool IsIntegerValueKind(ValueKind kind) noexcept {
    return IsNumericValueKind(kind) && kind != ValueKind::Float32 && kind != ValueKind::Float64;
}

} // namespace

bool InspectorSource::QueryShown(void* user, uint32 group, const FieldSchema& field,
                                 PropertyPath ownerPath) noexcept {
    return static_cast<InspectorSource*>(user)->FieldShown(group, field, ownerPath);
}

bool InspectorSource::FieldShown(uint32 group, const FieldSchema& field,
                                 PropertyPath ownerPath) noexcept {
    const FieldEditorMeta& meta = *field.editor;
    // 편집 위치는 명령 6단계와 같은 판정이다(STD115 — 하나라도 맞지 않으면 숨김).
    if (document_ != nullptr) {
        for (const ObjectHandle target : TargetsOf(group)) {
            if (!AllowsEditScope(meta.scope, document_->TargetScope(target))) {
                return false;
            }
        }
    }

    if (ownerPath.steps.IsEmpty() && HiddenByTargetClass(group, field)) {
        return false;
    }

    if (meta.showIf.ops.IsEmpty()) {
        return true;
    }

    // 모든 대상이 False일 때만 숨긴다(Indeterminate·평가 실패는 보임 — 평가 실패 로그는
    // EvaluateEditCondition이 낸다).
    auto shown = EvaluateCondition(group, field, meta.showIf, ownerPath, ToolNameOf(field));
    const bool hidden = shown && shown.Value() == EditConditionResult::False;
    const ShowCheck check{.field = &field,
                          .stepStart = static_cast<uint32>(showSteps_.Size()),
                          .stepCount = static_cast<uint32>(ownerPath.steps.Size()),
                          .keyStart = static_cast<uint32>(showKeys_.Size()),
                          .keyCount = static_cast<uint32>(ownerPath.keys.Size()),
                          .group = group,
                          .hidden = hidden};
    auto remembered = showSteps_.TryAppend(ownerPath.steps);
    if (remembered) {
        remembered = showKeys_.TryAppend(ownerPath.keys);
    }

    if (remembered) {
        remembered = showChecks_.TryPushBack(check);
    }

    if (!remembered) {
        Log::Warning(LogInspector,
                     "The Inspector could not remember the ShowIf of {Field} ({Error}); the row "
                     "is not rebuilt when the condition changes",
                     ToolNameOf(field), ErrorCodeName(remembered.Error()));
    }

    return !hidden;
}

bool InspectorSource::HiddenByTargetClass(uint32 group, const FieldSchema& field) const noexcept {
    ObjectRegistry& registry = Registry();
    TypeId checked;
    for (const ObjectHandle target : TargetsOf(group)) {
        auto type = registry.AcquireType(Access(), target);
        // 같은 클래스가 이어지면 앞 판정과 같다. 읽지 못한 대상은 대상 확인이 따로 알린다.
        if (!type || type.Value().Id() == checked) {
            continue;
        }

        checked = type.Value().Id();
        // 편집 블록이 없는 클래스(Sparks)는 블록이 있는 가장 가까운 조상의 목록을 쓴다.
        TypeLease at = Move(type.Value());
        while (at.Schema().editor == nullptr && at.Schema().baseType != TypeId{}) {
            auto parent = registry.Types().Acquire(at.Schema().baseType);
            if (!parent) {
                Log::Warning(LogInspector,
                             "The Inspector could not read the base class of {Type} ({Error}); its "
                             "hidden fields are shown",
                             at.Name(), ErrorCodeName(parent.Error()));
                break;
            }

            at = Move(parent.Value());
        }

        if (IsFieldHiddenByType(at.Schema().editor, field.id)) {
            return true;
        }
    }

    return false;
}

Result<EditConditionResult>
InspectorSource::EvaluateCondition(uint32 group, const FieldSchema& field,
                                   const EditConditionProgram& program, PropertyPath ownerPath,
                                   StringView diagnostic) const noexcept {
    const Span<const ObjectHandle> targets = TargetsOf(group);
    Array<EditConditionOwner> owners(allocator_);
    if (auto reserved = owners.TryReserve(targets.Size()); !reserved) {
        return Result<EditConditionResult>::Failure(reserved.Error());
    }

    for (const ObjectHandle target : targets) {
        (void)owners.TryPushBack(EditConditionOwner{PathTarget(target), ownerPath});
    }

    ObjectRegistry& registry = Registry();
    const EditConditionTarget condition{.registry = &registry,
                                        .access = &Access(),
                                        .types = &registry.Types(),
                                        .allocator = &allocator_,
                                        .owners = owners.View(),
                                        .ownerType = GroupType(group),
                                        .field = field.id,
                                        .fieldPath = diagnostic};
    return EvaluateEditCondition(condition, program);
}

PropertyPath InspectorSource::ShowOwnerPath(const ShowCheck& check) const noexcept {
    return PropertyPath{Span<const PathStep>(showSteps_.Data() + check.stepStart, check.stepCount),
                        Span<const PathKey>(showKeys_.Data() + check.keyStart, check.keyCount)};
}

PropertyPath InspectorSource::OwnerPathOf(const InspectorNode& node) const noexcept {
    const PropertyPath path = table_.FieldPathOf(node);
    const usize steps = path.steps.Size() - 1;
    // 끝 단계가 Key 선택자면 그 키는 주인 경로에 들지 않는다(필드 마디는 선택자가 없다).
    const usize keys = path.steps[steps].selector == PathSelector::Key && !path.keys.IsEmpty()
                           ? path.keys.Size() - 1
                           : path.keys.Size();
    return PropertyPath{Span<const PathStep>(path.steps.Data(), steps),
                        Span<const PathKey>(path.keys.Data(), keys)};
}

void InspectorSource::ReadConditions() noexcept {
    if (targets_.IsEmpty()) {
        return;
    }

    // 값을 읽다가 다시 지어야 함을 알았으면 행이 가리키는 원소가 이미 없거나 형이 바뀌었을 수 있다.
    // 그때는 조건을 평가하지 않는다.
    const bool stale = structureChanged_;

    // ShowIf 결과가 지을 때와 다르면 행이 생기거나 사라진다 — 다시 짓는다(STD113).
    for (const ShowCheck& check : showChecks_) {
        if (structureChanged_) {
            break;
        }

        auto shown = EvaluateCondition(check.group, *check.field, check.field->editor->showIf,
                                       ShowOwnerPath(check), ToolNameOf(*check.field));
        const bool hidden = shown && shown.Value() == EditConditionResult::False;
        if (hidden != check.hidden) {
            structureChanged_ = true;
        }
    }

    // 부모가 앞 번호라(마디는 부모 다음에 만든다) 한 번 훑기로 꺼짐이 아래로 이어진다. 평가하지
    // 않을 때는 앞선 판정을 둔다. ShowIf만 바뀐 때는 원소가 그대로 있으므로 평가한다.
    for (InspectorNode& node : table_.nodes) {
        if (!stale) {
            node.condition = EditConditionResult::True;
        }

        if (!stale && !node.pathStale && IsFieldNode(node) && node.field->editor != nullptr &&
            !node.field->editor->enableIf.ops.IsEmpty()) {
            // 평가 실패는 켜짐이다(EditorMetadata 3.4절 — 로그는 평가 함수가 낸다).
            auto evaluated =
                EvaluateCondition(node.group, *node.field, node.field->editor->enableIf,
                                  OwnerPathOf(node), node.persistId.View());
            if (evaluated) {
                node.condition = evaluated.Value();
            }
        }

        const InspectorNode* parent =
            node.parent != InspectorNoNode ? &table_.nodes[node.parent] : nullptr;
        node.toggledOff = (parent != nullptr && parent->toggledOff) ||
                          (node.layoutToggle && node.layoutState == ui::CheckState::Unchecked);
        node.conditionOff = (parent != nullptr && parent->conditionOff) || node.rowOff ||
                            node.toggledOff || node.condition == EditConditionResult::False;
    }
}

void InspectorSource::ReadLayoutToggles() noexcept {
    // 묻는 동안 표를 다시 짓지 않는다(배치 주인의 약속 — InspectorFieldToggle). 요청은 미룬다.
    const CustomCall call(*this);
    for (InspectorNode& node : table_.nodes) {
        if (node.layoutToggle) {
            node.layoutState = node.layoutToggle->state.Execute();
        }
    }
}

bool InspectorSource::CanUseLayoutToggle(const InspectorNode& node) const noexcept {
    const bool parentOff = node.parent != InspectorNoNode && table_.nodes[node.parent].conditionOff;
    return CanEdit() && !node.readOnly && !node.gateReadOnly && !node.rowOff && !node.pathStale &&
           !parentOff && node.condition != EditConditionResult::False;
}

bool InspectorSource::UseLayoutToggle(const InspectorNode& node, Optional<bool> enabled) noexcept {
    // 부르는 동안 다시 지어도 delegate가 남도록 쥔다.
    const SharedPtr<InspectorFieldToggle> toggle = node.layoutToggle;
    if (!toggle || (!enabled && !toggle->reset.IsBound())) {
        return false;
    }

    if (dragKey_ != 0 || !CanUseLayoutToggle(node)) {
        Log::Warning(LogInspector,
                     "The Inspector could not switch the check box of {Field} ({Error})",
                     node.persistId.View(),
                     ErrorCodeName(dragKey_ != 0 ? ErrorCode::Busy : ErrorCode::PermissionDenied));
        return true;
    }

    if (!enabled && node.layoutState == ui::CheckState::Unchecked) {
        return true;
    }

    {
        const CustomCall call(*this);
        if (enabled) {
            toggle->change.Execute(*enabled);
        } else {
            toggle->reset.Execute();
        }
    }

    // 배치가 값을 바꿨다. 원소 수나 모양이 바뀌었으면 표와 격자는 보기가 다음 다시 읽기에서 함께
    // 짓는다(StructureChanged). 여기서 표만 지으면 격자가 사라진 행을 계속 보인다.
    ReadValues();
    return true;
}

void InspectorSource::FormatValueText(InspectorNode& node, const FieldValue& value) noexcept {
    Result<void> written = Result<void>::Success();
    const ui::NumericUnitOptions units = FieldUnitOptions(node.field);
    const bool withUnits = units.underlying != ui::NumericUnit::Unspecified;
    if (IsNumericValueKind(value.kind) && (withUnits || !IsIntegerValueKind(value.kind))) {
        // 숫자 칸과 같은 글자다(형식·단위 — 세부 7).
        const ui::NumericFormatOptions format{.kind = NumericKindOf(value.kind)};
        written = ui::FormatNumberWithUnit(FieldNumber(value).ValueOr(0.0), format, units,
                                           node.valueText);
    } else if (value.kind == ValueKind::Bool || IsIntegerValueKind(value.kind) ||
               value.kind == ValueKind::Guid || value.kind == ValueKind::AssetId) {
        PathKeyValue scalar;
        scalar.kind = value.kind;
        scalar.boolean = value.boolean;
        scalar.signedInteger = value.signedInteger;
        scalar.unsignedInteger = value.unsignedInteger;
        scalar.guid = value.guid;
        StringBuilder<ValueTextInlineBytes> text(allocator_);
        written = AppendScalarText(ValueType{value.kind, {}}, nullptr, scalar, text);
        if (written) {
            written = node.valueText.TryAssign(text.View());
        }
    } else if (value.kind == ValueKind::Utf8String) {
        written = node.valueText.TryAssign(value.string.View());
    } else if (value.kind == ValueKind::Name) {
        written = NameText(node.key, value.name, node.valueText);
    } else if (value.kind == ValueKind::Enum) {
        // 열거자 표시 이름 원문이다(UE는 내부 이름 — 보이는 이름의 원문으로 찾게 한다. 콤보는
        // 번역을 보이지만 검색 값 글자는 원문이다, Docs/Design/Localization 6.2절 LZ5a3b2). Hidden
        // 열거자는 콤보에 없으므로 찾지 않는다.
        auto lease = AcquireEnum(node.key);
        if (!lease) {
            written = Result<void>::Failure(lease.Error());
        } else {
            const EnumSchema& schema = lease.Value().Enum();
            for (usize index = 0; index < schema.values.Size(); ++index) {
                const EnumeratorSchema& enumerator = schema.values[index];
                const bool hidden =
                    (enumerator.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0;
                if (!hidden && enumerator.value == value.signedInteger) {
                    written = EnumeratorDisplayNameSource(schema, index, node.valueText);
                    break;
                }
            }
        }
    }

    if (!written) {
        node.valueText.Clear();
        Log::Warning(LogInspector,
                     "The Inspector could not make the search text of {Field} ({Error}); search "
                     "does not match its value",
                     node.persistId.View(), ErrorCodeName(written.Error()));
    }
}

void InspectorSource::OnEditConditionChanged(uint64 key, bool enabled) noexcept {
    InspectorNode* node = table_.Find(key);
    if (node != nullptr && UseLayoutToggle(*node, enabled)) {
        return;
    }

    if (node == nullptr || node->toggle == nullptr) {
        Log::Warning(LogInspector, "The Inspector row has no edit condition toggle");
        return;
    }

    if (!CanEdit() || RefusesWrite(*node)) {
        Log::Warning(LogInspector,
                     "The Inspector could not toggle the edit condition of {Field} (read-only)",
                     node->persistId.View());
        return;
    }

    if (dragKey_ != 0) {
        Log::Warning(LogInspector,
                     "The Inspector could not toggle the edit condition of {Field} while dragging",
                     node->persistId.View());
        return;
    }

    // 식이 enabled가 되는 bool 값이다(세부 5 — 뒤집힌 식 "!B"도 맞다).
    const bool wanted = enabled == node->toggleWhenTrue;
    const PropertyPath owner = OwnerPathOf(*node);
    if (owner.steps.Size() + 1 > MaxPropertyPathSteps) {
        Log::Warning(LogInspector,
                     "The Inspector could not toggle the edit condition of {Field} (path too deep)",
                     node->persistId.View());
        return;
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < owner.steps.Size(); ++index) {
        steps[index] = owner.steps[index];
    }

    steps[owner.steps.Size()] = PathStep{.fieldId = node->toggle->id};
    const PropertyPath path{Span<const PathStep>(steps, owner.steps.Size() + 1), owner.keys};

    // 모든 대상이 이미 그 값이면 쓰지 않는다(빈 undo를 쌓지 않는다 — Set과 같다).
    bool same = true;
    FieldValue current(allocator_);
    for (const ObjectHandle target : TargetsOf(*node)) {
        auto read = PathRead(Registry(), Access(), target, path, current);
        if (!read || current.kind != ValueKind::Bool || current.boolean != wanted) {
            same = false;
            break;
        }
    }

    if (same) {
        return;
    }

    FieldValue value(allocator_);
    value.kind = ValueKind::Bool;
    value.boolean = wanted;
    String title(allocator_);
    auto titled = title.TryAssign(ToggleTitlePrefix);
    if (titled) {
        titled = title.TryAppend(node->displayName.View());
    }

    if (titled) {
        titled = title.TryAppend(ToggleTitleSuffix);
    }

    if (!titled) {
        Log::Warning(LogInspector,
                     "The Inspector could not toggle the edit condition of {Field} ({Error})",
                     node->persistId.View(), ErrorCodeName(titled.Error()));
        return;
    }

    const CommandResult result = commands_->SetProperty(Header(readRevision_, 0), TargetsOf(*node),
                                                        path, value, nullptr, title.View());
    AfterCommand(*node, result, "toggle the edit condition of");
}

Result<void> InspectorSource::ExpansionKey(const ui::PropertyGridItem& item, bool advanced,
                                           String& out) const noexcept {
    if (auto assigned = out.TryAssign(item.persistId); !assigned) {
        return assigned;
    }

    return advanced ? out.TryAppend(InspectorAdvancedExpansionSuffix) : Result<void>::Success();
}

void InspectorSource::OnExpansionChanged(const ui::PropertyGridItem& item, bool advanced,
                                         bool expanded) noexcept {
    // 배치가 정한 고급 펼침은 사용자의 선택이 아니다(ApplyShowAdvanced).
    if (applyingAdvanced_ || state_ == nullptr || item.persistId.IsEmpty()) {
        return;
    }

    String key(allocator_);
    auto remembered = ExpansionKey(item, advanced, key);
    if (remembered) {
        remembered = state_->SetExpansion(key.View(), expanded);
    }

    if (!remembered) {
        Log::Warning(LogInspector,
                     "The Inspector could not remember the expansion of {Row} ({Error})",
                     item.persistId, ErrorCodeName(remembered.Error()));
    }
}

bool InspectorSource::InitialExpansion(const ui::PropertyGridItem& item, bool advanced,
                                       bool defaultExpanded) const noexcept {
    // 사용자 정의 묶음은 처음 펼친다(initiallyCollapsed면 접는다 — 29장 ST6d4, 격자 기본은 묶음
    // 접힘). 펼침 기억이 있으면 그것이다.
    if (const InspectorLayoutBuilder::Custom* custom = CustomOf(item.key);
        custom != nullptr && custom->group && !advanced) {
        defaultExpanded = !custom->initiallyCollapsed;
    }

    const InspectorNode* node = table_.Find(item.key);
    // 배치가 정한 고급 펼침은 펼침 기억보다 먼저다(29장 ST6d7).
    if (advanced && node != nullptr && node->showAdvanced) {
        return node->showAdvanced.Value();
    }

    if (!advanced && node != nullptr && node->initiallyCollapsed) {
        defaultExpanded = false;
    }

    // 컴포넌트 묶음 행도 처음 펼친다(UE FDetailCategoryGroupNode::ShouldBeExpanded — 47.5.1절 5).
    if (!advanced && node != nullptr && node->instanceGroup) {
        defaultExpanded = true;
    }

    if (state_ == nullptr || item.persistId.IsEmpty()) {
        return defaultExpanded;
    }

    String key(allocator_);
    if (auto made = ExpansionKey(item, advanced, key); !made) {
        Log::Warning(LogInspector,
                     "The Inspector could not restore the expansion of {Row} ({Error})",
                     item.persistId, ErrorCodeName(made.Error()));
        return defaultExpanded;
    }

    return state_->Expansion(key.View()).ValueOr(defaultExpanded);
}

} // namespace rocks::editor
