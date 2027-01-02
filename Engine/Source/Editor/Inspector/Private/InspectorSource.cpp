#include "InspectorSource.h"

#include "Editors/DefaultValueEditors.h"
#include "Editors/ValueEditorSupport.h"
#include "InspectorBuilder.h"
#include "InspectorLog.h"
#include "InspectorSideEffectNotice.h"
#include "InspectorStructShapes.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/FieldValueSame.h>
#include <Object/PropertyBagLayout.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/SoftEntityId.generated.h>

namespace rocks::editor {

namespace {

// 값 쓰기 Transaction 제목 앞말이다(UE FPropertyValueImpl "Edit {0}" — 29장 STD110).
constexpr StringView InspectorEditTitlePrefix = "Edit ";
// 객체 구획 행 쓰기 범위 이름 앞이다(UE FComponentTransformDetails "Set Location").
constexpr StringView InspectorSetTitlePrefix = "Set ";
// 플랫폼별 값 머리 행의 값 칸 폭이다(UE FPerPlatformPropertyCustomization MinDesiredWidth 125 +
// 28).
constexpr ui::PropertyGridValueWidth InspectorPlatformHeaderWidth{153.0f, 153.0f};
// PropertyBag 요약 검색 글자의 내장 byte 수다("PropertyBag (n)").
constexpr usize InspectorBagSummaryInlineBytes = 32;
// 요약 문구의 서술 수 자리다.
constexpr StringView InspectorBagCountSlot = "{Count}";

// 요약 문구 원문의 {Count} 자리에 count를 넣어 text 끝에 붙인다(자리가 없는 문구는
// InvalidArgument — 문구는 코드의 Loc 원문이라 늘 자리가 있다).
Result<void> AppendInspectorBagSummary(StringBuilder<InspectorBagSummaryInlineBytes>& text,
                                       uint32 count) noexcept {
    const StringView pattern = Text(InspectorPropertyBagSummaryText).SourcePattern();
    const usize slot = pattern.Find(InspectorBagCountSlot);
    if (slot == StringView::NotFound) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto head = text.TryAppend(pattern.SliceBytes(0, slot)); !head) {
        return head;
    }

    if (auto number = text.TryAppendFormat("{}", count); !number) {
        return number;
    }

    const usize after = slot + InspectorBagCountSlot.ByteCount();
    return text.TryAppend(pattern.SliceBytes(after, pattern.ByteCount() - after));
}

// 행 값 칸 폭이다(UiToolkit 35.16·35.17절 — UE 값 위젯 종류의 GetDesiredWidth). 비면 격자 기본(배열
// 머리 170, 그 밖 125 — UE 사용자 정의 행 기본)이다. hasEditor는 그 값 형식의 공장이 있는지다(공장
// 없는 struct는 값 없는 머리 — UE SPropertyEditor struct 0·130).
Optional<ui::PropertyGridValueWidth> ValueWidthOf(const InspectorNode& node,
                                                  bool hasEditor) noexcept {
    // 플랫폼별 값(29장 ST6d8): 머리 행은 기본값 칸과 더하기 단추, 덮어쓰기 행은 행 기본이다.
    if (node.platformHeader) {
        return InspectorPlatformHeaderWidth;
    }

    if (node.platformOverride) {
        return {};
    }

    switch (node.kind) {
    case InspectorNodeKind::Key:
        return ui::PropertyGridTextValueWidth;
    case InspectorNodeKind::Instanced:
        return ui::PropertyGridInstancedStructValueWidth;
    case InspectorNodeKind::Optional:
        // 빈(또는 대상마다 다른) Optional은 UE SPropertyEditorOptional의 170이다(35.17절 3).
        if (node.shape.state != InspectorShapeState::Same || !node.shape.set) {
            return ui::PropertyGridContainerValueWidth;
        }

        break;
    case InspectorNodeKind::Value:
    case InspectorNodeKind::Struct:
        break;
    default:
        return {};
    }

    switch (node.value.kind) {
    case ValueKind::Bool:
        return ui::PropertyGridBoolValueWidth;
    case ValueKind::UInt8:
        return ui::PropertyGridByteValueWidth;
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return ui::PropertyGridNumericValueWidth;
    case ValueKind::Utf8String:
    case ValueKind::Name:
    case ValueKind::Text:
    case ValueKind::Digest256:
        return ui::PropertyGridTextValueWidth;
    case ValueKind::Guid:
        return ui::PropertyGridGuidValueWidth;
    case ValueKind::Enum:
        return ui::PropertyGridComboValueWidth;
    case ValueKind::ClassReference:
        return ui::PropertyGridClassValueWidth;
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
    case ValueKind::AssetId:
    case ValueKind::SoftObjectReference:
        return ui::PropertyGridAssetValueWidth;
    case ValueKind::InstancedStruct:
        return ui::PropertyGridInstancedStructValueWidth;
    case ValueKind::PropertyBag:
        return ui::PropertyGridTextValueWidth;
    case ValueKind::Struct:
        break;
    default:
        return {};
    }

    if (node.value.type == GeneratedType<Color>::Id() ||
        node.value.type == GeneratedType<LinearColor>::Id()) {
        return ui::PropertyGridColorValueWidth;
    }

    // 엔티티 참조는 객체 참조와 같은 칸이다(29장 ST6d16).
    if (node.value.type == GeneratedType<SoftEntityId>::Id()) {
        return ui::PropertyGridAssetValueWidth;
    }

    if (const uint32 components = InspectorVectorComponentCount(node.value.type); components > 0) {
        return ui::PropertyGridVectorValueWidth(components);
    }

    // 사용자 struct 공장은 격자 기본 폭이다(등록이 폭을 정했으면 Describe가 덮는다 — 35.16절).
    if (hasEditor) {
        return {};
    }

    // 배열·Map 원소인 struct는 UE SPropertyEditorArrayItem 130·500이다(35.17절 2 — Set 원소는 키
    // 편집기라 머리 폭).
    const bool setElement = node.field != nullptr && node.field->value.kind == ValueKind::Set;
    if (node.element != InspectorNoElement && !setElement) {
        return ui::PropertyGridArrayItemValueWidth;
    }

    return ui::PropertyGridStructHeaderValueWidth;
}

// 비어 있는 값 칸이다(struct 머리 — UE 구조체 머리 행은 값 칸이 비고 자식 행이 값이다).
Result<SharedPtr<ui::Element>> EmptyValue(Allocator& allocator) noexcept {
    auto empty = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!empty) {
        return Result<SharedPtr<ui::Element>>::Failure(empty.Error());
    }

    ui::Brush none;
    none.mode = ui::BrushMode::None;
    if (auto cleared = empty.Value()->SetBrush(none); !cleared) {
        return Result<SharedPtr<ui::Element>>::Failure(cleared.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(empty.Value());
}

// 원소 행의 컨테이너 종류다(머리 필드 종류 — 격자 원소 이름·메뉴 모양, UiToolkit 35.15).
ui::PropertyGridContainerKind GridContainerKind(const FieldSchema* field) noexcept {
    if (field == nullptr) {
        return ui::PropertyGridContainerKind::Array;
    }

    switch (field->value.kind) {
    case ValueKind::Set:
        return ui::PropertyGridContainerKind::Set;
    case ValueKind::Map:
        return ui::PropertyGridContainerKind::Map;
    default:
        return ui::PropertyGridContainerKind::Array;
    }
}

// 후보 콤보 칸이다. options는 배치의 후보고(29장 ST6d15), null이면 필드의 후보 함수다.
Result<InspectorValueCell>
MakeNodeOptions(const InspectorValueArgs& args,
                const SharedPtr<InspectorFieldOptions>& options) noexcept {
    const bool isOffered = options && options->empty == InspectorEmptyOption::Offered;
    if (!options || (!isOffered && !options->label.IsBound())) {
        return MakeOptionsValue(args);
    }

    // label은 배치의 기록과 함께 산다. 없으면 값 그대로다.
    return MakeLabeledOptionsCell(args,
                                  {.item = InspectorOptionLabeler::CreateLambda(
                                       [options](StringView value, String& out) noexcept {
                                           return options->label.IsBound()
                                                      ? options->label.Execute(value, out)
                                                      : out.TryAssign(value);
                                       })},
                                  options->empty);
}

} // namespace

InspectorSource::InspectorSource(Allocator& allocator) noexcept
    : allocator_(allocator), sectionLinks_(allocator), rotationStarts_(allocator),
      ratioStarts_(allocator), warnedLayout_(allocator), customShown_(allocator),
      customOff_(allocator), warnedKinds_(allocator), targets_(allocator), groups_(allocator),
      table_(allocator), warnedReads_(allocator), cells_(allocator), companions_(allocator),
      showChecks_(allocator), showSteps_(allocator), showKeys_(allocator),
      platformList_(allocator) {
}

InspectorSource::~InspectorSource() {
    AbandonDrag();
    DropCompanions();
    // 남은 다시 짓기 요청이 사라진 보기를 부르지 않게 한다(요청은 신호를 약하게 가리킨다).
    if (refreshSignal_) {
        refreshSignal_->request.Unbind();
    }
}

ObjectRegistry& InspectorSource::Registry() const noexcept {
    return document_->History().Registry();
}

const ObjectAccessContext& InspectorSource::Access() const noexcept {
    return document_->History().Access();
}

void InspectorSource::ForgetDocument() noexcept {
    if (dragKey_ != 0) {
        Log::Warning(LogInspector, "The Inspector dropped a drag because its document was closed");
    }

    // 끌기를 먼저 지워 ClearTargets가 사라진 문서로 명령을 보내지 않게 한다.
    ClearDrag();
    ClearTargets();
}

void InspectorSource::ClearTargets() noexcept {
    ClearTable();
    DropCompanions();
}

void InspectorSource::ClearTable() noexcept {
    AbandonDrag();
    table_.Clear();
    targets_.Clear();
    base_.Reset();
    // 표 마디가 묶음 스키마를 가리키므로 표 다음에 비운다.
    groups_.Clear();
    document_ = nullptr;
    commands_ = nullptr;
    targetDefaults_ = nullptr;
    readRevision_ = 0;
    warnedReads_.Clear();
    warnedDefaults_ = ErrorCode::None;
    cells_.Clear();
    showChecks_.Clear();
    showSteps_.Clear();
    showKeys_.Clear();
    platformList_.Clear();
    platformListState_ = PlatformList::Unknown;
    refreshRequested_ = false;
    ReleaseCustoms();
}

bool InspectorSource::HasMissingTargets() const noexcept {
    if (document_ == nullptr) {
        return false;
    }

    for (const ObjectHandle object : targets_) {
        if (!document_->Contains(object)) {
            return true;
        }
    }

    // 구획 객체가 지워졌어도 다시 짓는다(DropMissingTargets → SetTargets가 배치를 다시 부른다).
    for (const TargetGroup& group : groups_) {
        for (const ObjectHandle object : group.objects) {
            if (!document_->Contains(object)) {
                return true;
            }
        }
    }

    return false;
}

Span<const ObjectHandle> InspectorSource::TargetsOf(uint32 group) const noexcept {
    return group == 0 || group > groups_.Size() ? targets_.View()
                                                : groups_[group - 1].objects.View();
}

TypeId InspectorSource::GroupType(uint32 group) const noexcept {
    return group == 0 || group > groups_.Size() ? BaseType() : groups_[group - 1].type.Id();
}

Result<void> InspectorSource::DropMissingTargets() noexcept {
    if (document_ == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> kept(allocator_);
    for (const ObjectHandle object : targets_) {
        if (!document_->Contains(object)) {
            continue;
        }

        if (auto pushed = kept.TryPushBack(object); !pushed) {
            return pushed;
        }
    }

    const InspectorTargets targets{.document = document_,
                                   .commands = commands_,
                                   .objects = kept.View(),
                                   .defaults = targetDefaults_};
    return SetTargets(targets);
}

Result<void> InspectorSource::SetTargets(const InspectorTargets& targets) noexcept {
    const bool same = ShowsSameTargets(targets);
    ClearTable();
    if (!same) {
        DropCompanions();
    }

    if (auto accepted = AcceptTargets(targets); !accepted) {
        ClearTargets();
        return accepted;
    }

    if (base_.IsValid()) {
        TypeRegistry& types = Registry().Types();
        InspectorBuilder builder(allocator_, types, table_,
                                 InspectorQueries{.count = &CountElements,
                                                  .shape = &QueryShape,
                                                  .shown = &QueryShown,
                                                  .array = &QueryArray,
                                                  .platforms = &QueryPlatforms,
                                                  .user = this});
        // 클래스 배치(29장 ST6d 세부 2)를 짓기 전에 부른다. 배치 기록은 짓기 동안만 산다. 객체
        // 구획은 묶음으로 확인한다(세부 3).
        InspectorLayoutBuilder layout(allocator_, base_, targets_.View(), Registry(), Access());
        PrepareLayout(layout);
        // 객체 필드 묶음의 배치는 묶음 번호 순서다(47장 CT2). layouts는 보기 대상 배치가 0이다.
        Array<UniquePtr<ObjectLayout>> objectLayouts(allocator_);
        Array<InspectorLayoutBuilder*> layouts(allocator_);
        Array<InspectorBuildObject> objects(allocator_);
        Array<InspectorBuildSection> sections(allocator_);
        Array<InspectorBuildSectionRow> sectionRows(allocator_);
        Array<InspectorBuildCustom> customs(allocator_);
        if (layouts_ != nullptr || !instanceLayouts_.IsEmpty() || ShowsButtons(base_)) {
            // 등록부가 없으면 빈 등록부로 버튼 줄과 인스턴스 배치만 둔다.
            InspectorClassLayouts none(allocator_);
            const InspectorClassLayouts& registry = layouts_ != nullptr ? *layouts_ : none;
            auto applied = AddButtonRows(layout, base_, 0);
            if (applied) {
                applied = registry.Apply(layout, types, instanceLayouts_);
            }

            if (applied) {
                applied = ResolveObjectFields(layout, registry, objectLayouts);
            }

            if (applied) {
                applied = layouts.TryPushBack(&layout);
            }

            for (usize index = 0; applied && index < objectLayouts.Size(); ++index) {
                ObjectLayout& object = *objectLayouts[index];
                applied = layouts.TryPushBack(&object.layout);
                if (applied) {
                    applied = objects.TryPushBack(InspectorBuildObject{.group = object.group,
                                                                       .field = object.field,
                                                                       .type = &object.type,
                                                                       .layout = &object.layout});
                }
            }

            if (applied) {
                applied = ResolveSections(layouts.View(), sections, sectionRows);
            }

            if (applied) {
                applied = TakeCustoms(layouts.View(), customs);
            }

            if (!applied) {
                Log::Warning(LogInspector,
                             "The Inspector could not apply the layouts of {Type} ({Error})",
                             base_.Name(), ErrorCodeName(applied.Error()));
                ClearTargets();
                return applied;
            }

            builder.SetLayout(&layout);
            builder.SetObjects(objects.View());
            builder.SetSections(sections.View());
            builder.SetCustoms(customs.View());
            builder.SetWarned(&warnedLayout_);
        }

        if (auto built = builder.Build(base_); !built) {
            Log::Warning(LogInspector, "The Inspector could not build the rows of {Type} ({Error})",
                         base_.Name(), ErrorCodeName(built.Error()));
            ClearTargets();
            return built;
        }

        if (builder.Truncated()) {
            Log::Warning(LogInspector, "The Inspector shows only the first {Count} rows of {Type}",
                         InspectorMaxNodes, base_.Name());
        }

        MarkResettable();
    }

    // 다시 지었다 — 받은 다시 짓기 요청은 끝났다(29장 ST6d4). 배치가 정한 고급 펼침은 격자가 새
    // 표를 읽은 뒤 놓는다(ST6d7).
    refreshRequested_ = false;
    advancedPending_ = true;
    ReadValues();
    DropLostCompanions();
    RefreshCompanions();
    return Result<void>::Success();
}

Result<void> InspectorSource::AcceptTargets(const InspectorTargets& targets) noexcept {
    if (targets.document == nullptr) {
        return Result<void>::Success();
    }

    document_ = targets.document;
    commands_ = targets.commands;
    targetDefaults_ = targets.defaults;
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    HashSet<ObjectHandle> seen(allocator_);
    bool limited = false;
    bool commonBase = true;
    for (const ObjectHandle object : targets.objects) {
        auto added = seen.Add(object);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        if (targets_.Size() >= InspectorMaxTargets) {
            limited = true;
            break;
        }

        if (!document_->Contains(object)) {
            Log::Warning(LogInspector,
                         "The Inspector skipped an object its document does not hold");
            continue;
        }

        auto type = registry.AcquireType(access, object);
        if (!type) {
            Log::Warning(LogInspector,
                         "The Inspector skipped an object whose type could not be read ({Error})",
                         ErrorCodeName(type.Error()));
            continue;
        }

        if (auto pushed = targets_.TryPushBack(object); !pushed) {
            return pushed;
        }

        // 기준 타입은 가장 깊은 공통 조상이다(UE SetBestBaseClass).
        if (!base_.IsValid()) {
            if (commonBase) {
                base_ = Move(type.Value());
            }

            continue;
        }

        auto widened = WidenBase(base_, type.Value());
        if (!widened) {
            return Result<void>::Failure(widened.Error());
        }

        commonBase = widened.Value();
    }

    if (limited) {
        Log::Warning(LogInspector, "The Inspector shows only the first {Count} selected objects",
                     InspectorMaxTargets);
    }

    return Result<void>::Success();
}

Result<bool> InspectorSource::WidenBase(TypeLease& base, const TypeLease& type) const noexcept {
    // type이 base의 파생이 아니면 base를 부모로 올린다(UE SetBestBaseClass).
    while (!type.IsA(base.Id())) {
        const TypeId parent = base.Schema().baseType;
        if (parent == TypeId{}) {
            // 리플렉션 공통 조상이 없다(Object 직접 파생끼리) — 보일 필드가 없다.
            base.Reset();
            return Result<bool>::Success(false);
        }

        auto lease = Registry().Types().Acquire(parent);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        base = Move(lease.Value());
    }

    return Result<bool>::Success(true);
}

void InspectorSource::ReadValues() noexcept {
    readRevision_ = document_ != nullptr ? document_->Revision() : 0;
    // 머리·모양 먼저: 원소 수나 Optional 모양이 지을 때와 다르면 표를 다시 지어야 한다(원소 행
    // 읽기 실패는 알리지 않는다 — 다시 짓기가 고친다, 29장 ST6b3b 세부 3·ST6b3c 세부 3).
    structureChanged_ = false;
    ReadFlatShapes();
    ReadCustoms();
    ReadPathRows();
    for (InspectorNode& node : table_.nodes) {
        // 다시 짓기를 기다리는 필드 경로 행은 읽지 않는다(번호가 없거나 다른 원소다).
        if (node.pathStale) {
            continue;
        }

        if (node.kind == InspectorNodeKind::Container) {
            ReadContainer(node);
        } else if (node.kind == InspectorNodeKind::Optional ||
                   node.kind == InspectorNodeKind::Instanced) {
            ReadShapeNode(node);
        }
    }

    ReadPlatformHeaders();

    // 편집 조건과 ShowIf다(29장 ST6c1 세부 4 — ShowIf가 바뀌면 구조 바뀜). 배치의 체크 상자를 먼저
    // 읽는다(꺼짐이 자식으로 이어진다).
    ReadLayoutToggles();
    ReadConditions();

    FieldValue value(allocator_);
    // 실패는 오류 하나로 묶어 알린다(첫 행과 행 수 — 대상 하나가 사라지면 모든 행이 실패한다).
    const InspectorNode* firstFailed = nullptr;
    ErrorCode firstError = ErrorCode::None;
    uint32 failed = 0;
    for (InspectorNode& node : table_.nodes) {
        if (!IsValueNode(node)) {
            continue;
        }

        if (node.pathStale) {
            node.valueText.Clear();
            node.undetermined = false;
            node.unreadable = true;
            continue;
        }

        // 일부 대상에만 있는 플랫폼 덮어쓰기는 값을 읽지 않는다("Multiple Values" — 29장 ST6d8).
        if (node.platformPartial) {
            node.valueText.Clear();
            node.undetermined = true;
            node.unreadable = false;
            continue;
        }

        const bool bag = node.value.kind == ValueKind::PropertyBag;
        if (bag) {
            node.valueText.Clear();
        }

        auto read = bag ? ReadBagNode(node) : ReadNode(node, value);
        node.unreadable = !read || node.platformUnreadable;
        node.undetermined = read && read.Value() == InspectorValueState::Multiple;
        if (!bag) {
            node.valueText.Clear();
            if (read && !node.undetermined) {
                FormatValueText(node, value);
            }
        }

        if (!read) {
            ++failed;
            if (firstFailed == nullptr) {
                firstFailed = &node;
                firstError = read.Error();
            }
        }
    }

    if (firstFailed != nullptr && !structureChanged_) {
        WarnReadFailure(*firstFailed, firstError, failed);
    }

    // 행 hook 상태(31장 세부 14 c1), 타입의 편집 거부(29장 ST6d14), 기본값 다름이다(29장 ST6c2
    // 세부 4).
    ReadEditGate();
    ReadTypeLocks();
    ReadDefaults();
}

Result<InspectorValueState> InspectorSource::ReadNode(const InspectorNode& node,
                                                      FieldValue& out) const noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const PropertyPath path = table_.PathOf(node);
    FieldValue first(out.GetAllocator());
    FieldValue current(out.GetAllocator());
    InspectorValueState state = InspectorValueState::Single;
    const Span<const ObjectHandle> targets = TargetsOf(node);
    for (usize index = 0; index < targets.Size(); ++index) {
        FieldValue& into = index == 0 ? first : current;
        if (auto read = PathRead(registry, access, targets[index], path, into); !read) {
            return Result<InspectorValueState>::Failure(read.Error());
        }

        if (index != 0 && state == InspectorValueState::Single && !SameFieldValue(first, current)) {
            state = InspectorValueState::Multiple;
        }
    }

    out = Move(first);
    return Result<InspectorValueState>::Success(state);
}

Result<InspectorValueState> InspectorSource::ReadBagNode(InspectorNode& node) noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const PropertyPath path = table_.PathOf(node);
    InspectorValueState state = InspectorValueState::Single;
    TypeId firstLayout{};
    uint32 firstCount = 0;
    const Span<const ObjectHandle> targets = TargetsOf(node);
    for (usize index = 0; index < targets.Size(); ++index) {
        // 묶음 끝의 lease는 배치 struct다(빈 묶음은 빈 lease — 서술 0개).
        auto lease = PathReadInstancedType(registry, access, targets[index], path);
        if (!lease) {
            return Result<InspectorValueState>::Failure(lease.Error());
        }

        const PropertyBagLayout* layout = PropertyBagLayoutOf(lease.Value());
        const TypeId type = layout != nullptr ? layout->Type() : TypeId{};
        const auto count = static_cast<uint32>(layout != nullptr ? layout->PropertyCount() : 0);
        if (index == 0) {
            firstLayout = type;
            firstCount = count;
        } else if (type != firstLayout) {
            state = InspectorValueState::Multiple;
        }
    }

    node.bagCount = firstCount;
    if (state == InspectorValueState::Single) {
        // 검색 글자는 값 칸 문구의 원문이다(열거자처럼 — 창 언어와 무관하게 같은 글자로 찾는다).
        StringBuilder<InspectorBagSummaryInlineBytes> text(allocator_);
        Result<void> written = AppendInspectorBagSummary(text, firstCount);
        if (written) {
            written = node.valueText.TryAssign(text.View());
        }

        if (!written) {
            node.valueText.Clear();
            Log::Warning(LogInspector,
                         "The Inspector could not make the search text of {Field} ({Error}); "
                         "search does not match its value",
                         node.persistId.View(), ErrorCodeName(written.Error()));
        }
    }

    return Result<InspectorValueState>::Success(state);
}

Result<uint32> InspectorSource::PropertyBagCountOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    if (!IsValueNode(*node) || node->value.kind != ValueKind::PropertyBag) {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    // 읽지 못한 행의 수는 이전 읽기의 값이라 내주지 않는다(값 칸은 빈 글자).
    if (node->unreadable) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    return Result<uint32>::Success(node->bagCount);
}

void InspectorSource::WarnReadFailure(const InspectorNode& node, ErrorCode error,
                                      uint32 rows) noexcept {
    // 같은 대상 목록에서 같은 첫 행·오류는 한 번만 알린다(다시 읽을 때마다 되풀이하지 않는다).
    const uint64 mark = HashCombine(node.key, static_cast<uint64>(error));
    auto added = warnedReads_.Add(mark);
    if (added && added.Value() == InsertOutcome::AlreadyPresent) {
        return;
    }

    Log::Warning(LogInspector,
                 "The Inspector could not read {Count} rows of the selection, first {Field} "
                 "({Error}); the rows are read-only",
                 rows, node.persistId.View(), ErrorCodeName(error));
}

bool InspectorSource::CanEdit() const noexcept {
    return commands_ != nullptr && (document_ == nullptr || !document_->IsReadOnly());
}

bool InspectorSource::HasBaseType() const noexcept {
    return base_.IsValid();
}

TypeId InspectorSource::BaseType() const noexcept {
    return base_.IsValid() ? base_.Id() : TypeId{};
}

uint64 InspectorSource::FindKey(StringView persistId) const noexcept {
    for (const InspectorNode& node : table_.nodes) {
        if (node.persistId.View() == persistId) {
            return node.key;
        }
    }

    return 0;
}

uint64 InspectorSource::FindTopFieldRow(StringView field) const noexcept {
    if (field.IsEmpty() || editors_ == nullptr) {
        return 0;
    }

    for (const InspectorNode& node : table_.nodes) {
        // 기준 타입의 직접 필드 행이다(멤버·원소·구획·필드 경로·플랫폼 덮어쓰기 행이 아니다).
        if (node.field == nullptr || node.group != 0 || node.element != InspectorNoElement ||
            (node.pathCustom != InspectorNoCustom && !node.editedInPlace) ||
            node.platformOverride || table_.FieldPathOf(node).steps.Size() != 1) {
            continue;
        }

        const Span<const char> name =
            node.field->toolName.Size() != 0 ? node.field->toolName : node.field->name;
        if (StringView(name.Data(), name.Size()) != field) {
            continue;
        }

        const bool valueRow = node.kind == InspectorNodeKind::Value ||
                              node.kind == InspectorNodeKind::Struct ||
                              node.kind == InspectorNodeKind::Optional;
        return valueRow && FactoryOf(node) != nullptr ? node.key : 0;
    }

    return 0;
}

InspectorValueFactory InspectorSource::FieldFactoryOf(const InspectorNode& node) const noexcept {
    if (editors_ == nullptr || node.field == nullptr || node.element != InspectorNoElement ||
        node.platformOverride) {
        return nullptr;
    }

    const bool fieldRow = node.kind == InspectorNodeKind::Value ||
                          node.kind == InspectorNodeKind::Struct ||
                          node.kind == InspectorNodeKind::Optional;
    return fieldRow ? editors_->FindField(node.field->id) : nullptr;
}

InspectorValueFactory InspectorSource::FactoryOf(const InspectorNode& node) const noexcept {
    if (editors_ == nullptr) {
        return nullptr;
    }

    const InspectorValueFactory field = FieldFactoryOf(node);
    return field != nullptr ? field : editors_->Find(node.value);
}

InspectorValueFactory InspectorSource::TypeFactory(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr && editors_ != nullptr ? editors_->Find(node->value) : nullptr;
}

const FieldSchema* InspectorSource::FieldOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr ? node->field : nullptr;
}

Result<void> InspectorSource::PathMetasOf(uint64 key,
                                          Array<const FieldEditorMeta*>& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || TargetsOf(*node).IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(Registry(), Access(), TargetsOf(*node)[0],
                                          table_.PathOf(*node), chain);
        !resolved) {
        return resolved;
    }

    for (usize index = 0; index < chain.count; ++index) {
        if (const FieldEditorMeta* meta = chain.fields[index]->editor) {
            if (auto pushed = out.TryPushBack(meta); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<InspectorValueState> InspectorSource::ReadField(uint64 key, FieldValue& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotFound);
    }

    if (!IsValueNode(*node)) {
        return Result<InspectorValueState>::Failure(ErrorCode::Unsupported);
    }

    // 다시 짓기를 기다리는 필드 경로 행이다(번호가 없거나 다른 원소다 — 29장 ST6d7).
    if (node->pathStale) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotReady);
    }

    // 일부 대상에만 있는 플랫폼 덮어쓰기는 값이 없다(29장 ST6d8).
    if (node->platformPartial) {
        return Result<InspectorValueState>::Success(InspectorValueState::Multiple);
    }

    return ReadNode(*node, out);
}

void InspectorSource::ReadOne(InspectorNode& node) noexcept {
    // 묶음 행은 값 읽기가 아니라 배치 읽기다(ReadValues와 같은 갈래 — 28.6절 B9n4b).
    const bool bag = node.value.kind == ValueKind::PropertyBag;
    FieldValue value(allocator_);
    node.valueText.Clear();
    auto read = bag ? ReadBagNode(node) : ReadNode(node, value);
    node.unreadable = !read || node.platformUnreadable;
    node.undetermined = read && read.Value() == InspectorValueState::Multiple;
    if (!bag && read && !node.undetermined) {
        FormatValueText(node, value);
    }

    if (!read) {
        WarnReadFailure(node, read.Error(), 1);
    }
}

bool InspectorSource::CanWrite(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr && IsValueNode(*node) && CanEdit() && !RefusesWrite(*node) &&
           !node->unreadable;
}

Result<InspectorNode*> InspectorSource::WritableNode(uint64 key) noexcept {
    InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<InspectorNode*>::Failure(ErrorCode::NotFound);
    }

    if (!IsValueNode(*node)) {
        return Result<InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    if (!CanEdit() || RefusesWrite(*node) || node->unreadable) {
        return Result<InspectorNode*>::Failure(ErrorCode::PermissionDenied);
    }

    return Result<InspectorNode*>::Success(node);
}

CommandHeader InspectorSource::Header(uint64 expectedRevision, uint64 transactionId) noexcept {
    return CommandHeader{.requestId = ++requestId_,
                         .document = document_->Id(),
                         .expectedRevision = expectedRevision,
                         .transactionId = transactionId,
                         .origin = CommandOrigin::User};
}

Result<void> InspectorSource::EditTitle(const InspectorNode& node, String& out) const noexcept {
    // 플랫폼 덮어쓰기 행은 머리 행 이름이다(행 이름은 플랫폼뿐이다 — 29장 ST6d8).
    if (node.platformOverride) {
        return EditTitle(table_.nodes[node.parent], out);
    }

    // 구획 행(과 그 성분 행)은 "Set {이름}"이다(UE "Set Location" — 29장 ST6d 세부 3).
    auto section = SectionTitle(node, InspectorSetTitlePrefix, out);
    if (!section) {
        return Result<void>::Failure(section.Error());
    }

    if (section.Value()) {
        return Result<void>::Success();
    }

    if (auto assigned = out.TryAssign(InspectorEditTitlePrefix); !assigned) {
        return assigned;
    }

    // 원소 행은 컨테이너 이름이다("Edit Numbers" — 원소 이름은 번호뿐이다).
    const InspectorNode* container = ContainerOf(node);
    return out.TryAppend(container != nullptr ? container->displayName.View()
                                              : node.displayName.View());
}

void InspectorSource::AfterCommand(const InspectorNode& node, const CommandResult& result,
                                   StringView action) noexcept {
    AfterCommand(node.persistId.View(), result, action);
}

void InspectorSource::AfterCommand(StringView field, const CommandResult& result,
                                   StringView action) noexcept {
    switch (result.status) {
    case CommandStatus::Success:
        break;
    case CommandStatus::Conflict:
        // 다른 쪽이 먼저 바꿨다 — 지금 값을 다시 읽어 보인다(29.4절 5).
        Log::Warning(LogInspector,
                     "The value of {Field} changed while editing; the Inspector shows the current "
                     "value",
                     field);
        break;
    case CommandStatus::Rejected:
        Log::Warning(LogInspector, "The Inspector could not {Action} {Field} ({Issue}, {Error})",
                     action, field, CommandIssueName(result.issue), ErrorCodeName(result.error));
        break;
    case CommandStatus::Failed:
        Log::Warning(LogInspector, "The Inspector failed to {Action} {Field} ({Error})", action,
                     field, ErrorCodeName(result.error));
        break;
    }

    // 성공(훅이 다른 필드를 바꿨을 수 있다)·충돌·실패(일부만 쓰였을 수 있다) 모두 다시 읽는다.
    if (result.status != CommandStatus::Rejected) {
        ReadValues();
    }
}

Result<CommandResult> InspectorSource::WriteField(uint64 key, const FieldValue& value) noexcept {
    auto node = WritableNode(key);
    if (!node) {
        return Result<CommandResult>::Failure(node.Error());
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 배율 잠금이면 다른 멤버를 대상마다 비율로 맞춘다(29장 ST6d2c2).
    if (KeepsRatio(*node.Value())) {
        return WriteRatio(*node.Value(), value);
    }

    // 모든 대상이 이미 그 값이면 명령을 부르지 않는다(UE도 값이 바뀔 때만 Transaction을 연다 —
    // 초점을 잃을 때마다 빈 undo가 쌓이지 않는다).
    if (!node.Value()->undetermined) {
        FieldValue current(allocator_);
        auto read = ReadNode(*node.Value(), current);
        if (read && read.Value() == InspectorValueState::Single && SameFieldValue(current, value)) {
            return Result<CommandResult>::Success(
                CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
        }
    }

    String title(allocator_);
    if (auto titled = EditTitle(*node.Value(), title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult result =
        commands_->SetProperty(Header(readRevision_, 0), TargetsOf(*node.Value()),
                               table_.PathOf(*node.Value()), value, nullptr, title.View());
    AfterCommand(*node.Value(), result, "edit");
    if (document_ != nullptr) {
        NotifySideEffects(allocator_, notifications_, *document_, result);
    }

    return Result<CommandResult>::Success(result);
}

Result<void> InspectorSource::ReadEachField(uint64 key, Array<FieldValue>& out) const noexcept {
    out.Clear();
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!IsValueNode(*node)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (node->pathStale) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const ObjectHandle> targets = TargetsOf(*node);
    if (auto reserved = out.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    const PropertyPath path = table_.PathOf(*node);
    for (const ObjectHandle target : targets) {
        FieldValue value(out.GetAllocator());
        if (auto read = PathRead(Registry(), Access(), target, path, value); !read) {
            out.Clear();
            return read;
        }

        if (auto pushed = out.TryPushBack(Move(value)); !pushed) {
            out.Clear();
            return Result<void>::Failure(pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<InspectorValueState> InspectorSource::ReadTarget(uint64 key, StringView path,
                                                        FieldValue& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    const Span<const ObjectHandle> targets =
        node != nullptr ? TargetsOf(*node) : Span<const ObjectHandle>{};
    if (targets.IsEmpty()) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotFound);
    }

    FieldValue first(out.GetAllocator());
    FieldValue current(out.GetAllocator());
    InspectorValueState state = InspectorValueState::Single;
    for (usize index = 0; index < targets.Size(); ++index) {
        // 대상의 클래스가 다를 수 있어 하나씩 푼다.
        FieldValue& into = index == 0 ? first : current;
        PropertyPathBuffer parsed;
        Result<void> read = ParsePropertyPath(Registry(), Access(), targets[index], path, parsed);
        if (read) {
            read = PathRead(Registry(), Access(), targets[index], parsed.View(), into);
        }

        if (!read) {
            return Result<InspectorValueState>::Failure(read.Error());
        }

        if (index != 0 && !SameFieldValue(first, current)) {
            state = InspectorValueState::Multiple;
        }
    }

    out = Move(first);
    return Result<InspectorValueState>::Success(state);
}

PropertyPath InspectorSource::PathOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr && node->pathCount > 0 ? table_.FieldPathOf(*node) : PropertyPath{};
}

Span<const ObjectHandle> InspectorSource::TargetsOfRow(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr ? TargetsOf(*node) : Span<const ObjectHandle>{};
}

bool InspectorSource::HasTargetOfType(uint64 key, TypeId type) const noexcept {
    for (const ObjectHandle target : TargetsOfRow(key)) {
        auto lease = Registry().AcquireType(Access(), target);
        if (lease && lease.Value().IsA(type)) {
            return true;
        }
    }

    return false;
}

Result<CommandResult>
InspectorSource::EditTargets(uint64 key, Span<const Guid> fields,
                             const Delegate<Result<bool>(ObjectHandle, uint32)>& apply,
                             StringView title) noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    if (!CanEdit()) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 명령의 통지가 표를 다시 지으면 node가 사라지므로 뒤에 쓸 글은 먼저 복사한다.
    String rowTitle(allocator_);
    String row(allocator_);
    Result<void> named = row.TryAssign(node->persistId.View());
    if (named) {
        named = title.IsEmpty() ? EditTitle(*node, rowTitle) : rowTitle.TryAssign(title);
    }

    if (!named) {
        return Result<CommandResult>::Failure(named.Error());
    }

    const CommandResult result = commands_->EditFields(Header(readRevision_, 0), TargetsOf(*node),
                                                       fields, apply, rowTitle.View());
    AfterCommand(row.View(), result, "edit");
    return Result<CommandResult>::Success(result);
}

Result<CommandResult> InspectorSource::WriteText(uint64 key,
                                                 Span<const TextEditRequest> requests) noexcept {
    auto node = WritableNode(key);
    if (!node) {
        return Result<CommandResult>::Failure(node.Error());
    }

    if (node.Value()->value.kind != ValueKind::Text) {
        return Result<CommandResult>::Failure(ErrorCode::Unsupported);
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    String title(allocator_);
    if (auto titled = EditTitle(*node.Value(), title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult result =
        commands_->SetText(Header(readRevision_, 0), TargetsOf(*node.Value()),
                           table_.PathOf(*node.Value()), requests, title.View());
    AfterCommand(*node.Value(), result, "edit");
    return Result<CommandResult>::Success(result);
}

Result<CommandResult> InspectorSource::BeginDrag(uint64 key) noexcept {
    auto node = WritableNode(key);
    if (!node) {
        return Result<CommandResult>::Failure(node.Error());
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    if (KeepsRatio(*node.Value())) {
        return BeginRatioDrag(key, *node.Value());
    }

    String title(allocator_);
    if (auto titled = EditTitle(*node.Value(), title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult result =
        commands_->BeginInteractive(Header(readRevision_, 0), TargetsOf(*node.Value()),
                                    table_.PathOf(*node.Value()), title.View());
    if (result.IsSuccess()) {
        dragKey_ = key;
        dragTransaction_ = result.transactionId;
    } else {
        AfterCommand(*node.Value(), result, "start dragging");
    }

    return Result<CommandResult>::Success(result);
}

Result<CommandResult> InspectorSource::StepDrag(uint64 key, const FieldValue& value,
                                                bool commit) noexcept {
    if (key == 0 || dragKey_ != key || dragKind_ == DragKind::Rotation ||
        dragKind_ == DragKind::Member) {
        return Result<CommandResult>::Failure(ErrorCode::WrongContext);
    }

    if (dragKind_ == DragKind::Ratio) {
        return StepRatioDrag(key, value, commit);
    }

    // 끌기는 시작 때 검증을 마쳤다 — 행이 사라졌어도(다시 짓기) 명령 끌기는 끝내야 한다.
    InspectorNode* node = table_.Find(key);
    const CommandHeader header = Header(AnyRevision, dragTransaction_);
    const CommandResult result = commit ? commands_->CommitInteractive(header, value)
                                        : commands_->UpdateInteractive(header, value);
    // Commit이 끝났으면 끌기를 지운다. Rejected·Failed면 명령 끌기가 남을 수 있으므로 되돌려 지운다
    // (남기면 원본과 같은 Registry의 다른 명령이 끌기 중 Busy에 갇힌다).
    if (commit && result.IsSuccess()) {
        dragKey_ = 0;
        dragTransaction_ = 0;
    }

    if (commit && !result.IsSuccess()) {
        if (node != nullptr) {
            AfterCommand(*node, result, "finish dragging");
        }

        DropFailedDrag();
        return Result<CommandResult>::Success(result);
    }

    if (node == nullptr) {
        return Result<CommandResult>::Success(result);
    }

    if (!result.IsSuccess()) {
        AfterCommand(*node, result, "drag");
    } else if (commit) {
        ReadValues();
    } else {
        ReadOne(*node);
    }

    return Result<CommandResult>::Success(result);
}

Result<CommandResult> InspectorSource::CancelDrag(uint64 key) noexcept {
    if (key == 0 || dragKey_ != key) {
        return Result<CommandResult>::Failure(ErrorCode::WrongContext);
    }

    // 회전·비율·멤버 끌기는 연 Transaction을 취소한다(29장 ST6d2b·ST6d2c2·ST6d23 — 시작 값으로
    // 돌아간다).
    const bool transaction = TransactionDrag();
    const CommandHeader header = Header(AnyRevision, dragTransaction_);
    const CommandResult result =
        transaction ? commands_->CancelTransaction(header) : commands_->CancelInteractive(header);
    if (result.IsSuccess()) {
        ClearDrag();
        ReadValues();
    } else if (transaction) {
        // 취소할 수 없는 범위(다른 쪽 Transaction 안에 중첩)는 닫는다 — 쓴 멤버는 그 Transaction에
        // 남는다(CancelMembers와 같다).
        Log::Warning(LogInspector,
                     "The Inspector could not cancel the member drag ({Status}, {Issue}, "
                     "{Error}); the written members stay in the open transaction",
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
        const CommandResult ended =
            commands_->EndTransaction(Header(AnyRevision, dragTransaction_));
        if (!ended.IsSuccess()) {
            Log::Warning(LogInspector,
                         "The Inspector could not close the member drag ({Status}, {Issue}, "
                         "{Error})",
                         CommandStatusName(ended.status), CommandIssueName(ended.issue),
                         ErrorCodeName(ended.error));
        }

        ClearDrag();
        ReadValues();
    } else {
        if (InspectorNode* node = table_.Find(key); node != nullptr) {
            AfterCommand(*node, result, "cancel dragging");
        }

        // CancelInteractive는 실패해도 끌기를 지운다(시작 값 되돌리기 실패도 끝낸다). Busy(끌기
        // 단계 안 재진입)만 끌기가 남는다.
        if (result.issue != CommandIssue::Busy) {
            ClearDrag();
            ReadValues();
        }
    }

    return Result<CommandResult>::Success(result);
}

uint64 InspectorSource::MemberKey(uint64 key, StringView member) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || !HasMemberNodes(*node)) {
        return 0;
    }

    for (const uint32 child : node->children) {
        if (table_.nodes[child].internalName == member) {
            return table_.nodes[child].key;
        }
    }

    return 0;
}

uint64 InspectorSource::ParentKey(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || node->parent == InspectorNoNode) {
        return 0;
    }

    const InspectorNode& parent = table_.nodes[node->parent];
    return HasMemberNodes(parent) ? parent.key : 0;
}

uint32 InspectorSource::TargetCount(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr ? static_cast<uint32>(TargetsOf(*node).Size()) : 0;
}

Result<CommandResult> InspectorSource::WriteMembers(uint64 key,
                                                    Span<const InspectorMemberValue> values,
                                                    StringView titleText) noexcept {
    const InspectorNode* parent = table_.Find(key);
    if (parent == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    if (!HasMemberNodes(*parent)) {
        return Result<CommandResult>::Failure(ErrorCode::Unsupported);
    }

    if (!CanEdit() || RefusesWrite(*parent)) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    // 이 행의 BeginEdit 안이면 그 되돌리기에 든다.
    const bool joins = dragKey_ == key && dragKind_ == DragKind::Member;
    if (dragKey_ != 0 && !joins) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 명령 전에 멤버 행을 모두 검증하고, 모든 대상이 이미 그 값인 멤버는 뺀다(WriteField와 같다).
    // 명령은 표를 다시 짓지 않으므로(다시 짓기는 대상 바꿈·지워진 대상 빼기뿐) 마디 주소는 이 호출
    // 동안 유효하다.
    Array<const InspectorNode*> members(allocator_);
    Array<const FieldValue*> changed(allocator_);
    FieldValue current(allocator_);
    for (const InspectorMemberValue& entry : values) {
        if (entry.value == nullptr) {
            return Result<CommandResult>::Failure(ErrorCode::InvalidArgument);
        }

        const uint64 memberKey = MemberKey(key, entry.member);
        if (memberKey == 0) {
            return Result<CommandResult>::Failure(ErrorCode::NotFound);
        }

        auto member = WritableNode(memberKey);
        if (!member) {
            return Result<CommandResult>::Failure(member.Error());
        }

        if (!member.Value()->undetermined) {
            auto read = ReadNode(*member.Value(), current);
            if (read && read.Value() == InspectorValueState::Single &&
                SameFieldValue(current, *entry.value)) {
                continue;
            }
        }

        if (auto kept = members.TryPushBack(member.Value()); !kept) {
            return Result<CommandResult>::Failure(kept.Error());
        }

        if (auto kept = changed.TryPushBack(entry.value); !kept) {
            return Result<CommandResult>::Failure(kept.Error());
        }
    }

    if (members.IsEmpty()) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    String title(allocator_);
    if (auto titled = titleText.IsEmpty() ? EditTitle(*parent, title) : title.TryAssign(titleText);
        !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    CommandResult last{.transactionId = dragTransaction_};
    if (!joins) {
        last = commands_->BeginTransaction(Header(readRevision_, 0), title.View());
        if (!last.IsSuccess()) {
            AfterCommand(*parent, last, "edit");
            return Result<CommandResult>::Success(last);
        }
    }

    const uint64 transaction = last.transactionId;
    for (usize index = 0; index < members.Size(); ++index) {
        last = commands_->SetProperty(Header(joins ? AnyRevision : last.revision, transaction),
                                      TargetsOf(*members[index]), table_.PathOf(*members[index]),
                                      *changed[index], nullptr, title.View());
        if (!last.IsSuccess()) {
            if (joins) {
                memberFailed_ = true;
            } else {
                CancelMembers(*parent, transaction);
            }

            AfterCommand(*members[index], last, "edit");
            return Result<CommandResult>::Success(last);
        }
    }

    if (joins) {
        memberWritten_ = true;
        for (const uint32 child : parent->children) {
            ReadOne(table_.nodes[child]);
        }

        return Result<CommandResult>::Success(last);
    }

    const CommandResult ended = commands_->EndTransaction(Header(AnyRevision, transaction));
    if (!ended.IsSuccess()) {
        CancelMembers(*parent, transaction);
    }

    AfterCommand(*parent, ended, "edit");
    return Result<CommandResult>::Success(ended);
}

void InspectorSource::CancelMembers(const InspectorNode& node, uint64 transactionId) noexcept {
    CancelMembers(node.persistId.View(), transactionId);
}

void InspectorSource::CancelMembers(StringView field, uint64 transactionId) noexcept {
    const CommandResult cancelled =
        commands_->CancelTransaction(Header(AnyRevision, transactionId));
    if (!cancelled.IsSuccess()) {
        // 다른 쪽 Transaction 안에 중첩된 범위는 취소할 수 없다 — 범위만 닫는다(쓴 멤버는 그
        // Transaction에 남는다).
        Log::Warning(LogInspector,
                     "The Inspector could not cancel the partial edit of {Field} ({Status}, "
                     "{Issue}, {Error}); the written members stay in the open transaction",
                     field, CommandStatusName(cancelled.status), CommandIssueName(cancelled.issue),
                     ErrorCodeName(cancelled.error));
        const CommandResult ended = commands_->EndTransaction(Header(AnyRevision, transactionId));
        if (!ended.IsSuccess()) {
            Log::Warning(LogInspector,
                         "The Inspector could not close the edit range of {Field} ({Status}, "
                         "{Issue}, {Error})",
                         field, CommandStatusName(ended.status), CommandIssueName(ended.issue),
                         ErrorCodeName(ended.error));
        }
    }

    // 취소가 앞서 쓴 멤버를 되돌렸다 — 지금 값을 다시 읽는다.
    ReadValues();
}

void InspectorSource::ClearDrag() noexcept {
    dragKey_ = 0;
    dragTransaction_ = 0;
    dragKind_ = DragKind::Value;
    rotationStarts_.Clear();
    ratioStarts_.Clear();
    memberWritten_ = false;
    memberFailed_ = false;
}

bool InspectorSource::TransactionDrag() const noexcept {
    return dragKind_ != DragKind::Value;
}

void InspectorSource::AbandonDrag() noexcept {
    if (dragKey_ == 0) {
        return;
    }

    const bool transaction = TransactionDrag();
    const CommandHeader header = Header(AnyRevision, dragTransaction_);
    const CommandResult result =
        transaction ? commands_->CancelTransaction(header) : commands_->CancelInteractive(header);
    if (result.IsSuccess()) {
        Log::Warning(LogInspector, "The Inspector canceled an unfinished drag");
    } else {
        Log::Warning(LogInspector,
                     "The Inspector could not cancel an unfinished drag ({Status}, "
                     "{Issue}, {Error})",
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
        // 회전·비율 끌기 범위는 취소할 수 없으면 닫는다(열린 범위를 남기지 않는다 —
        // CancelMembers와 같다).
        if (transaction) {
            const CommandResult ended =
                commands_->EndTransaction(Header(AnyRevision, dragTransaction_));
            if (!ended.IsSuccess()) {
                Log::Warning(LogInspector,
                             "The Inspector could not close the unfinished member drag "
                             "({Status}, {Issue}, {Error})",
                             CommandStatusName(ended.status), CommandIssueName(ended.issue),
                             ErrorCodeName(ended.error));
            }
        }
    }

    ClearDrag();
}

void InspectorSource::DropFailedDrag() noexcept {
    if (dragKey_ == 0) {
        return;
    }

    const bool transaction = TransactionDrag();
    const CommandHeader header = Header(AnyRevision, dragTransaction_);
    const CommandResult canceled =
        transaction ? commands_->CancelTransaction(header) : commands_->CancelInteractive(header);
    // 명령 쪽이 이미 끌기를 끝냈으면(끝난 편집의 Failed) TransactionMismatch다 — 할 일이 없다.
    if (!canceled.IsSuccess() && canceled.issue != CommandIssue::TransactionMismatch) {
        Log::Warning(LogInspector,
                     "The Inspector could not revert the failed drag ({Status}, {Issue}, {Error})",
                     CommandStatusName(canceled.status), CommandIssueName(canceled.issue),
                     ErrorCodeName(canceled.error));
        if (transaction) {
            const CommandResult ended =
                commands_->EndTransaction(Header(AnyRevision, dragTransaction_));
            if (!ended.IsSuccess()) {
                Log::Warning(LogInspector,
                             "The Inspector could not close the failed member drag ({Status}, "
                             "{Issue}, {Error})",
                             CommandStatusName(ended.status), CommandIssueName(ended.issue),
                             ErrorCodeName(ended.error));
            }
        }
    }

    ClearDrag();
    ReadValues();
}

uint32 InspectorSource::RootCount() const noexcept {
    return static_cast<uint32>(table_.roots.Size());
}

uint64 InspectorSource::RootKey(uint32 index) const noexcept {
    return index < table_.roots.Size() ? table_.nodes[table_.roots[index]].key : 0;
}

bool InspectorSource::HidesMembers(const InspectorNode& node) const noexcept {
    const bool structRow =
        node.kind == InspectorNodeKind::Struct ||
        (node.kind == InspectorNodeKind::Optional && node.value.kind == ValueKind::Struct);
    return structRow && editors_ != nullptr && FieldFactoryOf(node) == nullptr &&
           !editors_->StructOptions(node.value.type).showMembers;
}

uint32 InspectorSource::ChildCount(uint64 parent) const noexcept {
    const InspectorNode* node = table_.Find(parent);
    return node != nullptr && !HidesMembers(*node) ? static_cast<uint32>(node->children.Size()) : 0;
}

uint64 InspectorSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const InspectorNode* node = table_.Find(parent);
    if (node == nullptr || index >= node->children.Size() || HidesMembers(*node)) {
        return 0;
    }

    return table_.nodes[node->children[index]].key;
}

bool InspectorSource::Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return false;
    }

    out = ui::PropertyGridItem{};
    out.key = node->key;
    out.persistId = node->persistId.View();
    switch (node->kind) {
    case InspectorNodeKind::Category:
        out.kind = ui::PropertyGridItemKind::Category;
        break;
    case InspectorNodeKind::Group:
        out.kind = ui::PropertyGridItemKind::Group;
        break;
    case InspectorNodeKind::Value:
    case InspectorNodeKind::Struct:
    case InspectorNodeKind::Key:
    case InspectorNodeKind::Optional:
    case InspectorNodeKind::Instanced:
        out.kind = node->element != InspectorNoElement ? ui::PropertyGridItemKind::ArrayElement
                                                       : ui::PropertyGridItemKind::Property;
        out.arrayIndex = node->element != InspectorNoElement ? node->element : 0;
        out.containerKind = GridContainerKind(node->field);
        break;
    case InspectorNodeKind::Container:
        out.kind = ui::PropertyGridItemKind::ArrayHeader;
        out.containerKind = GridContainerKind(node->field);
        out.arrayCount = node->count;
        break;
    case InspectorNodeKind::More:
    case InspectorNodeKind::Custom:
        out.kind = ui::PropertyGridItemKind::Property;
        break;
    case InspectorNodeKind::CustomGroup:
        out.kind = ui::PropertyGridItemKind::Group;
        break;
    }

    // 정적 배열은 원소 수를 바꾸지 않는다(머리 단추·원소 메뉴 없음 — UiToolkit 35.14).
    out.fixedCount = node->field != nullptr && node->field->value.kind == ValueKind::StaticArray;

    out.hidesChildren = node->sectionRow;
    out.advanced = node->advanced;
    out.displayName = node->nameText.Clone();
    out.internalName = node->internalName;
    out.toolTip = node->toolTipText.Clone();
    out.toolTipNote = node->gateNote.IsEmpty() ? &node->layoutNote : &node->gateNote;
    out.valueText = node->valueText.View();
    out.undetermined = node->undetermined;
    out.differsFromDefault = node->differs;
    // 편집 조건(29장 ST6c1 세부 4): 토글 행은 체크 상자가 자기 조건이고 행 활성은 부모 꺼짐만 본다
    // (꺼진 토글도 누를 수 있다 — 격자가 이름·값을 흐린다).
    const bool parentOff =
        node->parent != InspectorNoNode && table_.nodes[node->parent].conditionOff;
    if (node->layoutToggle) {
        // 배치의 상자(29장 ST6d14): 꺼짐은 상자가 보이고 행 활성은 나머지 조건만 본다.
        out.editConditionToggle = node->layoutState;
        out.editConditionToolTip = &node->layoutToggle->toolTip;
        out.editConditionWhenReadOnly = CanUseLayoutToggle(*node);
        out.enabled = !parentOff && !node->rowOff && node->condition != EditConditionResult::False;
        if (node->layoutToggle->reset.IsBound()) {
            out.differsFromDefault = false;
            out.customResetVisible = node->layoutState != ui::CheckState::Unchecked;
        } else if (RefusesWrite(*node)) {
            // 상자가 살아 있어도 보통 되돌리기는 거절된다. 화살표를 보이지 않는다.
            out.differsFromDefault = false;
        }
    } else if (node->toggle != nullptr) {
        out.editConditionToggle =
            node->condition == EditConditionResult::True    ? ui::CheckState::Checked
            : node->condition == EditConditionResult::False ? ui::CheckState::Unchecked
                                                            : ui::CheckState::Indeterminate;
        out.enabled = !parentOff && !node->rowOff;
    } else {
        out.enabled = !node->conditionOff;
    }

    // 읽지 못한 대상이 있는 행과 편집 명령이 없는 원본의 행은 읽기 전용이다(29.4절 3). Set 원소
    // 값 칸은 키 글자뿐이라(키 바꾸기는 29.7절 후속) 원소 메뉴(Delete)만 이 상태를 따른다.
    out.readOnly = IsReadOnlyNode(*node) || node->unreadable || !CanEdit();
    out.valueWidth = ValueWidthOf(*node, FactoryOf(*node) != nullptr);
    // 값이 든 Optional<struct>는 struct 칸을 그대로 보인다(빈 것은 "Set to Value" 단추 폭이다).
    const bool structCell =
        node->kind == InspectorNodeKind::Struct ||
        (node->kind == InspectorNodeKind::Optional && node->value.kind == ValueKind::Struct &&
         node->shape.state == InspectorShapeState::Same && node->shape.set);
    if (editors_ != nullptr && FieldFactoryOf(*node) != nullptr) {
        if (const auto width = editors_->FieldValueWidth(node->field->id); width) {
            out.valueWidth = width;
        }
    } else if (structCell && editors_ != nullptr) {
        if (const auto width = editors_->StructOptions(node->value.type).valueWidth; width) {
            out.valueWidth = width;
        }
    }

    DescribeCustom(*node, out);
    return true;
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeValueElement(const ui::PropertyGridItem& item,
                                                                 Allocator& allocator) noexcept {
    auto made = MakeValueCell(item, allocator);
    const InspectorNode* const node = table_.Find(item.key);
    if (!made || !made.Value() || node == nullptr || node->pathCustom == InspectorNoCustom ||
        node->pathCustom >= Customs().Size() ||
        !Customs()[node->pathCustom].row.makeAfterValue.IsBound()) {
        return made;
    }

    return AddAfterValue(Customs()[node->pathCustom].row.makeAfterValue, made.Value(), allocator);
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeValueCell(const ui::PropertyGridItem& item,
                                                              Allocator& allocator) noexcept {
    // 사용자 정의 행은 배치 공장이다(29장 ST6d4 — 값 칸 등록부가 필요 없다, 한 행 전체면 격자가
    // 값 칸을 묻지 않는다).
    if (const InspectorLayoutBuilder::Custom* custom = CustomOf(item.key);
        custom != nullptr && !custom->group) {
        return MakeCustomElement(custom->row.makeValue, allocator, true);
    }

    if (editors_ == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    const InspectorNode* node = table_.Find(item.key);
    if (node == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    // 배치가 값 칸만 바꾼 필드 경로 행이다(29장 ST6d7). 배열 같은 묶음 필드도 바꿀 수 있다.
    if (node->pathCustom != InspectorNoCustom && node->pathCustom < Customs().Size()) {
        if (const InspectorRowFactory& cell = Customs()[node->pathCustom].row.makeValue;
            cell.IsBound()) {
            return MakeCustomElement(cell, allocator, true);
        }
    }

    if (node->kind == InspectorNodeKind::Category || node->kind == InspectorNodeKind::Group ||
        node->kind == InspectorNodeKind::Container ||
        node->kind == InspectorNodeKind::CustomGroup) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::Unsupported);
    }

    // 남은 원소 수 행은 이름만이다("{Count} more elements").
    if (node->kind == InspectorNodeKind::More) {
        return EmptyValue(allocator);
    }

    // Set 원소 값 칸은 키 글자다(29장 ST6b3b 세부 4 — 키가 바뀌면 표를 다시 지으므로 다시 보이기가
    // 없다).
    if (node->kind == InspectorNodeKind::Key) {
        auto label = ui::MakePlainLabel(allocator, ui_.shaper,
                                        Text::FromValue(node->keyText.View()), ui_.fontSize);
        if (!label) {
            return Result<SharedPtr<ui::Element>>::Failure(label.Error());
        }

        label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
        return Result<SharedPtr<ui::Element>>::Success(label.Value());
    }

    const FieldHandle handle(*this, item.key);
    const InspectorValueArgs args{
        .handle = handle, .item = item, .allocator = allocator, .ui = ui_};
    // 필드 공장이 있으면 그 공장이 배율 칸·후보 콤보보다 앞이다(Localization 8.4절 LZ5e5b3 — UE
    // details customization이 그 속성의 값 칸을 바꾼다).
    const bool customField = FieldFactoryOf(*node) != nullptr;
    const InspectorValueFactory factory = FactoryOf(*node);

    // Optional 칸은 모양이 원본 몫이라 여기서 짓는다(안쪽 칸만 등록부 공장 — 29장 ST6b3c 세부 3).
    if (node->kind == InspectorNodeKind::Optional) {
        auto cell = MakeOptionalValue(args, node->shape, factory, node->platformHeader);
        if (!cell) {
            return Result<SharedPtr<ui::Element>>::Failure(cell.Error());
        }

        return KeepCell(item.key, Move(cell.Value()));
    }

    // 플랫폼별 값은 값 칸 뒤에 더하기(머리)·지우기(덮어쓰기) 단추가 있다(29장 ST6d8).
    if (factory != nullptr && (node->platformHeader || node->platformOverride)) {
        auto cell = node->platformHeader
                        ? MakePlatformHeaderValue(args, factory)
                        : MakePlatformOverrideValue(args, factory, node->platformPartial,
                                                    node->displayName.View());
        if (!cell) {
            return Result<SharedPtr<ui::Element>>::Failure(cell.Error());
        }

        return KeepCell(item.key, Move(cell.Value()));
    }

    // 비율 행은 배율 칸이다(29장 ST6d2c2 — 잠금 버튼은 MakeNameExtension). x·y·z 숫자 struct가 아닌
    // 배치 실수는 알리고 등록부 칸으로 보인다.
    if (!customField && node->keepsRatio && node->kind == InspectorNodeKind::Struct) {
        auto cell = MakeScaleValue(args, preferences_);
        if (cell) {
            return KeepCell(item.key, Move(cell.Value()));
        }

        if (cell.Error() == ErrorCode::OutOfMemory) {
            return Result<SharedPtr<ui::Element>>::Failure(cell.Error());
        }

        Log::Warning(LogInspector,
                     "The Inspector cannot show {Field} as a scale row ({Error}); the row uses "
                     "its value editor without the ratio lock",
                     node->persistId.View(), ErrorCodeName(cell.Error()));
    }

    // 후보 함수나 배치의 후보가 있는 String·Name 행은 후보 콤보다(Localization 8.4절 LZ5e3 — 읽기
    // 전용 행은 꺼진 콤보, 다른 콤보 칸과 같다).
    if (!customField && HasValueOptions(*node)) {
        auto cell = MakeNodeOptions(args, node->layoutOptions);
        if (!cell) {
            return Result<SharedPtr<ui::Element>>::Failure(cell.Error());
        }

        return KeepCell(item.key, Move(cell.Value()));
    }

    if (factory == nullptr) {
        if (node->kind == InspectorNodeKind::Struct) {
            return EmptyValue(allocator);
        }

        // 공장이 없는 종류는 빈 칸으로 두고 종류마다 한 번 알린다(참조는 ST6b3d).
        const auto kind = static_cast<uint32>(node->value.kind);
        auto added = warnedKinds_.Add(kind);
        if (added && added.Value() == InsertOutcome::Inserted) {
            Log::Warning(LogInspector,
                         "The Inspector has no value editor for {Field} (value kind {Kind}); the "
                         "row shows no value",
                         node->persistId.View(), kind);
        }

        return EmptyValue(allocator);
    }

    auto cell = factory(args);
    if (!cell) {
        return Result<SharedPtr<ui::Element>>::Failure(cell.Error());
    }

    return KeepCell(item.key, Move(cell.Value()));
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeNameExtension(const ui::PropertyGridItem& item,
                                                                  Allocator&) noexcept {
    // 격자는 값 칸을 먼저 만든다 — 같은 행의 배율 칸이 만든 잠금 버튼을 이름 뒤에 둔다(UE
    // FComponentTransformDetails의 자리).
    const InspectorNode* node = table_.Find(item.key);
    if (node == nullptr || !node->keepsRatio || preferences_ == nullptr) {
        return Result<SharedPtr<ui::Element>>::Success({});
    }

    for (const LiveCell& cell : cells_) {
        if (cell.key != item.key) {
            continue;
        }

        const SharedPtr<ui::Element> element = cell.element.Lock();
        auto* value = ui::ElementCast<ui::TransformRowValue>(element.Get());
        if (value == nullptr) {
            break;
        }

        return Result<SharedPtr<ui::Element>>::Success(value->ScaleLock());
    }

    return Result<SharedPtr<ui::Element>>::Success({});
}

Result<SharedPtr<ui::Element>> InspectorSource::KeepCell(uint64 key,
                                                         InspectorValueCell&& cell) noexcept {
    // 다시 보일 칸을 기억한다(같은 행의 앞 칸은 격자가 버렸다 — 새 칸으로 바꾼다).
    if (cell.element && cell.sync.IsBound()) {
        LiveCell live{.key = key,
                      .element = cell.element,
                      .sync = Move(cell.sync),
                      .syncsWhileFocused = cell.syncsWhileFocused};
        LiveCell* same = nullptr;
        for (LiveCell& existing : cells_) {
            if (existing.key == key) {
                same = &existing;
                break;
            }
        }

        if (same != nullptr) {
            *same = Move(live);
        } else if (auto kept = cells_.TryPushBack(Move(live)); !kept) {
            return Result<SharedPtr<ui::Element>>::Failure(kept.Error());
        }
    }

    return Result<SharedPtr<ui::Element>>::Success(Move(cell.element));
}

usize InspectorSource::LiveCellCount() const noexcept {
    usize live = 0;
    for (const LiveCell& cell : cells_) {
        if (cell.element.Lock()) {
            ++live;
        }
    }

    return live;
}

void InspectorSource::SyncCells(const ui::Element* focus) noexcept {
    const InspectorNode* firstFailed = nullptr;
    ErrorCode firstError = ErrorCode::None;
    uint32 failed = 0;
    for (usize index = cells_.Size(); index > 0; --index) {
        LiveCell& cell = cells_[index - 1];
        const SharedPtr<ui::Element> element = cell.element.Lock();
        const InspectorNode* node = table_.Find(cell.key);
        if (!element || node == nullptr) {
            // 범위 안 번호라 실패하지 않는다.
            (void)cells_.TryRemoveAt(index - 1);
            continue;
        }

        if (cell.key == dragKey_) {
            continue;
        }

        bool focused = false;
        for (const ui::Element* at = focus; at != nullptr && !focused; at = at->Parent()) {
            focused = at == element.Get();
        }

        cell.skipped = focused && !cell.syncsWhileFocused;
        if (cell.skipped) {
            continue;
        }

        ui::PropertyGridItem item;
        if (!Describe(cell.key, item)) {
            continue;
        }

        const FieldHandle handle(*this, cell.key);
        auto synced = cell.sync.Execute(
            *element,
            InspectorValueArgs{.handle = handle, .item = item, .allocator = allocator_, .ui = ui_});
        if (!synced) {
            ++failed;
            if (firstFailed == nullptr) {
                firstFailed = node;
                firstError = synced.Error();
            }
        }
    }

    if (firstFailed != nullptr) {
        Log::Warning(LogInspector,
                     "The Inspector could not show the new values of {Count} rows, first {Field} "
                     "({Error}); those rows keep the old values",
                     failed, firstFailed->persistId.View(), ErrorCodeName(firstError));
    }

    RefreshCompanions();
}

bool InspectorSource::HasSkippedCells() const noexcept {
    for (const LiveCell& cell : cells_) {
        if (cell.skipped) {
            return true;
        }
    }

    return false;
}

void InspectorSource::OnRowFocusLeft(uint64 key) noexcept {
    for (const LiveCell& cell : cells_) {
        if (cell.key == key && cell.skipped) {
            // 초점을 옮기는 중이라 바로 다시 읽지 않는다.
            refreshWake_.ExecuteIfBound(false);
            return;
        }
    }
}

void InspectorSource::SetValueEditors(const InspectorValueEditors* editors,
                                      InspectorUiContext context) noexcept {
    editors_ = editors;
    ui_ = Move(context);
}

Result<TypeLease> InspectorSource::AcquireEnum(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || node->field == nullptr) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    if (node->value.kind != ValueKind::Enum) {
        return Result<TypeLease>::Failure(ErrorCode::TypeMismatch);
    }

    return Registry().Types().AcquireValueType(node->value.type, TypeKind::Enum);
}

Result<Name> InspectorSource::MakeName(uint64 key, StringView text) const noexcept {
    if (table_.Find(key) == nullptr) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    NamePool* names = Registry().Names();
    if (names == nullptr) {
        return Result<Name>::Failure(ErrorCode::Unsupported);
    }

    return names->TryIntern(text);
}

Result<void> InspectorSource::NameText(uint64 key, Name name, String& out) const noexcept {
    if (table_.Find(key) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    NamePool* names = Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto lease = names->Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return out.TryAssign(lease.Value().View());
}

} // namespace rocks::editor
