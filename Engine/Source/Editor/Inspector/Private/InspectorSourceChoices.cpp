#include "InspectorSource.h"

#include "InspectorBuilder.h"
#include "InspectorLog.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/InlineObjects/FieldTypeFilters.h>
#include <EditorBackend/ObjectGone.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <EditorBackend/WorldEditing/EntityReferenceRead.h>
#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/TextSort.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditCondition.h>
#include <Object/EditOptions.h>
#include <Object/InstancedStruct.h>
#include <Object/PathTarget.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// 형·객체 고르기 후보다(Docs/Design/RocksStrata 29장 ST6b3c 세부 4·ST6b3d 세부 3·4 —
// InstancedStruct에 담을 struct, ClassRef 클래스, 객체 참조, EditorMetadata 2.6절 필터).
namespace rocks::editor {

namespace {

// Component 후보 표시 이름의 이음표다("{Actor}.{Component 타입}").
constexpr StringView ComponentChoiceSeparator = ".";

// 후보 순서다: 보이는 이름(화면 언어 순) → TypeId.
Result<void> AppendTypeChoiceKey(const InspectorTypeChoice& choice, ShownTextKey& key) noexcept {
    auto added = key.Append(choice.displayName);
    if (added) {
        added = key.AppendNumber(choice.type.high);
    }

    return added ? key.AppendNumber(choice.type.low) : Move(added);
}

// 후보 순서다: 이름(화면 언어 순) → handle. 이름이 같은 Actor도 늘 같은 차례로 보인다.
Result<void> AppendObjectChoiceKey(const InspectorObjectChoice& choice,
                                   ShownTextKey& key) noexcept {
    auto added = key.Append(choice.displayName.View());
    if (added) {
        added = key.AppendNumber(choice.object.registry);
    }

    if (added) {
        added = key.AppendNumber(choice.object.slot);
    }

    return added ? key.AppendNumber(choice.object.generation) : Move(added);
}

// 클래스 후보 표지 조건이다(Abstract는 AllowAbstract일 때만, Deprecated·HiddenInPicker는 빠진다 —
// UE Class Viewer).
bool PickableClass(const FieldEditorMeta* meta, const TypeLease& candidate) noexcept {
    const TypeSchema& schema = candidate.Schema();
    if (HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    if (schema.editor != nullptr && HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker)) {
        return false;
    }

    const bool allowAbstract =
        meta != nullptr && HasFlag(meta->flags, FieldEditFlags::AllowAbstract);
    return allowAbstract || !HasFlag(schema.flags, TypeFlags::Abstract);
}

// 객체 후보를 모은다(World의 파괴 대기 아닌 Actor와 그 Component — 29장 ST6b3d 세부 4,
// Outliner에 보이지 않는 Actor 제외 — 41장 41.5절 3).
class ObjectChoiceCollector {
public:
    ObjectChoiceCollector(World& world, const FieldEditorMeta* meta, const TypeLease& expected,
                          Array<InspectorObjectChoice>& out) noexcept
        : world_(world), meta_(meta), expected_(expected), out_(out) {
    }

    // 모두 모은다(상한을 넘으면 앞 InspectorMaxObjectChoices만 두고 Truncated가 참).
    Result<void> Collect(Allocator& allocator) noexcept {
        Array<ObjectHandle> actors(allocator);
        Result<void> listed = Result<void>::Success();
        world_.ForEachActor([&](ObjectHandle actor) noexcept {
            if (listed && !world_.IsPendingDestroy(actor)) {
                listed = actors.TryPushBack(actor);
            }
        });
        if (!listed) {
            return listed;
        }

        Array<ObjectHandle> parts(allocator);
        String label(allocator);
        for (const ObjectHandle actor : actors) {
            if (truncated_) {
                break;
            }

            // Outliner에 보이지 않는 Actor(Level의 WorldSettings 등)와 그 Component는 후보가
            // 아니다(41장 41.5절 3 — UE 액터 선택기 IsActorDisplayable). 순회 사이에 사라진 Actor는
            // 아래와 같이 건너뛴다.
            auto listed = IsListedInEditor(world_, actor);
            if (!listed && listed.Error() != ErrorCode::StaleHandle) {
                return Result<void>::Failure(listed.Error());
            }

            if (!listed || !listed.Value()) {
                continue;
            }

            // 레벨 스크립트도 후보가 아니다(LevelScript 11.10절).
            auto script = IsLevelScriptActor(world_, actor);
            if (!script && script.Error() != ErrorCode::StaleHandle) {
                return Result<void>::Failure(script.Error());
            }

            if (!script || script.Value()) {
                continue;
            }

            if (auto read = ReadActor(actor, label, parts); !read) {
                // 순회 사이에 사라진 Actor는 후보가 아니다.
                if (read.Error() == ErrorCode::StaleHandle) {
                    continue;
                }

                return read;
            }

            if (auto added = AddActor(actor, label, parts.View(), allocator); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    bool Truncated() const noexcept {
        return truncated_;
    }

private:
    // actor의 label(비면 타입 표시 이름)과 Component 목록을 읽는다.
    Result<void> ReadActor(ObjectHandle actor, String& label, Array<ObjectHandle>& parts) noexcept {
        label.Clear();
        parts.Clear();
        auto borrowed = world_.Resolve<Actor>(actor);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        const Actor& object = *resolved.Value();
        if (auto named = label.TryAssign(object.Label()); !named) {
            return named;
        }

        for (const ObjectHandle part : object.Components()) {
            if (part.IsNull()) {
                continue;
            }

            if (auto pushed = parts.TryPushBack(part); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddActor(ObjectHandle actor, String& label, Span<const ObjectHandle> parts,
                          Allocator& allocator) noexcept {
        auto lease = world_.Objects().AcquireType(world_.Access(), actor);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        // 빈 label은 타입 표시 이름이다(Outliner와 같다).
        if (label.IsEmpty()) {
            if (auto named = TypeDisplayNameSource(lease.Value().Schema(), label); !named) {
                return named;
            }
        }

        if (AcceptsReferenceType(meta_, expected_, lease.Value())) {
            if (auto added = Add(actor, label.View()); !added) {
                return added;
            }
        }

        String name(allocator);
        for (const ObjectHandle part : parts) {
            if (truncated_ || world_.IsPendingDestroy(part)) {
                continue;
            }

            auto type = world_.Objects().AcquireType(world_.Access(), part);
            if (!type) {
                if (type.Error() == ErrorCode::StaleHandle) {
                    continue;
                }

                return Result<void>::Failure(type.Error());
            }

            if (!AcceptsReferenceType(meta_, expected_, type.Value())) {
                continue;
            }

            auto named = name.TryAssign(label.View());
            if (named) {
                named = name.TryAppend(ComponentChoiceSeparator);
            }

            String typeName(allocator);
            if (named) {
                named = TypeDisplayNameSource(type.Value().Schema(), typeName);
            }

            if (named) {
                named = name.TryAppend(typeName.View());
            }

            if (named) {
                named = Add(part, name.View());
            }

            if (!named) {
                return named;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Add(ObjectHandle object, StringView displayName) noexcept {
        if (out_.Size() >= InspectorMaxObjectChoices) {
            truncated_ = true;
            return Result<void>::Success();
        }

        InspectorObjectChoice choice(out_.GetAllocator());
        choice.object = object;
        if (auto named = choice.displayName.TryAssign(displayName); !named) {
            return named;
        }

        return out_.TryPushBack(Move(choice));
    }

    World& world_;
    const FieldEditorMeta* meta_ = nullptr;
    const TypeLease& expected_;
    Array<InspectorObjectChoice>& out_;
    bool truncated_ = false;
};

} // namespace

Result<void> InspectorSource::StructChoices(uint64 key,
                                            Array<InspectorTypeChoice>& out) const noexcept {
    return TypeChoices(key, ValueKind::InstancedStruct, out);
}

Result<void> InspectorSource::ClassChoices(uint64 key,
                                           Array<InspectorTypeChoice>& out) const noexcept {
    return TypeChoices(key, ValueKind::ClassReference, out);
}

Result<Text> InspectorSource::ClassName(uint64 key, TypeId type) const noexcept {
    if (table_.Find(key) == nullptr) {
        return Result<Text>::Failure(ErrorCode::NotFound);
    }

    auto lease = Registry().Types().Acquire(type);
    if (!lease) {
        return Result<Text>::Failure(lease.Error());
    }

    return TypeDisplayName(lease.Value().Schema());
}

bool InspectorSource::HasValueOptions(const InspectorNode& node) noexcept {
    const bool textValue =
        node.value.kind == ValueKind::Utf8String || node.value.kind == ValueKind::Name;
    const bool hasFunction = node.field != nullptr && node.field->editor != nullptr &&
                             node.field->editor->options != Guid{};
    // 배치의 후보는 Guid도 받는다(29장 ST6d16).
    const bool hasLayoutOptions =
        node.layoutOptions && (textValue || node.value.kind == ValueKind::Guid);
    return node.kind == InspectorNodeKind::Value &&
           (hasLayoutOptions || (textValue && hasFunction));
}

Result<void> InspectorSource::ValueOptions(uint64 key, Array<String>& out) const noexcept {
    out.Clear();
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!HasValueOptions(*node)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 배치의 후보가 먼저다(29장 ST6d15).
    if (const SharedPtr<InspectorFieldOptions> options = node->layoutOptions) {
        auto listed = options->list.Execute(out);
        if (!listed) {
            out.Clear();
        }

        return listed;
    }

    // 멤버 함수는 필드 주인(필드 단계를 뗀 경로)에서, static 함수는 대상 없이 부른다.
    const Span<const ObjectHandle> targets = TargetsOf(*node);
    const PropertyPath ownerPath = OwnerPathOf(*node);
    Array<EditConditionOwner> owners(allocator_);
    if (auto reserved = owners.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle target : targets) {
        (void)owners.TryPushBack(EditConditionOwner{PathTarget(target), ownerPath});
    }

    ObjectRegistry& registry = Registry();
    const EditConditionTarget target{.registry = &registry,
                                     .access = &Access(),
                                     .types = &registry.Types(),
                                     .allocator = &allocator_,
                                     .owners = owners.View()};
    return CallEditOptions(target, *node->field->editor, out);
}

const FieldSuggestions* InspectorSource::SuggestionsOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    const bool isText =
        node != nullptr && node->kind == InspectorNodeKind::Value && node->field != nullptr &&
        (node->value.kind == ValueKind::Utf8String || node->value.kind == ValueKind::Name);
    const FieldSuggestions* suggestions =
        isText && document_ != nullptr ? document_->Suggestions() : nullptr;
    return suggestions != nullptr && suggestions->Offers(node->field->id) ? suggestions : nullptr;
}

Result<void> InspectorSource::TypeChoices(uint64 key, ValueKind kind,
                                          Array<InspectorTypeChoice>& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // InstancedStruct는 Instanced 마디, ClassRef는 행 값 형식(필드·원소·Map 값)으로 본다.
    const bool instanced = kind == ValueKind::InstancedStruct;
    if (instanced ? node->kind != InspectorNodeKind::Instanced
                  : node->value.kind != ValueKind::ClassReference) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out.Clear();
    TypeRegistry& types = Registry().Types();
    Array<TypeVersionEntry> listed(allocator_);
    if (auto got = types.ListTypeVersions(listed); !got) {
        return got;
    }

    const TypeKind wanted = instanced ? TypeKind::Struct : TypeKind::Class;
    const TypeId base = node->value.type;
    const FieldEditorMeta* meta = node->field != nullptr ? node->field->editor : nullptr;
    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != wanted) {
            continue;
        }

        auto lease = instanced ? types.AcquireValueType(entry.type, TypeKind::Struct)
                               : types.Acquire(entry.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeLease& candidate = lease.Value();
        if (base != TypeId{} && !candidate.IsA(base)) {
            continue;
        }

        // struct는 담을 수 있어야 하고(UE SInstancedStructPicker), 클래스는 고르기 표지를 본다.
        const bool usable =
            instanced ? rocks::detail::CheckInstancedStructContent(candidate.Struct()).IsOk()
                      : PickableClass(meta, candidate);
        if (!usable || !PassesTypeFilters(meta, candidate)) {
            continue;
        }

        // 배치가 좁힌 기반이다(RestrictFieldClass — 29장 ST6d 세부 2).
        if (!instanced && node->fieldClass != TypeId{} && !candidate.IsA(node->fieldClass)) {
            continue;
        }

        if (!instanced && node->classFilter && !node->classFilter->Execute(candidate)) {
            continue;
        }

        auto named = TypeDisplayName(candidate.Schema());
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        InspectorTypeChoice choice;
        choice.type = entry.type;
        choice.displayName = Move(named.Value());

        if (auto pushed = out.TryPushBack(Move(choice)); !pushed) {
            return pushed;
        }
    }

    auto sorted = SortByShownText(out.View(), CurrentTextContext(), &AppendTypeChoiceKey);
    if (!sorted) {
        out.Clear();
    }

    return sorted;
}

bool InspectorSource::IsEntityReference(const InspectorNode& node) noexcept {
    // 값이 있는 자리만이다(빈 Optional에는 가리킬 값이 없다).
    return HasMemberNodes(node) && node.value.kind == ValueKind::Struct &&
           node.value.type == GeneratedType<SoftEntityId>::Id();
}

Result<const InspectorNode*> InspectorSource::ReferenceNode(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<const InspectorNode*>::Failure(ErrorCode::NotFound);
    }

    // 행 값 형식으로 본다(필드·원소·Map 값).
    if (node->value.kind != ValueKind::ObjectReference &&
        node->value.kind != ValueKind::WeakObjectReference && !IsEntityReference(*node)) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    return Result<const InspectorNode*>::Success(node);
}

Result<TypeLease> InspectorSource::ExpectedReference(const InspectorNode& node) const noexcept {
    // 엔티티 참조의 값 형식은 가리키는 객체의 형식이 아니다(좁히기는 필드 필터만).
    if (node.value.type == TypeId{} || IsEntityReference(node)) {
        return Result<TypeLease>::Success(TypeLease{});
    }

    return Registry().Types().Acquire(node.value.type);
}

Result<InspectorReferenceValue> InspectorSource::ReadReference(uint64 key) const noexcept {
    using Read = Result<InspectorReferenceValue>;
    auto found = ReferenceNode(key);
    if (!found) {
        return Read::Failure(found.Error());
    }

    const InspectorNode& node = *found.Value();
    if (!IsEntityReference(node)) {
        FieldValue value(allocator_);
        auto read = ReadField(key, value);
        if (!read) {
            return Read::Failure(read.Error());
        }

        // 지운 객체를 가리키던 약한 참조는 빈 값이다. 실행 취소로 객체가 돌아오면 다시 그 객체다.
        const bool isGone = IsObjectGone(Registry(), Access(), value.reference);
        return Read::Success(InspectorReferenceValue{
            .state = read.Value(), .object = isGone ? ObjectHandle{} : value.reference});
    }

    // 지난 원소 번호일 수 있다(다시 짓기를 기다린다).
    if (node.pathStale) {
        return Read::Failure(ErrorCode::NotReady);
    }

    WorldDocument* document = document_->AsWorldDocument();
    if (document == nullptr) {
        return Read::Failure(ErrorCode::Unsupported);
    }

    const Span<const ObjectHandle> targets = TargetsOf(node);
    const PropertyPath path = table_.PathOf(node);
    InspectorReferenceValue value;
    for (usize index = 0; index < targets.Size(); ++index) {
        auto read = ReadEntityReference(document->GetWorld(), targets[index], path, allocator_);
        if (!read) {
            return Read::Failure(read.Error());
        }

        const EntityReferenceValue& current = read.Value();
        if (index == 0) {
            value.object = current.object;
            value.isMissing = current.isMissing;
        } else if (current.object != value.object || current.isMissing != value.isMissing) {
            value.state = InspectorValueState::Multiple;
        }
    }

    return Read::Success(value);
}

Result<CommandResult> InspectorSource::WriteReference(uint64 key, ObjectHandle object) noexcept {
    using Written = Result<CommandResult>;
    auto found = ReferenceNode(key);
    if (!found) {
        return Written::Failure(found.Error());
    }

    const InspectorNode& node = *found.Value();
    if (!IsEntityReference(node)) {
        FieldValue value(allocator_);
        value.kind = node.value.kind;
        value.reference = object;
        return WriteField(key, value);
    }

    if (!CanEdit() || RefusesWrite(node)) {
        return Written::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Written::Failure(ErrorCode::Busy);
    }

    // 모든 대상이 이미 그 객체를 가리키면 명령을 부르지 않는다(WriteField와 같다). 풀리지 않는 값은
    // 빈 값이 아니므로 비우기가 쓴다.
    auto current = ReadReference(key);
    if (!current) {
        return Written::Failure(current.Error());
    }

    const InspectorReferenceValue& value = current.Value();
    if (value.state == InspectorValueState::Single && !value.isMissing && value.object == object) {
        return Written::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    String title(allocator_);
    if (auto titled = EditTitle(node, title); !titled) {
        return Written::Failure(titled.Error());
    }

    const CommandResult result = commands_->SetEntityReference(
        Header(readRevision_, 0), TargetsOf(node), table_.PathOf(node), object, title.View());
    AfterCommand(node, result, "edit");
    return Written::Success(result);
}

Result<void> InspectorSource::ObjectChoices(uint64 key,
                                            Array<InspectorObjectChoice>& out) const noexcept {
    auto found = ReferenceNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    out.Clear();
    // 테이블이 있으면 문서가 있다. 에셋 문서 안 객체 고르기는 후속이다(29.7절).
    WorldDocument* document = document_->AsWorldDocument();
    if (document == nullptr) {
        return Result<void>::Success();
    }

    const InspectorNode& node = *found.Value();
    auto expected = ExpectedReference(node);
    if (!expected) {
        return Result<void>::Failure(expected.Error());
    }

    const FieldEditorMeta* meta = node.field != nullptr ? node.field->editor : nullptr;
    ObjectChoiceCollector collector(document->GetWorld(), meta, expected.Value(), out);
    if (auto collected = collector.Collect(allocator_); !collected) {
        out.Clear();
        return collected;
    }

    if (collector.Truncated()) {
        Log::Warning(LogInspector,
                     "The Inspector lists only the first {Count} objects for {Field}; more "
                     "objects match",
                     InspectorMaxObjectChoices, node.persistId.View());
    }

    auto sorted = SortByShownText(out.View(), CurrentTextContext(), &AppendObjectChoiceKey);
    if (!sorted) {
        out.Clear();
    }

    return sorted;
}

Result<ObjectHandle> InspectorSource::SelectedObject(uint64 key) const noexcept {
    auto found = ReferenceNode(key);
    if (!found) {
        return Result<ObjectHandle>::Failure(found.Error());
    }

    WorldDocument* document = document_->AsWorldDocument();
    if (document == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    const InspectorNode& node = *found.Value();
    auto expected = ExpectedReference(node);
    if (!expected) {
        return Result<ObjectHandle>::Failure(expected.Error());
    }

    World& world = document->GetWorld();
    const FieldEditorMeta* meta = node.field != nullptr ? node.field->editor : nullptr;
    for (const ObjectHandle object : document->Selection().Elements()) {
        if (object.IsNull() || !document->Contains(object) || world.IsPendingDestroy(object)) {
            continue;
        }

        // 후보에 없는 레벨 스크립트와 그 Component는 고르지 않은 것으로 본다(LevelScript 11.10절).
        const ObjectHandle owner = world.GetOwningActor(object);
        const auto script = IsLevelScriptActor(world, owner.IsNull() ? object : owner);
        if (!script || script.Value()) {
            continue;
        }

        auto lease = world.Objects().AcquireType(world.Access(), object);
        if (lease && AcceptsReferenceType(meta, expected.Value(), lease.Value())) {
            return Result<ObjectHandle>::Success(object);
        }
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

ObjectHandle InspectorSource::NamedObject() const noexcept {
    if (targets_.IsEmpty() || document_ == nullptr) {
        return {};
    }

    WorldDocument* document = document_->AsWorldDocument();
    if (document == nullptr) {
        return targets_.Size() == 1 ? targets_[0] : ObjectHandle{};
    }

    World& world = document->GetWorld();
    const ObjectHandle owner = world.GetOwningActor(targets_[0]);
    for (const ObjectHandle target : targets_) {
        if (owner.IsNull() || world.GetOwningActor(target) != owner) {
            return targets_.Size() == 1 ? targets_[0] : ObjectHandle{};
        }
    }

    return owner;
}

Result<void> InspectorSource::NamedActors(Array<ObjectHandle>& out) const noexcept {
    WorldDocument* document = document_ != nullptr ? document_->AsWorldDocument() : nullptr;
    if (document == nullptr) {
        return Result<void>::Success();
    }

    HashSet<ObjectHandle> known(allocator_);
    World& world = document->GetWorld();
    for (const ObjectHandle target : targets_) {
        if (world.GetOwningActor(target).IsNull()) {
            return Result<void>::Success();
        }
    }

    for (const ObjectHandle target : targets_) {
        const ObjectHandle owner = world.GetOwningActor(target);
        if (known.Contains(owner)) {
            continue;
        }

        if (auto marked = known.Add(owner); !marked) {
            return Result<void>::Failure(marked.Error());
        }

        if (auto added = out.TryPushBack(owner); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

TypeRegistry* InspectorSource::NamedType(TypeId& type) const noexcept {
    const ObjectHandle named = NamedObject();
    WorldDocument* document = document_ != nullptr ? document_->AsWorldDocument() : nullptr;
    if (document == nullptr || targets_.IsEmpty()) {
        return nullptr;
    }

    World& world = document->GetWorld();
    if (named.IsNull()) {
        // 대상이 여러 Actor의 컴포넌트면 공통 클래스는 Actor다.
        type = HasBaseType() && world.HasActor(targets_[0]) ? base_.Schema().id
                                                            : ObjectTypeIdOf<Actor>();
        return &world.Objects().Types();
    }

    auto lease = world.Objects().AcquireType(world.Access(), named);
    if (!lease) {
        return nullptr;
    }

    type = lease.Value().Schema().id;
    return &world.Objects().Types();
}

Result<Text> InspectorSource::TargetName() const noexcept {
    const ObjectHandle named = NamedObject();
    if (named.IsNull() || !base_.IsValid()) {
        return Result<Text>::Failure(ErrorCode::WrongContext);
    }

    WorldDocument* document = document_->AsWorldDocument();
    if (document == nullptr) {
        return TypeDisplayName(base_.Schema());
    }

    // Actor면 label이다(Outliner 행과 같다 — 값이라 번역하지 않는다).
    World& world = document->GetWorld();
    if (world.GetOwningActor(named) == named) {
        String label(allocator_);
        auto read = world.With<Actor>(
            named, [&label](Actor& value) noexcept { return label.TryAssign(value.Label()); });
        if (!read) {
            return Result<Text>::Failure(read.Error());
        }

        if (!label.View().IsEmpty()) {
            Text text = Text::FromValue(label.View());
            if (!text.IsValid()) {
                return Result<Text>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<Text>::Success(Move(text));
        }
    }

    // 빈 label·Actor가 아닌 대상은 형식 표시 이름 Text다(Docs/Design/Localization 6.2절 LZ5a3b2).
    auto lease = world.Objects().AcquireType(world.Access(), named);
    if (!lease) {
        return Result<Text>::Failure(lease.Error());
    }

    return TypeDisplayName(lease.Value().Schema());
}

Result<CommandResult> InspectorSource::SelectReferenced(uint64 key) noexcept {
    auto found = ReferenceNode(key);
    if (!found) {
        return Result<CommandResult>::Failure(found.Error());
    }

    if (commands_ == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotReady);
    }

    const InspectorNode& node = *found.Value();
    auto read = ReadReference(key);
    if (!read || read.Value().state == InspectorValueState::Multiple ||
        read.Value().object.IsNull() || !document_->Contains(read.Value().object)) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    // 선택이 바뀌면 Inspector가 다시 지을 수 있다 — 명령 뒤에는 마디를 보지 않는다.
    String field(allocator_);
    if (auto named = field.TryAssign(node.persistId.View()); !named) {
        return Result<CommandResult>::Failure(named.Error());
    }

    const ObjectHandle selected[] = {read.Value().object};
    const CommandResult result =
        commands_->Select(Header(readRevision_, 0),
                          SelectionEdit{.mode = SelectionMode::Replace, .handles = selected});
    if (result.status != CommandStatus::Success) {
        Log::Warning(LogInspector,
                     "The Inspector could not select the object of {Field} ({Issue}, {Error})",
                     field.View(), CommandIssueName(result.issue), ErrorCodeName(result.error));
    }

    return Result<CommandResult>::Success(result);
}

} // namespace rocks::editor
