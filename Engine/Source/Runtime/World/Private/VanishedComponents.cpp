#include <World/VanishedComponents.h>

#include "SchemaFieldId.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Memory.h>
#include <Serialization/Record.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

// 사라진 선언 Component의 자리 옮기기다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.5절).
// 사라진 노드의 값은 graph의 Record에서 읽고, 살아 있는 노드의 값은 필드를 적용한 객체에서 읽는다.
namespace rocks {
namespace detail {

class VanishedComponentRelocation {
public:
    VanishedComponentRelocation(Allocator& allocator, ConstructionContext& transaction,
                                Span<const ObjectHandle> nodes, Span<const ObjectHandle> imports,
                                Array<ReplacedVanishedRoot>* replaced) noexcept
        : allocator_(allocator), transaction_(transaction), nodes_(nodes), imports_(imports),
          replaced_(replaced), table_(allocator), gone_(allocator), parents_(allocator),
          moves_(allocator) {
    }

    Result<void> Run(Span<const uint8> graph) noexcept {
        ObjectGraphLimits limits;
        limits.maxObjects = math::Max(nodes_.Size(), usize{1});
        limits.maxExternalReferences = imports_.Size();
        // 이미 부르는 쪽의 한도로 읽은 본문이다. 레벨 본문은 기본 한도(64 MiB)보다 클 수 있다.
        limits.maxBytes = math::Max(limits.maxBytes, graph.Size());
        limits.maxWork = math::Max(limits.maxWork, uint64{8} * graph.Size());
        if (auto read = ReadGraphNodeTable(allocator_, graph, limits, table_); !read) {
            return read;
        }

        if (table_.Size() != nodes_.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto found = FindGone();
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            return Result<void>::Success();
        }

        if (auto read = ReadParents(); !read) {
            return read;
        }

        // 쓰기 전에 모두 계산한다. 먼저 옮긴 Component가 다른 것의 저장 때 사슬에 있을 수 있다.
        if (auto planned = PlanRoots(); !planned) {
            return planned;
        }

        if (auto planned = PlanChildren(); !planned) {
            return planned;
        }

        for (const Relocation& move : moves_) {
            if (auto applied = Apply(move); !applied) {
                return applied;
            }
        }

        return Result<void>::Success();
    }

private:
    // 사라진 Component나 다시 붙일 Component가 저장 때 가졌던 배치다.
    struct Placement {
        explicit Placement(Allocator& allocator) noexcept : socket(allocator) {
        }

        Transform relative;
        // 부착 부모의 노드 번호(1부터)나 외부 참조 token이다. 0이면 없다.
        uint32 parent = 0;
        String socket;
        bool absoluteLocation = false;
        bool absoluteRotation = false;
        bool absoluteScale = false;
    };

    // Component 하나의 새 배치다. 앞의 후보부터 붙일 수 있는 부모를 고르고, 없으면 떼어 world에
    // 둔다.
    struct Relocation {
        explicit Relocation(Allocator& allocator) noexcept : stored(allocator) {
        }

        ObjectHandle subject;
        Placement stored;
        // 규칙 2의 부모다(상대 값을 지키고 socket은 비운다). 없으면 null이다.
        ObjectHandle declared;
        // 사라지지 않은 부모다(root가 옛 root에게서 이어받은 것 — 상대 값과 socket을 지킨다).
        ObjectHandle kept;
        // root에 붙일 Actor다(규칙 3). local은 그 root 기준이다. 없으면 null이다.
        ObjectHandle actor;
        bool keepSocket = false;
        Transform local;
        Transform world;
    };

    // 사라진 노드와 그 Outer 자손을 표시한다. 하나라도 있으면 참이다. 모르는 타입이나 삭제 표지로
    // 건너뛴 노드는 들지 않는다.
    Result<bool> FindGone() noexcept {
        if (!gone_.TryResize(table_.Size())) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        bool any = false;
        for (usize node = 0; node < table_.Size(); ++node) {
            const GraphNodeTableEntry& entry = table_[node];
            if (!nodes_[node].IsNull() || entry.outer == 0) {
                continue;
            }

            const usize outer = entry.outer - 1;
            if (gone_[outer]) {
                gone_[node] = true;
                continue;
            }

            if (entry.kind != GraphNodeKindDeclaredSubobject || nodes_[outer].IsNull()) {
                continue;
            }

            auto owner = transaction_.AcquireType(nodes_[outer]);
            if (!owner) {
                return Result<bool>::Failure(owner.Error());
            }

            gone_[node] = DeclarationIndex(owner.Value(), entry.subobject) == NoDeclaration;
            any = any || gone_[node];
        }

        return Result<bool>::Success(any);
    }

    // 살아 있는 SceneComponent와 사라진 노드의 저장된 부착 부모를 모은다.
    Result<void> ReadParents() noexcept {
        if (!parents_.TryResize(table_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize node = 0; node < table_.Size(); ++node) {
            if (!gone_[node]) {
                auto scene = IsNative(nodes_[node], NativeTypeKey<SceneComponent>());
                if (!scene) {
                    return Result<void>::Failure(scene.Error());
                }

                if (!scene.Value()) {
                    continue;
                }
            }

            static const Guid attachParent = SchemaFieldId<SceneComponent>("attachParent_");
            auto parent = ReadReference(node, attachParent);
            if (!parent) {
                return Result<void>::Failure(parent.Error());
            }

            parents_[node] = parent.Value();
        }

        return Result<void>::Success();
    }

    // 규칙 1이다: root를 잃은 Actor마다 새 클래스의 root가 그 배치를 이어받는다. root 필드는 여기서
    // 채운다(저장된 값을 읽는 쪽은 Record를 보므로 뒤의 계산을 바꾸지 않는다).
    Result<void> PlanRoots() noexcept {
        for (usize node = 0; node < table_.Size(); ++node) {
            auto actor = IsNative(nodes_[node], NativeTypeKey<Actor>());
            if (!actor) {
                return Result<void>::Failure(actor.Error());
            }

            if (!actor.Value()) {
                continue;
            }

            auto oldRoot = StoredRoot(node);
            if (!oldRoot) {
                return Result<void>::Failure(oldRoot.Error());
            }

            if (!IsGone(oldRoot.Value())) {
                continue;
            }

            auto type = transaction_.AcquireType(nodes_[node]);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            const usize index = RootDeclaration(type.Value());
            if (index == NoDeclaration) {
                continue;
            }

            auto root = transaction_.DeclaredSubobject(nodes_[node], index);
            if (!root) {
                return Result<void>::Failure(root.Error());
            }

            auto owner = transaction_.GetForWrite<Actor>(nodes_[node]);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (auto set = transaction_.SetReference(nodes_[node], owner.Value()->rootComponent_,
                                                     root.Value());
                !set) {
                return set;
            }

            if (auto planned = Plan(root.Value(), oldRoot.Value() - 1, ObjectHandle{}); !planned) {
                return planned;
            }

            if (replaced_ != nullptr) {
                const ReplacedVanishedRoot row{oldRoot.Value() - 1, root.Value()};
                if (auto added = replaced_->TryPushBack(row); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 규칙 2와 3이다: 부착 부모를 잃은 살아 있는 Component를 다시 붙인다.
    Result<void> PlanChildren() noexcept {
        for (usize node = 0; node < table_.Size(); ++node) {
            const uint32 parent = parents_[node];
            if (gone_[node] || !IsGone(parent)) {
                continue;
            }

            auto inherits = InheritsRoot(node);
            if (!inherits) {
                return Result<void>::Failure(inherits.Error());
            }

            if (inherits.Value()) {
                continue;
            }

            auto declared = DeclaredParent(node, parent);
            if (!declared) {
                return Result<void>::Failure(declared.Error());
            }

            if (auto planned = Plan(nodes_[node], node, declared.Value()); !planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

    // subject를 노드 source의 저장된 배치에 두는 옮기기를 더한다.
    Result<void> Plan(ObjectHandle subject, usize source, ObjectHandle declared) noexcept {
        auto added = moves_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        Relocation& move = *added.Value();
        move.subject = subject;
        move.declared = declared;
        if (auto read = ReadPlacement(source, move.stored); !read) {
            return read;
        }

        const uint32 parent = move.stored.parent;
        if (parent != 0 && !IsGone(parent)) {
            move.kept = HandleOf(parent);
        }

        uint32 oldRoot = 0;
        if (IsGone(parent)) {
            // 사라진 부모를 가졌던 Actor다.
            uint32 actor = table_[parent - 1].outer;
            while (actor != 0) {
                auto found = IsNative(nodes_[actor - 1], NativeTypeKey<Actor>());
                if (!found) {
                    return Result<void>::Failure(found.Error());
                }

                if (found.Value()) {
                    break;
                }

                actor = table_[actor - 1].outer;
            }

            if (actor != 0) {
                auto root = StoredRoot(actor - 1);
                if (!root) {
                    return Result<void>::Failure(root.Error());
                }

                oldRoot = root.Value();
                move.actor = nodes_[actor - 1];
            }
        }

        auto reached = StoredWorld(move.stored, oldRoot, move.local, move.world);
        if (!reached) {
            return Result<void>::Failure(reached.Error());
        }

        if (!reached.Value()) {
            move.actor = ObjectHandle{};
        } else if (parent == oldRoot) {
            // 새 root가 옛 root의 자리를 이어받으므로 상대 값과 socket이 그대로 맞다.
            move.local = move.stored.relative;
            move.keepSocket = true;
        }

        return Result<void>::Success();
    }

    Result<void> Apply(const Relocation& move) noexcept {
        if (!move.declared.IsNull()) {
            auto allowed = CanAttach(move.subject, move.declared);
            if (!allowed) {
                return Result<void>::Failure(allowed.Error());
            }

            if (allowed.Value()) {
                return Write(move, move.declared, StringView(), move.stored.relative);
            }
        }

        ObjectHandle target = move.kept;
        StringView socket = move.stored.socket.View();
        Transform relative = move.stored.relative;
        if (target.IsNull() && !move.actor.IsNull()) {
            auto owner = transaction_.Get<Actor>(move.actor);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            target = owner.Value()->rootComponent_.Handle();
            socket = move.keepSocket ? socket : StringView();
            relative = move.local;
        }

        if (!target.IsNull()) {
            auto allowed = CanAttach(move.subject, target);
            if (!allowed) {
                return Result<void>::Failure(allowed.Error());
            }

            if (allowed.Value()) {
                return Write(move, target, socket, relative);
            }
        }

        // 떼면 상대 값이 곧 월드 값이다.
        return Write(move, ObjectHandle{}, StringView(), move.world);
    }

    // stored의 저장 때 자리를 부착 사슬의 끝 기준으로 world에, 노드 origin 기준으로 local에 둔다.
    // 사슬이 origin에 닿지 않으면 거짓이고 local은 바꾸지 않는다. socket은 그 값을 준 메시를 알 수
    // 없어 세지 않는다. graph 밖의 부모도 읽지 않는다(그 아래가 사슬의 끝이다).
    Result<bool> StoredWorld(const Placement& stored, uint32 origin, Transform& local,
                             Transform& world) noexcept {
        Array<Placement> chain(allocator_);
        usize originAt = NoDeclaration;
        uint32 parent = stored.parent;
        // 저장된 사슬이 순환이면 노드 수에서 멈춘다.
        while (parent != 0 && (parent & GraphExternalReferenceBit) == 0 &&
               chain.Size() < table_.Size()) {
            if (!gone_[parent - 1] && nodes_[parent - 1].IsNull()) {
                break;
            }

            auto added = chain.TryEmplaceBack(allocator_);
            if (!added) {
                return Result<bool>::Failure(added.Error());
            }

            if (auto read = ReadPlacement(parent - 1, *added.Value()); !read) {
                return Result<bool>::Failure(read.Error());
            }

            if (parent == origin && originAt == NoDeclaration) {
                originAt = chain.Size() - 1;
            }

            parent = parents_[parent - 1];
        }

        Transform parentWorld;
        Transform originWorld;
        for (usize index = chain.Size(); index > 0; --index) {
            parentWorld = Compose(chain[index - 1], parentWorld);
            if (index - 1 == originAt) {
                originWorld = parentWorld;
            }
        }

        world = Compose(stored, parentWorld);
        if (originAt == NoDeclaration) {
            return Result<bool>::Success(false);
        }

        const Transform3d relative =
            world.ToTransform3d().RelativeToDiscardShear(originWorld.ToTransform3d());
        // 절대 성분은 부모를 보지 않으므로 저장된 값이 곧 월드 값이다.
        local =
            Transform(stored.absoluteRotation ? stored.relative.rotation : relative.rotation,
                      stored.absoluteLocation ? stored.relative.translation : relative.translation,
                      stored.absoluteScale ? stored.relative.scale : relative.scale);
        return Result<bool>::Success(true);
    }

    static Transform Compose(const Placement& placement, const Transform& parent) noexcept {
        const Transform3d world = Transform3d::MultiplyDiscardShear(
            placement.relative.ToTransform3d(), parent.ToTransform3d());
        return Transform(placement.absoluteRotation ? placement.relative.rotation : world.rotation,
                         placement.absoluteLocation ? placement.relative.translation
                                                    : world.translation,
                         placement.absoluteScale ? placement.relative.scale : world.scale);
    }

    // child를 parent에 붙일 수 있는지다(순환, Mobility — AttachTo와 같은 규칙).
    Result<bool> CanAttach(ObjectHandle child, ObjectHandle parent) noexcept {
        auto self = transaction_.Get<SceneComponent>(child);
        if (!self) {
            return Result<bool>::Failure(self.Error());
        }

        const bool fixed = self.Value()->mobility_ == ComponentMobility::Static;
        ObjectHandle current = parent;
        for (usize depth = 0; !current.IsNull(); ++depth) {
            if (current == child || depth >= SceneComponent::MaxHierarchyDepth) {
                return Result<bool>::Success(false);
            }

            // graph 밖의 부모는 이미 있는 계층이라 이 graph의 Component를 담지 않는다.
            if (!IsStaged(current)) {
                break;
            }

            auto scene = transaction_.Get<SceneComponent>(current);
            if (!scene) {
                return Result<bool>::Failure(scene.Error());
            }

            if (depth == 0 && fixed && scene.Value()->mobility_ != ComponentMobility::Static) {
                return Result<bool>::Success(false);
            }

            current = scene.Value()->attachParent_.Handle();
        }

        return Result<bool>::Success(true);
    }

    Result<void> Write(const Relocation& move, ObjectHandle parent, StringView socket,
                       const Transform& relative) noexcept {
        auto scene = transaction_.GetForWrite<SceneComponent>(move.subject);
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

        SceneComponent& component = *scene.Value();
        component.attachParent_ = WeakObjectRef<SceneComponent>(parent);
        component.relative_ = relative;
        component.absoluteLocation_ = move.stored.absoluteLocation;
        component.absoluteRotation_ = move.stored.absoluteRotation;
        component.absoluteScale_ = move.stored.absoluteScale;
        return component.attachSocket_.TryAssign(socket);
    }

    // 선언 Component node가 사라진 형제 선언(노드 번호 parent)에 붙어 있었으면 새 클래스가 정한
    // 부착 부모다. 아니거나 정하지 않았으면 null이다.
    Result<ObjectHandle> DeclaredParent(usize node, uint32 parent) noexcept {
        const GraphNodeTableEntry& entry = table_[node];
        if (entry.kind != GraphNodeKindDeclaredSubobject ||
            table_[parent - 1].kind != GraphNodeKindDeclaredSubobject ||
            table_[parent - 1].outer != entry.outer) {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }

        const ObjectHandle owner = nodes_[entry.outer - 1];
        auto type = transaction_.AcquireType(owner);
        if (!type) {
            return Result<ObjectHandle>::Failure(type.Error());
        }

        const usize index = DeclarationIndex(type.Value(), entry.subobject);
        const auto& declared = type.Value().Schema().subobjects;
        if (index == NoDeclaration || declared[index].attachParent < 0) {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }

        return transaction_.DeclaredSubobject(owner,
                                              static_cast<usize>(declared[index].attachParent));
    }

    // node의 저장된 배치다. 살아 있으면 객체에서, 사라졌으면 Record에서 읽는다.
    Result<void> ReadPlacement(usize node, Placement& out) noexcept {
        out.parent = parents_[node];
        if (!gone_[node]) {
            auto scene = transaction_.Get<SceneComponent>(nodes_[node]);
            if (!scene) {
                return Result<void>::Failure(scene.Error());
            }

            const SceneComponent& component = *scene.Value();
            out.relative = component.relative_;
            out.absoluteLocation = component.absoluteLocation_;
            out.absoluteRotation = component.absoluteRotation_;
            out.absoluteScale = component.absoluteScale_;
            return out.socket.TryAssign(component.attachSocket_.View());
        }

        static const Guid relativeTransform = SchemaFieldId<SceneComponent>("relative_");
        static const Guid rotation = SchemaFieldId<Transform>("rotation");
        static const Guid translation = SchemaFieldId<Transform>("translation");
        static const Guid scale = SchemaFieldId<Transform>("scale");
        static const Guid socket = SchemaFieldId<SceneComponent>("attachSocket_");
        static const Guid absoluteLocation = SchemaFieldId<SceneComponent>("absoluteLocation_");
        static const Guid absoluteRotation = SchemaFieldId<SceneComponent>("absoluteRotation_");
        static const Guid absoluteScale = SchemaFieldId<SceneComponent>("absoluteScale_");
        StoredFields fields(allocator_);
        if (auto opened = fields.Open(transaction_.Registry().Types(), table_[node].record);
            !opened) {
            return opened;
        }

        Quatd& q = out.relative.rotation;
        Vec3d& t = out.relative.translation;
        Vec3d& s = out.relative.scale;
        const Guid members[] = {SchemaFieldId<Quatd>("x"), SchemaFieldId<Quatd>("y"),
                                SchemaFieldId<Quatd>("z"), SchemaFieldId<Quatd>("w")};
        const Guid axes[] = {SchemaFieldId<Vec3d>("x"), SchemaFieldId<Vec3d>("y"),
                             SchemaFieldId<Vec3d>("z")};
        double* const quaternion[] = {&q.x, &q.y, &q.z, &q.w};
        double* const moved[] = {&t.x, &t.y, &t.z};
        double* const scaled[] = {&s.x, &s.y, &s.z};
        for (usize index = 0; index < 4; ++index) {
            const Guid path[] = {relativeTransform, rotation, members[index]};
            if (auto read = fields.ReadDouble(path, *quaternion[index]); !read) {
                return read;
            }
        }

        for (usize index = 0; index < 3; ++index) {
            const Guid location[] = {relativeTransform, translation, axes[index]};
            const Guid size[] = {relativeTransform, scale, axes[index]};
            if (auto read = fields.ReadDouble(location, *moved[index]); !read) {
                return read;
            }

            if (auto read = fields.ReadDouble(size, *scaled[index]); !read) {
                return read;
            }
        }

        if (!out.relative.IsValid()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto read = fields.ReadBool(absoluteLocation, out.absoluteLocation); !read) {
            return read;
        }

        if (auto read = fields.ReadBool(absoluteRotation, out.absoluteRotation); !read) {
            return read;
        }

        if (auto read = fields.ReadBool(absoluteScale, out.absoluteScale); !read) {
            return read;
        }

        return fields.ReadText(socket, out.socket);
    }

    // Record 하나와 그 타입의 클래스 기본값에서 필드를 찾는다. 차이 저장이라 Record에 없는 값은
    // 기본값과 같다. 사라진 선언이 준 기본값은 남아 있지 않아 Component 타입의 기본값을 쓴다.
    class StoredFields {
    public:
        explicit StoredFields(Allocator& allocator) noexcept
            : allocator_(allocator), record_(allocator), defaults_(allocator) {
        }

        Result<void> Open(TypeRegistry& types, Span<const uint8> record) noexcept {
            auto header = ReadRecordHeader(record);
            if (!header) {
                return Result<void>::Failure(header.Error());
            }

            // Component 클래스까지 지웠으면 SceneComponent의 기본값이다.
            auto type = types.Acquire(header.Value().schema);
            if (!type || !type.Value().IsNativeA(NativeTypeKey<SceneComponent>())) {
                type = types.Acquire(TypeIdOf<SceneComponent>());
            }

            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            type_ = Move(type.Value());
            auto status = ClassifyClassDefaults(type_, allocator_);
            if (!status) {
                return Result<void>::Failure(status.Error());
            }

            Span<const uint8> defaults;
            if (status.Value().availability == ClassDefaultsAvailability::Present) {
                defaults = status.Value().defaults->Record(ClassDefaultsConfiguration::Editor);
            }

            if (auto opened = defaults_.Open(defaults); !opened) {
                return opened;
            }

            return record_.Open(record);
        }

        // 아래 함수는 값이 없으면 out을 바꾸지 않는다.
        Result<void> ReadDouble(Span<const Guid> path, double& out) noexcept {
            RecordUnit unit;
            bool found = false;
            if (auto read = Find(path, unit, found); !read || !found) {
                return read;
            }

            uint64 bits = 0;
            if (auto read = ReadLittle(unit, WireType::F64, sizeof(bits), bits); !read) {
                return read;
            }

            out = platform::BitCast<double>(bits);
            return Result<void>::Success();
        }

        Result<void> ReadReference(const Guid& field, uint32& out) noexcept {
            RecordUnit unit;
            bool found = false;
            if (auto read = Find(Span<const Guid>(&field, 1), unit, found); !read || !found) {
                return read;
            }

            uint64 bits = 0;
            if (auto read =
                    ReadLittle(unit, static_cast<WireType>(unit.wireType), sizeof(out), bits);
                !read) {
                return read;
            }

            out = static_cast<uint32>(bits);
            return Result<void>::Success();
        }

        Result<void> ReadBool(const Guid& field, bool& out) noexcept {
            RecordUnit unit;
            bool found = false;
            if (auto read = Find(Span<const Guid>(&field, 1), unit, found); !read || !found) {
                return read;
            }

            uint64 bits = 0;
            if (auto read = ReadLittle(unit, WireType::Bool, 1, bits); !read) {
                return read;
            }

            out = bits != 0;
            return Result<void>::Success();
        }

        Result<void> ReadText(const Guid& field, String& out) noexcept {
            RecordUnit unit;
            bool found = false;
            if (auto read = Find(Span<const Guid>(&field, 1), unit, found); !read || !found) {
                return read;
            }

            return out.TryAssign(StringView(reinterpret_cast<const char*>(unit.payload.Data()),
                                            unit.payload.Size()));
        }

    private:
        Result<void> Find(Span<const Guid> path, RecordUnit& unit, bool& found) noexcept {
            if (auto read = record_.Find(path, unit, found); !read || found) {
                return read;
            }

            return defaults_.Find(path, unit, found);
        }

        static Result<void> ReadLittle(const RecordUnit& unit, WireType wire, usize bytes,
                                       uint64& out) noexcept {
            if (unit.wireType != static_cast<uint32>(wire) || unit.payload.Size() != bytes) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            for (usize index = 0; index < bytes; ++index) {
                out |= uint64{unit.payload[index]} << (index * 8);
            }

            return Result<void>::Success();
        }

        Allocator& allocator_;
        TypeLease type_;
        RecordUnitIndex record_;
        RecordUnitIndex defaults_;
    };

    Result<uint32> ReadReference(usize node, const Guid& field) noexcept {
        StoredFields fields(allocator_);
        if (auto opened = fields.Open(transaction_.Registry().Types(), table_[node].record);
            !opened) {
            return Result<uint32>::Failure(opened.Error());
        }

        uint32 token = 0;
        if (auto read = fields.ReadReference(field, token); !read) {
            return Result<uint32>::Failure(read.Error());
        }

        if ((token & GraphExternalReferenceBit) == 0 && token > table_.Size()) {
            return Result<uint32>::Failure(ErrorCode::CorruptData);
        }

        return Result<uint32>::Success(token);
    }

    Result<uint32> StoredRoot(usize actor) noexcept {
        static const Guid rootComponent = SchemaFieldId<Actor>("rootComponent_");
        return ReadReference(actor, rootComponent);
    }

    // 저장된 참조가 사라진 노드를 가리키는지다.
    bool IsGone(uint32 token) const noexcept {
        return token != 0 && (token & GraphExternalReferenceBit) == 0 && gone_[token - 1];
    }

    ObjectHandle HandleOf(uint32 token) const noexcept {
        if ((token & GraphExternalReferenceBit) == 0) {
            return nodes_[token - 1];
        }

        const uint32 slot = token & ~GraphExternalReferenceBit;
        return slot != 0 && slot <= imports_.Size() ? imports_[slot - 1] : ObjectHandle{};
    }

    // object가 이 transaction이 만든 객체인지다. AcquireType은 이미 공개된 객체도 받으므로 쓰지
    // 않는다.
    bool IsStaged(ObjectHandle object) noexcept {
        return transaction_.Get<Object>(object).IsOk();
    }

    Result<bool> IsNative(ObjectHandle object, const void* native) noexcept {
        if (object.IsNull()) {
            return Result<bool>::Success(false);
        }

        auto type = transaction_.AcquireType(object);
        return type ? Result<bool>::Success(type.Value().IsNativeA(native))
                    : Result<bool>::Failure(type.Error());
    }

    static constexpr usize NoDeclaration = NumericLimits<usize>::Max();

    static usize DeclarationIndex(const TypeLease& owner, const Guid& id) noexcept {
        const auto& declared = owner.Schema().subobjects;
        for (usize index = 0; index < declared.Size(); ++index) {
            if (declared[index].id == id) {
                return index;
            }
        }

        return NoDeclaration;
    }

    // 클래스가 root로 표시한 선언의 번호다. 없으면 NoDeclaration이다.
    static usize RootDeclaration(const TypeLease& actor) noexcept {
        const auto& declared = actor.Schema().subobjects;
        for (usize index = 0; index < declared.Size(); ++index) {
            if ((declared[index].flags & static_cast<uint32>(SubobjectFlags::Root)) != 0) {
                return index;
            }
        }

        return NoDeclaration;
    }

    // node가 규칙 1로 사라진 root의 자리를 이어받는 root 선언인지다.
    Result<bool> InheritsRoot(usize node) noexcept {
        const GraphNodeTableEntry& entry = table_[node];
        if (entry.kind != GraphNodeKindDeclaredSubobject || entry.outer == 0) {
            return Result<bool>::Success(false);
        }

        const usize owner = entry.outer - 1;
        auto actor = IsNative(nodes_[owner], NativeTypeKey<Actor>());
        if (!actor || !actor.Value()) {
            return actor;
        }

        auto type = transaction_.AcquireType(nodes_[owner]);
        if (!type) {
            return Result<bool>::Failure(type.Error());
        }

        const usize index = RootDeclaration(type.Value());
        if (index == NoDeclaration ||
            type.Value().Schema().subobjects[index].id != entry.subobject) {
            return Result<bool>::Success(false);
        }

        auto root = StoredRoot(owner);
        return root ? Result<bool>::Success(IsGone(root.Value()))
                    : Result<bool>::Failure(root.Error());
    }

    Allocator& allocator_;
    ConstructionContext& transaction_;
    Span<const ObjectHandle> nodes_;
    Span<const ObjectHandle> imports_;
    Array<ReplacedVanishedRoot>* replaced_ = nullptr;
    Array<GraphNodeTableEntry> table_;
    Array<bool> gone_;
    Array<uint32> parents_;
    Array<Relocation> moves_;
};

} // namespace detail

Result<void> RelocateVanishedComponents(Allocator& allocator, ConstructionContext& transaction,
                                        Span<const uint8> graph, Span<const ObjectHandle> nodes,
                                        Span<const ObjectHandle> imports,
                                        Array<ReplacedVanishedRoot>* replaced) noexcept {
    bool missing = false;
    for (const ObjectHandle node : nodes) {
        missing = missing || node.IsNull();
    }

    if (!missing) {
        return Result<void>::Success();
    }

    return detail::VanishedComponentRelocation(allocator, transaction, nodes, imports, replaced)
        .Run(graph);
}

} // namespace rocks
