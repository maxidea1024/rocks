#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Object/ConstructionContext.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/LevelTransform.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// Entity ID 다시 매기기다(Docs/Design/LevelPackage/06-World.ko.md 6.10절 LP7w).
namespace rocks {

namespace detail {

// Actor의 Entity ID 칸에 닿는 문이다(setter가 없다 — 편입하지 않은 사본에서만 바꾼다).
struct EntityRemapAccess {
    static Guid EntityGuid(const Actor& actor) noexcept {
        return actor.entityGuid_;
    }

    static void SetEntityGuid(Actor& actor, Guid value) noexcept {
        actor.entityGuid_ = value;
    }

    static bool IsAdopted(const Actor& actor) noexcept {
        return actor.world_ != nullptr;
    }

    // Level의 배치 원소 배열이다(ReadOnly 필드 — 편입하지 않은 사본에서만 바꾼다, 14.9절).
    static Array<InstancedStruct<>>& Placements(Level& level) noexcept {
        return level.placements_;
    }
};

} // namespace detail

namespace {

constexpr LogCategory LogEntityRemap{"World"};

bool RemapGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 배치 원소 하나의 다시 매기기 계획이다(검사 뒤 apply로 쓴다).
struct PlacementPlan {
    ObjectHandle level;
    uint32 element = 0;
    const EntityRemapPlacementHook* hook = nullptr;
    Guid fresh;
};

// 대응표(from 정렬)에서 value의 새 값을 찾는다(없으면 null).
const EntityRemap* FindRemap(Span<const EntityRemap> table, const Guid& value) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (RemapGuidLess(table[middle].from, value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].from == value ? &table[low] : nullptr;
}

// node의 Actor 판정과 Entity ID다.
struct ActorEntity {
    bool actor = false;
    Guid entity;
};

// 다시 매기는 객체가 있는 곳이다: 게시된(편입하지 않은) 객체 또는 트랜잭션의 공개 전 객체(15.17절).
class RemapSite {
public:
    RemapSite(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    explicit RemapSite(ConstructionContext& transaction) noexcept
        : registry_(transaction.Registry()), access_(transaction.Access()),
          transaction_(&transaction) {
    }

    ObjectRegistry& Registry() const noexcept {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // box에 떼어 둔 필드 값이다. 경로의 첫 단계가 그 필드다.
    RemapSite(ObjectRegistry& registry, const ObjectAccessContext& access,
              DetachedValue& box) noexcept
        : registry_(registry), access_(access), box_(&box) {
    }

    bool Staged() const noexcept {
        return transaction_ != nullptr;
    }

    PathTarget Target(ObjectHandle object) const noexcept {
        if (box_ != nullptr) {
            return PathTarget::Value(*box_);
        }

        return transaction_ != nullptr ? PathTarget::Staged(*transaction_, object)
                                       : PathTarget(object);
    }

    // 편입 전 사본·공개 전 객체의 로드 fixup이라 ReadOnly 자리도 쓰고 setter·통지를 부르지 않는다
    // (14.9절 — staged 경로 쓰기는 ReadOnly를 막지 않고 통지가 없다).
    Result<void> WriteValue(ObjectHandle object, PropertyPath path,
                            const FieldValue& value) const noexcept {
        if (transaction_ != nullptr || box_ != nullptr) {
            return PathWrite(registry_, access_, Target(object), path, value);
        }

        return PathRestoreValue(registry_, access_, object, path, value);
    }

    Result<TypeLease> AcquireType(ObjectHandle object) const noexcept {
        return transaction_ != nullptr ? transaction_->AcquireType(object)
                                       : registry_.AcquireType(access_, object);
    }

    Result<ActorEntity> ReadActor(ObjectHandle node) const noexcept {
        ActorEntity out;
        if (transaction_ != nullptr) {
            auto actor = transaction_->Get<Actor>(node);
            if (!actor) {
                return actor.Error() == ErrorCode::TypeMismatch
                           ? Result<ActorEntity>::Success(out)
                           : Result<ActorEntity>::Failure(actor.Error());
            }

            out.actor = true;
            out.entity = detail::EntityRemapAccess::EntityGuid(*actor.Value());
            return Result<ActorEntity>::Success(out);
        }

        auto actor = registry_.Resolve<Actor>(access_, node);
        if (!actor) {
            return actor.Error() == ErrorCode::TypeMismatch
                       ? Result<ActorEntity>::Success(out)
                       : Result<ActorEntity>::Failure(actor.Error());
        }

        auto pointer = actor.Value().Get();
        if (!pointer) {
            return Result<ActorEntity>::Failure(pointer.Error());
        }

        if (detail::EntityRemapAccess::IsAdopted(*pointer.Value())) {
            Log::Error(LogEntityRemap,
                       "Entity remap was given an actor that is adopted by a world; remap only "
                       "copies that are not in a world");
            return Result<ActorEntity>::Failure(ErrorCode::InvalidArgument);
        }

        out.actor = true;
        out.entity = detail::EntityRemapAccess::EntityGuid(*pointer.Value());
        return Result<ActorEntity>::Success(out);
    }

    Result<void> WriteActor(ObjectHandle node, Guid value) const noexcept {
        if (transaction_ != nullptr) {
            auto actor = transaction_->GetForWrite<Actor>(node);
            if (!actor) {
                return Result<void>::Failure(actor.Error());
            }

            detail::EntityRemapAccess::SetEntityGuid(*actor.Value(), value);
            return Result<void>::Success();
        }

        auto actor = registry_.ResolveForWrite<Actor>(access_, node);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto pointer = actor.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        detail::EntityRemapAccess::SetEntityGuid(*pointer.Value(), value);
        return Result<void>::Success();
    }

private:
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ConstructionContext* transaction_ = nullptr;
    DetachedValue* box_ = nullptr;
};

// 객체 하나의 SoftEntityId 값을 리플렉션 경로로 찾아 대응표로 고친다(struct 멤버·배열·StaticArray·
// Map 값·Optional·InstancedStruct·PropertyBag 안 — 경로 단계는 struct 깊이만큼, 원소 index·key는
// 단계를 늘리지 않는다).
class SoftEntityRewriter {
public:
    SoftEntityRewriter(Allocator& allocator, const RemapSite& site, Span<const EntityRemap> table,
                       TypeId softEntityType, Guid entityField,
                       const EntityRemapCallbacks& callbacks) noexcept
        : allocator_(allocator), site_(site), registry_(site.Registry()), access_(site.Access()),
          table_(table), softEntityType_(softEntityType), entityField_(entityField),
          callbacks_(callbacks), keyWires_(allocator), keys_(allocator) {
    }

    Result<void> Rewrite(usize node, ObjectHandle object, const TypeLease& lease) noexcept {
        node_ = node;
        object_ = object;
        keyWires_.Clear();
        keys_.Clear();
        return Visit(lease, 0);
    }

    // lease의 최상위 필드 index만 본다. countOnly면 바꿀 수만 센다.
    Result<void> RewriteField(ObjectHandle object, const TypeLease& lease, usize index,
                              bool countOnly) noexcept {
        object_ = object;
        countOnly_ = countOnly;
        keyWires_.Clear();
        keys_.Clear();
        return VisitField(lease.Schema().fields[index], lease.FieldStruct(index), 0);
    }

    uint32 Rewritten() const noexcept {
        return rewritten_;
    }

private:
    // source(TypeLease·StructView)의 필드를 depth 단계에서 본다.
    template <class Source>
    Result<void> Visit(const Source& source, uint32 depth) noexcept {
        if (depth >= MaxPropertyPathSteps) {
            return Result<void>::Success();
        }

        const TypeSchema& schema = source.Schema();
        for (usize index = 0; index < schema.fields.Size(); ++index) {
            if (auto visited = VisitField(schema.fields[index], source.FieldStruct(index), depth);
                !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    // depth 단계의 필드 하나를 본다. inner는 그 필드의 struct 값이나 원소의 view다.
    Result<void> VisitField(const FieldSchema& field, const StructView& inner,
                            uint32 depth) noexcept {
        const ValueKind kind = field.value.kind;
        const bool structValue = kind == ValueKind::Struct;
        // 컨테이너 원소가 struct·내용 값(InstancedStruct·PropertyBag)인지다(배치 기록
        // Array<InstancedStruct<>> 등 — Prefab 14.9절, 묶음 — 리플렉션 B9n4).
        const bool instancedElement = ValueKindHoldsContent(field.element.kind);
        const bool structElement = field.element.kind == ValueKind::Struct || instancedElement;
        if (!structValue && !ValueKindHoldsContent(kind) &&
            !((kind == ValueKind::Array || kind == ValueKind::StaticArray ||
               kind == ValueKind::Map || kind == ValueKind::Optional) &&
              structElement)) {
            return Result<void>::Success();
        }

        const TypeId innerType = structValue ? field.value.type : field.element.type;
        steps_[depth] = PathStep{field.id, 0, PathSelector::None};
        if (structValue) {
            if (auto visited = Enter(inner, innerType, depth, false); !visited) {
                return visited;
            }

            return Result<void>::Success();
        }

        if (kind == ValueKind::Optional) {
            auto set =
                PathIsOptionalSet(registry_, access_, site_.Target(object_), Path(depth + 1));
            if (!set) {
                return Result<void>::Failure(set.Error());
            }

            if (set.Value()) {
                if (auto visited = Enter(inner, innerType, depth, instancedElement); !visited) {
                    return visited;
                }
            }

            return Result<void>::Success();
        }

        if (ValueKindHoldsContent(kind)) {
            if (auto visited = EnterInstanced(depth); !visited) {
                return visited;
            }

            return Result<void>::Success();
        }

        if (kind == ValueKind::Map) {
            if (auto visited = VisitMap(field, inner, innerType, depth); !visited) {
                return visited;
            }

            return Result<void>::Success();
        }

        // 배열(Array·StaticArray)이다.
        auto count = PathCount(registry_, access_, site_.Target(object_), Path(depth + 1));
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        for (usize element = 0; element < count.Value(); ++element) {
            steps_[depth] = PathStep{field.id, static_cast<uint32>(element), PathSelector::Index};
            if (auto visited = Enter(inner, innerType, depth, instancedElement); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    // steps_[depth]가 가리키는 struct 값으로 들어간다(SoftEntityId면 고친다). instanced면 그 자리는
    // 내용 값(InstancedStruct·PropertyBag)이라 담긴 타입을 읽어 들어간다.
    Result<void> Enter(const StructView& inner, TypeId innerType, uint32 depth,
                       bool instanced) noexcept {
        if (instanced) {
            return EnterInstanced(depth);
        }

        if (innerType == softEntityType_) {
            return Leaf(depth);
        }

        return inner.IsEmpty() ? Result<void>::Success() : Visit(inner, depth + 1);
    }

    // steps_[0..depth]가 가리키는 내용 값(InstancedStruct·PropertyBag — 묶음은 배치 struct)의
    // 내용으로 들어간다(비어 있으면 건너뛴다).
    Result<void> EnterInstanced(uint32 depth) noexcept {
        auto content =
            PathReadInstancedType(registry_, access_, site_.Target(object_), Path(depth + 1));
        if (!content) {
            // 비어 있는 InstancedStruct다.
            if (content.Error() == ErrorCode::NotFound) {
                return Result<void>::Success();
            }

            return Result<void>::Failure(content.Error());
        }

        if (!content.Value().IsValid()) {
            return Result<void>::Success();
        }

        if (content.Value().Id() == softEntityType_) {
            return Leaf(depth);
        }

        return Visit(content.Value().Struct(), depth + 1);
    }

    Result<void> VisitMap(const FieldSchema& field, const StructView& inner, TypeId innerType,
                          uint32 depth) noexcept {
        Array<FieldValue> keys(allocator_);
        if (auto read =
                PathReadKeys(registry_, access_, site_.Target(object_), Path(depth + 1), keys);
            !read) {
            return read;
        }

        const usize keyBase = keys_.Size();
        for (const FieldValue& key : keys) {
            PathKeyValue value;
            value.kind = key.kind;
            value.boolean = key.boolean;
            value.unsignedInteger = key.unsignedInteger;
            value.signedInteger = key.signedInteger;
            value.guid = key.guid;
            value.digest = key.digest;
            value.text = key.string.View();
            NameLease lease;
            if (key.kind == ValueKind::Name && registry_.Names() != nullptr) {
                auto acquired = registry_.Names()->Acquire(key.name);
                if (!acquired) {
                    return Result<void>::Failure(acquired.Error());
                }

                lease = Move(acquired.Value());
                value.text = lease.View();
            } else if (key.kind == ValueKind::ClassReference) {
                value.guid = key.type;
            }

            Array<uint8> wire(allocator_);
            if (auto made = AppendPathKey(value, wire); !made) {
                return made;
            }

            if (!keyWires_.TryPushBack(Move(wire)) ||
                !keys_.TryPushBack(PathKey{key.kind, keyWires_[keyWires_.Size() - 1].View()})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            steps_[depth] =
                PathStep{field.id, static_cast<uint32>(keys_.Size() - 1), PathSelector::Key};
            if (auto visited =
                    Enter(inner, innerType, depth, ValueKindHoldsContent(field.element.kind));
                !visited) {
                return visited;
            }

            // 다음 키는 같은 자리를 쓴다(앞 단계의 키는 그대로).
            (void)keys_.TryRemoveAt(keyBase, keys_.Size() - keyBase);
            (void)keyWires_.TryRemoveAt(keyBase, keyWires_.Size() - keyBase);
        }

        return Result<void>::Success();
    }

    // steps_[0..depth]가 가리키는 SoftEntityId 값의 entity를 고친다.
    Result<void> Leaf(uint32 depth) noexcept {
        if (depth + 1 >= MaxPropertyPathSteps) {
            return Result<void>::Success();
        }

        steps_[depth + 1] = PathStep{entityField_, 0, PathSelector::None};
        FieldValue value(allocator_);
        if (auto read = PathRead(registry_, access_, site_.Target(object_), Path(depth + 2), value);
            !read) {
            return read;
        }

        const Guid from = value.guid;
        const EntityRemap* remap = FindRemap(table_, from);
        if (remap == nullptr && !(callbacks_.clearUnmatched && !(from == Guid{}))) {
            return Result<void>::Success();
        }

        if (countOnly_) {
            ++rewritten_;
            return Result<void>::Success();
        }

        value.guid = remap != nullptr ? remap->to : Guid{};
        if (auto written = site_.WriteValue(object_, Path(depth + 2), value); !written) {
            return written;
        }

        ++rewritten_;
        if (value.guid == Guid{} && callbacks_.cleared != nullptr) {
            return callbacks_.cleared(callbacks_.user, node_, object_, from);
        }

        return Result<void>::Success();
    }

    PropertyPath Path(uint32 steps) const noexcept {
        return PropertyPath{Span<const PathStep>(steps_, steps), keys_.View()};
    }

    Allocator& allocator_;
    const RemapSite& site_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Span<const EntityRemap> table_;
    TypeId softEntityType_;
    Guid entityField_;
    const EntityRemapCallbacks& callbacks_;
    usize node_ = 0;
    ObjectHandle object_{};
    PathStep steps_[MaxPropertyPathSteps];
    // Key 단계의 키 wire(앞 단계부터 — PathKey가 빌린다)다.
    Array<Array<uint8>> keyWires_;
    Array<PathKey> keys_;
    uint32 rewritten_ = 0;
    bool countOnly_ = false;
};

// source(TypeLease·StructView) 값 안에 SoftEntityId가 있을 수 있는지다(SoftEntityRewriter와 같은
// 범위와 깊이 한도).
template <class Source>
bool MayHold(const Source& source, TypeId softEntityType, uint32 depth) noexcept {
    if (depth >= MaxPropertyPathSteps) {
        return false;
    }

    const TypeSchema& schema = source.Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        const ValueKind kind = field.value.kind;
        const bool container = kind == ValueKind::Array || kind == ValueKind::StaticArray ||
                               kind == ValueKind::Map || kind == ValueKind::Optional;
        if (ValueKindHoldsContent(kind) ||
            (container && ValueKindHoldsContent(field.element.kind))) {
            return true;
        }

        const bool structValue = kind == ValueKind::Struct;
        const bool structElement = field.element.kind == ValueKind::Struct &&
                                   (kind == ValueKind::Array || kind == ValueKind::StaticArray ||
                                    kind == ValueKind::Map || kind == ValueKind::Optional);
        if (!structValue && !structElement) {
            continue;
        }

        const TypeId innerType = structValue ? field.value.type : field.element.type;
        if (innerType == softEntityType) {
            return true;
        }

        const StructView inner = source.FieldStruct(index);
        if (!inner.IsEmpty() && MayHold(inner, softEntityType, depth + 1)) {
            return true;
        }
    }

    return false;
}

// SoftEntityId 형의 entity 필드 ID다(없으면 빈 값).
Guid EntityFieldOf(const TypeSchema& softEntity) noexcept {
    for (const FieldSchema& field : softEntity.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "entity") {
            return field.id;
        }
    }

    return Guid{};
}

// CountEntityIds와 RemapEntityIds의 본체다.
Result<usize> RewriteOneField(const RemapSite& site, ObjectHandle object, const TypeLease& type,
                              usize field, Span<const EntityRemap> table, bool countOnly) noexcept {
    const EntityRemapCallbacks callbacks;
    SoftEntityRewriter rewriter(site.Registry().ObjectAllocator(), site, table,
                                GeneratedType<SoftEntityId>::Id(),
                                EntityFieldOf(GeneratedType<SoftEntityId>::Schema()), callbacks);
    auto done = rewriter.RewriteField(object, type, field, countOnly);
    return done ? Result<usize>::Success(rewriter.Rewritten())
                : Result<usize>::Failure(done.Error());
}

// 굽는 레벨 인스턴스에서 안쪽 레벨 지역 값 local의 World 안 값이다(World::AdoptLevel과 같은 식).
Guid EmbeddedEntity(const EntityRemapEmbed& embed, const Guid& local) noexcept {
    return DeriveGuid(World::LevelInstanceEntityDomain, embed.levelInstance, local);
}

// RemapEntities·RemapStagedEntities의 본체다(site가 게시·staged를 정한다).
Result<void> RemapImpl(const RemapSite& site, TypeRegistry& types, Span<const ObjectHandle> nodes,
                       const EntityRemapCallbacks& callbacks, Array<EntityRemap>& issued) noexcept {
    issued.Clear();
    const EntityRemapEmbed* embed = callbacks.embed;
    if (embed != nullptr ? site.Staged() || embed->levelInstance == Guid{} ||
                               !IsAcceptableLevelTransform(embed->levelTransform)
                         : callbacks.issue == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = site.Registry();
    const ObjectAccessContext& access = site.Access();
    Allocator& allocator = issued.GetAllocator();
    // 1. Actor entityGuid의 새 값(바꾸기 전에 모두 정하고 검사한다).
    Array<ObjectHandle> actors(allocator);
    for (const ObjectHandle node : nodes) {
        if (node.IsNull()) {
            continue;
        }

        auto actor = site.ReadActor(node);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        if (!actor.Value().actor) {
            continue;
        }

        const Guid old = actor.Value().entity;
        if (old == Guid{}) {
            continue;
        }

        auto fresh = embed != nullptr ? Result<Guid>::Success(EmbeddedEntity(*embed, old))
                                      : callbacks.issue(callbacks.user, old);
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        if (fresh.Value() == Guid{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!issued.TryPushBack(EntityRemap{old, fresh.Value()}) || !actors.TryPushBack(node)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 2. Level 노드의 배치 원소: 인스턴스 Guid 새 값(배치 대응표 — Entity 표와 따로)과 펼친 노드
    // 파생 값(원소 타입 hook — 14.9절).
    Array<PlacementPlan> plans(allocator);
    Array<EntityRemap> instances(allocator);
    for (const ObjectHandle node : nodes) {
        if (node.IsNull()) {
            continue;
        }

        if (site.Staged()) {
            // 배치 원소 hook은 게시된 Level만 다룬다(staged 판은 프리팹 펼치기용 — Level이 없다).
            auto type = site.AcquireType(node);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (type.Value().IsNativeA(NativeTypeKey<Level>())) {
                Log::Error(LogEntityRemap,
                           "Staged entity remap was given a level; level placements are remapped "
                           "only on published copies");
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        auto level = registry.Resolve<Level>(access, node);
        if (!level) {
            if (level.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(level.Error());
        }

        auto pointer = level.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        if (pointer.Value()->IsAdopted()) {
            Log::Error(LogEntityRemap,
                       "Entity remap was given a level that is adopted by a world; remap only "
                       "copies that are not in a world");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Span<const InstancedStruct<>> elements = pointer.Value()->Placements();
        for (usize index = 0; index < elements.Size(); ++index) {
            const InstancedStruct<>& element = elements[index];
            if (element.IsEmpty()) {
                continue;
            }

            const TypeId type = element.Type().Id();
            const EntityRemapPlacementHook* hook = callbacks.placement != nullptr
                                                       ? callbacks.placement(callbacks.user, type)
                                                       : nullptr;
            if (hook == nullptr || hook->instance == nullptr || hook->derive == nullptr ||
                (embed != nullptr ? hook->embed == nullptr : hook->apply == nullptr)) {
                Log::Error(LogEntityRemap,
                           "Level placement element type {TypeHigh}:{TypeLow} has no remap hook; "
                           "the copy would keep its instance ids (LevelPlacementRemapMissing)",
                           type.high, type.low);
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            auto old = hook->instance(element);
            if (!old) {
                return Result<void>::Failure(old.Error());
            }

            if (old.Value() == Guid{}) {
                continue;
            }

            auto fresh = embed != nullptr ? Result<Guid>::Success(old.Value())
                         : callbacks.issueInstance != nullptr
                             ? callbacks.issueInstance(callbacks.user, old.Value())
                             : callbacks.issue(callbacks.user, old.Value());
            if (!fresh) {
                return Result<void>::Failure(fresh.Error());
            }

            if (fresh.Value() == Guid{}) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const usize firstDerived = issued.Size();
            if (auto derived = hook->derive(callbacks.assets, element, fresh.Value(), issued);
                !derived) {
                return derived;
            }

            // hook의 새 값은 복제 규칙(파생 틀을 비운다)이라 굽기는 옛 값에서 바로 유도한다.
            for (usize at = firstDerived; embed != nullptr && at < issued.Size(); ++at) {
                issued[at].to = EmbeddedEntity(*embed, issued[at].from);
            }

            if (!instances.TryPushBack(EntityRemap{old.Value(), fresh.Value()}) ||
                !plans.TryPushBack(
                    PlacementPlan{node, static_cast<uint32>(index), hook, fresh.Value()})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 배치 인스턴스 Guid 겹침(본문에 같은 instanceGuid 둘 — 사본에서 같은 새 값이 된다).
    algo::Sort(instances.View(), [](const EntityRemap& left, const EntityRemap& right) noexcept {
        return RemapGuidLess(left.from, right.from);
    });
    for (usize index = 1; index < instances.Size(); ++index) {
        if (instances[index - 1].from == instances[index].from) {
            Log::Error(LogEntityRemap,
                       "Level placements hold instance id {High}:{Low} twice; the copy cannot give "
                       "them distinct ids",
                       instances[index].from.high, instances[index].from.low);
            issued.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    algo::Sort(instances.View(), [](const EntityRemap& left, const EntityRemap& right) noexcept {
        return RemapGuidLess(left.to, right.to);
    });
    for (usize index = 1; index < instances.Size(); ++index) {
        if (instances[index - 1].to == instances[index].to) {
            Log::Error(LogEntityRemap,
                       "Level placement instance ids {FirstHigh}:{FirstLow} and {SecondHigh}:"
                       "{SecondLow} were issued the same new id {High}:{Low}; the copy cannot keep "
                       "them distinct",
                       instances[index - 1].from.high, instances[index - 1].from.low,
                       instances[index].from.high, instances[index].from.low,
                       instances[index].to.high, instances[index].to.low);
            issued.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 2b. 더할 대응(프리팹 spawn의 삭제 노드 지우기 등).
    if (callbacks.deriveExpanded != nullptr) {
        if (auto derived = callbacks.deriveExpanded(callbacks.user, issued); !derived) {
            return derived;
        }
    }

    // 3. 대응표 정렬과 겹침 검사(from 유일, to는 빈 Guid(지우기)를 빼고 유일).
    algo::Sort(issued.View(), [](const EntityRemap& left, const EntityRemap& right) noexcept {
        return RemapGuidLess(left.from, right.from);
    });
    Array<Guid> targets(allocator);
    if (!targets.TryReserve(issued.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < issued.Size(); ++index) {
        if (index != 0 && issued[index - 1].from == issued[index].from) {
            Log::Error(LogEntityRemap,
                       "Entity remap table maps entity {High}:{Low} twice; two remapped actors or "
                       "derived entries share that id",
                       issued[index].from.high, issued[index].from.low);
            issued.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (issued[index].to != Guid{}) {
            (void)targets.TryPushBack(issued[index].to);
        }
    }

    algo::Sort(targets.View(), &RemapGuidLess);
    for (usize index = 1; index < targets.Size(); ++index) {
        if (targets[index - 1] == targets[index]) {
            Log::Error(LogEntityRemap,
                       "Entity remap table gives new entity {High}:{Low} to two entities; the "
                       "remapped actors would share that id",
                       targets[index].high, targets[index].low);
            issued.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 4. Actor entityGuid를 바꾼다.
    for (const ObjectHandle node : actors) {
        auto actor = site.ReadActor(node);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        const EntityRemap* remap = FindRemap(issued.View(), actor.Value().entity);
        if (remap != nullptr) {
            if (auto written = site.WriteActor(node, remap->to); !written) {
                return written;
            }
        }
    }

    // 4b. 배치 원소의 인스턴스 Guid와 리플렉션 밖 Entity ID(apply — 원소 타입 hook).
    for (const PlacementPlan& plan : plans) {
        auto level = registry.ResolveForWrite<Level>(access, plan.level);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        auto pointer = level.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        InstancedStruct<>& element =
            detail::EntityRemapAccess::Placements(*pointer.Value())[plan.element];
        auto applied =
            embed != nullptr
                ? plan.hook->embed(allocator, element, *embed, issued.View())
                : plan.hook->apply(allocator, callbacks.assets, element, plan.fresh, issued.View());
        if (!applied) {
            return applied;
        }
    }

    // 5. 같은 그래프 값인 SoftEntityId를 고친다.
    auto softEntity = types.AcquireValueType(GeneratedType<SoftEntityId>::Id(), TypeKind::Struct);
    if (!softEntity) {
        return Result<void>::Failure(softEntity.Error());
    }

    const Guid entityField = EntityFieldOf(softEntity.Value().Struct().Schema());
    if (entityField == Guid{}) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SoftEntityRewriter rewriter(allocator, site, issued.View(), GeneratedType<SoftEntityId>::Id(),
                                entityField, callbacks);
    for (usize index = 0; index < nodes.Size(); ++index) {
        const ObjectHandle node = nodes[index];
        if (node.IsNull()) {
            continue;
        }

        auto lease = site.AcquireType(node);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto rewritten = rewriter.Rewrite(index, node, lease.Value()); !rewritten) {
            return rewritten;
        }
    }

    return Result<void>::Success();
}

} // namespace

bool MayHoldSoftEntityIds(const TypeLease& type) noexcept {
    return MayHold(type, GeneratedType<SoftEntityId>::Id(), 0);
}

Result<usize> CountEntityIds(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle object, const TypeLease& type, usize field,
                             Span<const EntityRemap> table) noexcept {
    if (field >= type.Schema().fields.Size()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return RewriteOneField(RemapSite(registry, access), object, type, field, table, true);
}

Result<usize> RemapEntityIds(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const TypeLease& type, usize field, DetachedValue& box,
                             Span<const EntityRemap> table) noexcept {
    if (field >= type.Schema().fields.Size() || box.IsEmpty() ||
        !(box.FieldId() == type.Schema().fields[field].id)) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    box.AcceptReadOnlyWrites();
    return RewriteOneField(RemapSite(registry, access, box), ObjectHandle{}, type, field, table,
                           false);
}

Result<void> RemapEntities(ObjectRegistry& registry, TypeRegistry& types,
                           const ObjectAccessContext& access, Span<const ObjectHandle> nodes,
                           const EntityRemapCallbacks& callbacks,
                           Array<EntityRemap>& issued) noexcept {
    return RemapImpl(RemapSite(registry, access), types, nodes, callbacks, issued);
}

Result<usize> RewriteLevelPlacementTextIds(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle level,
    const EntityRemapPlacementHook* (*placement)(void* user, TypeId type) noexcept, void* user,
    AssetId owner, Span<const Guid> chosen) noexcept {
    if (placement == nullptr || owner.IsNull() || chosen.IsEmpty()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    // 목록 꼴(AssetRuntime IsChosenTextIdList와 같은 규칙 — World는 AssetRuntime에 기대지 않는다):
    // null id 없음, GuidLess 엄격 오름차순.
    for (usize index = 0; index < chosen.Size(); ++index) {
        if (chosen[index] == Guid{}) {
            return Result<usize>::Failure(ErrorCode::InvalidArgument);
        }

        if (index > 0 && !RemapGuidLess(chosen[index - 1], chosen[index])) {
            return Result<usize>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto resolved = registry.ResolveForWrite<Level>(access, level);
    if (!resolved) {
        return Result<usize>::Failure(resolved.Error());
    }

    auto pointer = resolved.Value().Get();
    if (!pointer) {
        return Result<usize>::Failure(pointer.Error());
    }

    if (pointer.Value()->IsAdopted()) {
        Log::Error(LogEntityRemap,
                   "Placement text reissue was given a level that is adopted by a world; "
                   "rewrite only copies that are not in a world");
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& scratch = registry.ObjectAllocator();
    usize rewritten = 0;
    for (InstancedStruct<>& element : detail::EntityRemapAccess::Placements(*pointer.Value())) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const EntityRemapPlacementHook* hook = placement(user, type);
        if (hook == nullptr) {
            Log::Error(LogEntityRemap,
                       "Level placement element type {TypeHigh}:{TypeLow} has no placement "
                       "hook; its asset texts cannot be given new ids",
                       type.high, type.low);
            return Result<usize>::Failure(ErrorCode::NotFound);
        }

        if (hook->reissueTexts == nullptr) {
            continue;
        }

        auto texts = hook->reissueTexts(scratch, element, owner, chosen);
        if (!texts) {
            return Result<usize>::Failure(texts.Error());
        }

        rewritten += texts.Value();
    }

    return Result<usize>::Success(rewritten);
}

Result<void> RemapStagedEntities(ConstructionContext& transaction, TypeRegistry& types,
                                 Span<const ObjectHandle> nodes,
                                 const EntityRemapCallbacks& callbacks,
                                 Array<EntityRemap>& issued) noexcept {
    return RemapImpl(RemapSite(transaction), types, nodes, callbacks, issued);
}

} // namespace rocks
