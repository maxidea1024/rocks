#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelMembership.h>
#include <World/LevelSaveChecks.h>
#include <World/SceneComponent.generated.h>

#include <Core/Containers/HashSet.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks {

namespace {

// 검증 인코딩의 한도다. 저장(LevelAssets LevelBody.h의 MaxLevel* 상수)보다 엄하면 저장할 수 있는
// 레벨을 검증이 막으므로 같은 값을 쓴다(World는 LevelAssets에 의존하지 않아 값을 옮겨 둔다).
constexpr uint32 CheckMaxObjects = 1u << 20;
constexpr uint32 CheckMaxTotalFields = 1u << 24;
constexpr uint32 CheckMaxTotalElements = 1u << 26;
constexpr usize CheckMaxBytes = usize{1} << 30;
constexpr usize CheckMaxValueBytes = usize{64} * 1024 * 1024;

// 텍스트로 쓸 수 없는 경로(Map·Set 항목의 Index 단계)의 맨 위 필드 뒤에 붙이는 표지다.
constexpr StringView UnformattablePathSuffix = "[...]";

// 인코더 hook이 본 집합 밖 참조 하나다. 판정은 저장이 끝난 뒤에 한다(hook 안에서는 Registry를
// 건드리지 않는다 — FieldCodecHooks::AdmitExternalReference 계약).
struct OutsideReference {
    uint32 objectIndex = 0;
    ObjectHandle target;
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    bool weak = false;
};

// 집합 밖 참조를 모두 null로 쓰게 하고(저장은 끝까지 돈다) 위치를 모은다.
class OutsideReferenceCollector final : public FieldCodecHooks {
public:
    explicit OutsideReferenceCollector(Allocator& allocator) noexcept
        : references(allocator), steps(allocator) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        OutsideReference reference;
        reference.objectIndex = info.objectIndex;
        reference.target = info.target;
        reference.pathOffset = static_cast<uint32>(steps.Size());
        reference.pathCount = static_cast<uint32>(info.path.Size());
        reference.weak = info.weak;
        if (auto copied = steps.TryAppend(info.path); !copied) {
            return Result<ExternalAdmission>::Failure(copied.Error());
        }

        if (auto pushed = references.TryPushBack(reference); !pushed) {
            return Result<ExternalAdmission>::Failure(pushed.Error());
        }

        return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
    }

    Span<const PathStep> PathOf(const OutsideReference& reference) const noexcept {
        return Span<const PathStep>(steps.Data() + reference.pathOffset, reference.pathCount);
    }

    Array<OutsideReference> references;
    Array<PathStep> steps;
};

// 소유 배열·root·부착 필드의 ID다(경로 첫 단계와 비교한다).
struct OwnershipFields {
    Guid levelActors;
    Guid actorComponents;
    Guid actorRoot;
    Guid attachParent;
};

Result<Guid> TopFieldId(TypeRegistry& types, TypeId type, StringView name) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return Result<Guid>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), name, path); !parsed) {
        return Result<Guid>::Failure(parsed.Error());
    }

    return Result<Guid>::Success(path.steps[0].fieldId);
}

Result<OwnershipFields> FindOwnershipFields(TypeRegistry& types) noexcept {
    OwnershipFields fields;
    struct Entry {
        TypeId type;
        StringView name;
        Guid* out;
    };
    const Entry entries[] = {
        {ObjectTypeIdOf<Level>(), "actors", &fields.levelActors},
        {ObjectTypeIdOf<Actor>(), "components", &fields.actorComponents},
        {ObjectTypeIdOf<Actor>(), "rootComponent", &fields.actorRoot},
        {ObjectTypeIdOf<SceneComponent>(), "attachParent", &fields.attachParent},
    };
    for (const Entry& entry : entries) {
        auto id = TopFieldId(types, entry.type, entry.name);
        if (!id) {
            return Result<OwnershipFields>::Failure(id.Error());
        }

        *entry.out = id.Value();
    }

    return Result<OwnershipFields>::Success(fields);
}

// 소속 객체와 구성별 노드 집합이다.
struct LevelNodes {
    explicit LevelNodes(Allocator& allocator) noexcept
        : editorNodes(allocator), cookedNodes(allocator), editorOnly(allocator) {
    }

    // 편집 구성 노드(저장 불가 클래스 부분 트리 제외)다.
    Array<ObjectHandle> editorNodes;
    // 쿠킹 구성 노드(그 위에 EditorOnly 클래스 부분 트리도 제외)다.
    Array<ObjectHandle> cookedNodes;
    // 쿠킹에서 빠지는 소속 객체(EditorOnly 클래스와 그 아래)다.
    HashSet<ObjectHandle> editorOnly;
};

// handle과 그 Inner를 Outer가 앞서는 순서로 nodes에 더한다. 저장 불가 클래스와 그 아래는 빼고,
// EditorOnly 클래스와 그 아래는 쿠킹 집합에서 빼 editorOnly에 기록한다.
Result<void> AddSubtree(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle top, Allocator& allocator, LevelNodes& nodes,
                        HashSet<ObjectHandle>& seen) noexcept {
    Array<ObjectHandle> subtree(allocator);
    if (auto pushed = subtree.TryPushBack(top); !pushed) {
        return pushed;
    }

    if (auto collected = registry.CollectInners(access, top, InnerOrder::DepthFirst, subtree);
        !collected) {
        return collected;
    }

    HashSet<ObjectHandle> unsaveable(allocator);
    for (const ObjectHandle object : subtree) {
        auto added = seen.Add(object);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        // Level 목록에 같은 Actor가 두 번 있어도 노드는 하나다.
        if (added.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        auto type = registry.AcquireType(access, object);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        bool underUnsaveable = false;
        bool underEditorOnly = false;
        if (object != top) {
            auto outer = registry.GetOuter(access, object);
            if (!outer) {
                return Result<void>::Failure(outer.Error());
            }

            underUnsaveable = unsaveable.Contains(outer.Value());
            underEditorOnly = nodes.editorOnly.Contains(outer.Value());
        }

        // 저장 불가 클래스·Runtime 출처(게임 실행 중 만든 Actor·component — Docs/Design/Prefab
        // 14.4절)와 그 아래를 뺀다.
        bool excluded = underUnsaveable;
        if (!excluded) {
            auto unsaveableObject = IsUnsaveableObject(registry, access, object, type.Value());
            if (!unsaveableObject) {
                return Result<void>::Failure(unsaveableObject.Error());
            }

            excluded = unsaveableObject.Value();
        }

        if (excluded) {
            if (auto marked = unsaveable.Add(object); !marked) {
                return Result<void>::Failure(marked.Error());
            }

            continue;
        }

        if (auto pushed = nodes.editorNodes.TryPushBack(object); !pushed) {
            return pushed;
        }

        if (underEditorOnly || HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly)) {
            if (auto marked = nodes.editorOnly.Add(object); !marked) {
                return Result<void>::Failure(marked.Error());
            }

            continue;
        }

        if (auto pushed = nodes.cookedNodes.TryPushBack(object); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectLevelNodes(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle level, Allocator& allocator,
                               LevelNodes& nodes) noexcept {
    Array<ObjectHandle> actors(allocator);
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (auto copied = actors.TryAppend(owner.Value()->Actors()); !copied) {
            return copied;
        }
    }

    HashSet<ObjectHandle> seen(allocator);
    if (auto added = AddSubtree(registry, access, level, allocator, nodes, seen); !added) {
        return added;
    }

    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        if (auto added = AddSubtree(registry, access, actor, allocator, nodes, seen); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 한 구성으로 참조만 저장해 집합 밖 참조를 모은다(byte를 만들지 않는다).
Result<void> CollectOutsideReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      Span<const ObjectHandle> nodes, bool cooked,
                                      Allocator& allocator,
                                      OutsideReferenceCollector& collector) noexcept {
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.hooks = &collector;
    // 참조만 본다(LevelPackage 02 2.6절 LP3f — 참조를 담을 수 없는 필드는 encode하지 않는다).
    options.referencesOnly = true;
    options.limits.maxObjects = CheckMaxObjects;
    options.limits.maxExternalReferences = 0;
    options.limits.maxTotalFields = CheckMaxTotalFields;
    options.limits.maxTotalElements = CheckMaxTotalElements;
    options.limits.maxBytes = CheckMaxBytes;
    options.limits.maxValueBytes = CheckMaxValueBytes;
    options.limits.maxWork =
        8 * (uint64{CheckMaxTotalFields} + uint64{CheckMaxTotalElements} + uint64{CheckMaxBytes});
    options.limits.maxMigrationBytes = CheckMaxValueBytes;
    if (cooked) {
        options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    }

    auto saved = SaveObjectGraphSet(allocator, registry, access, nodes, options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    return Result<void>::Success();
}

// 진단 하나를 out에 더한다. 경로를 텍스트로 쓸 수 없으면 맨 위 필드 이름 뒤에 표지를 붙인다.
Result<void> AddDiagnostic(ObjectRegistry& registry, const ObjectAccessContext& access,
                           LevelDiagnosticCode code, ObjectHandle object, ObjectHandle target,
                           Span<const PathStep> path, Array<LevelDiagnostic>& out) noexcept {
    LevelDiagnostic diagnostic(out.GetAllocator());
    diagnostic.code = code;
    diagnostic.object = object;
    diagnostic.target = target;
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!path.IsEmpty()) {
        auto formatted = FormatPropertyPath(type.Value(), PropertyPath{path}, diagnostic.fieldPath);
        if (!formatted) {
            if (formatted.Error() == ErrorCode::OutOfMemory) {
                return formatted;
            }

            // 인코더는 Map·Set 항목도 Index 단계로 적는데 경로 텍스트는 Map·Set에 index를 받지
            // 않는다 (TypeMismatch). 맨 위 필드만 원소 단계 없이 다시 쓴다.
            PathStep top0;
            top0.fieldId = path[0].fieldId;
            auto top = FormatPropertyPath(
                type.Value(), PropertyPath{Span<const PathStep>(&top0, 1)}, diagnostic.fieldPath);
            if (!top) {
                return top;
            }

            if (auto appended = diagnostic.fieldPath.TryAppend(UnformattablePathSuffix);
                !appended) {
                return appended;
            }
        }
    }

    if (auto pushed = out.TryPushBack(Move(diagnostic)); !pushed) {
        return pushed;
    }

    return Result<void>::Success();
}

// 모은 참조를 소속으로 판정해 위반을 더한다. crossLevel이면 LD6을, editorOnlyRules면 EditorOnly
// 규칙을 본다.
Result<void> JudgeReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const LevelMembershipMap& membership, const LevelNodes& levelNodes,
                             Span<const ObjectHandle> nodes, const OwnershipFields& fields,
                             const OutsideReferenceCollector& collector, bool crossLevel,
                             bool editorOnlyRules, Array<LevelDiagnostic>& out) noexcept {
    for (const OutsideReference& reference : collector.references) {
        const ObjectHandle owner = nodes[reference.objectIndex];
        const Span<const PathStep> path = collector.PathOf(reference);
        auto kind = membership.Classify(registry, access, reference.target);
        if (!kind) {
            return Result<void>::Failure(kind.Error());
        }

        bool violated = false;
        LevelDiagnosticCode code = LevelDiagnosticCode::CrossLevelReference;
        switch (kind.Value()) {
        case LevelMembership::Member: {
            // 소속인데 집합 밖이면 EditorOnly 부분 트리(쿠킹 구성)다. 저장 불가 클래스 대상은
            // 인코더가 hook 전에 null로 쓴다.
            if (!editorOnlyRules || !levelNodes.editorOnly.Contains(reference.target)) {
                break;
            }

            const Guid top = path.IsEmpty() ? Guid{} : path[0].fieldId;
            if (reference.weak) {
                // weak는 쿠킹에서 null이 될 뿐이다 — 부착 부모만 위치 기준이 사라진다.
                if (top == fields.attachParent) {
                    violated = true;
                    code = LevelDiagnosticCode::EditorOnlyAttachment;
                }

                break;
            }

            if (top == fields.levelActors || top == fields.actorComponents) {
                break;
            }

            violated = true;
            code = top == fields.actorRoot ? LevelDiagnosticCode::EditorOnlyRoot
                                           : LevelDiagnosticCode::EditorOnlyStrongReference;
            break;
        }
        case LevelMembership::ExpandedPrefab:
            // 강한 참조는 본문에 둘 수 없다. weak는 배치 참조 행(Prefab D22 — PF5f)으로 갈 몫이지만
            // 행이 생기기 전에는 본문 인코더가 0으로 써 잃으므로 거부한다(14.7절 PF5e2).
            violated = crossLevel;
            if (reference.weak) {
                code = LevelDiagnosticCode::ExpandedPrefabReference;
            }

            break;
        case LevelMembership::OtherLevel:
        case LevelMembership::OutsideWorld:
            violated = crossLevel;
            break;
        }

        if (!violated) {
            continue;
        }

        if (auto added = AddDiagnostic(registry, access, code, owner, reference.target, path, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 한 구성으로 훑고 판정한다.
Result<void> CheckConfiguration(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const LevelMembershipMap& membership, const LevelNodes& levelNodes,
                                const OwnershipFields& fields, bool cooked, bool crossLevel,
                                Allocator& allocator, Array<LevelDiagnostic>& out) noexcept {
    const Span<const ObjectHandle> nodes =
        cooked ? levelNodes.cookedNodes.View() : levelNodes.editorNodes.View();
    OutsideReferenceCollector collector(allocator);
    if (auto collected =
            CollectOutsideReferences(registry, access, nodes, cooked, allocator, collector);
        !collected) {
        return collected;
    }

    return JudgeReferences(registry, access, membership, levelNodes, nodes, fields, collector,
                           crossLevel, cooked, out);
}

} // namespace

Result<void> ValidateLevelForSave(ObjectRegistry& registry, TypeRegistry& types,
                                  const ObjectAccessContext& access, ObjectHandle level,
                                  LevelCheckPoint point, Array<LevelDiagnostic>& out) noexcept {
    ObjectAccessScope scope(access);
    Allocator& allocator = out.GetAllocator();
    LevelMembershipMap membership(allocator);
    if (auto built = membership.Build(registry, access, level); !built) {
        return built;
    }

    // CookedLoad는 LD5만 본다(levelScript 필드가 생기는 LevelScript 단계에서 넣는다).
    if (point == LevelCheckPoint::CookedLoad) {
        return Result<void>::Success();
    }

    auto fields = FindOwnershipFields(types);
    if (!fields) {
        return Result<void>::Failure(fields.Error());
    }

    LevelNodes levelNodes(allocator);
    if (auto collected = CollectLevelNodes(registry, access, level, allocator, levelNodes);
        !collected) {
        return collected;
    }

    const usize before = out.Size();
    // 편집기 저장은 EditorOnly 필드까지 저장하므로 LD6을 편집 구성으로 따로 본다. 쿠킹 구성은 두
    // 지점 모두 EditorOnly 규칙을 보고, 쿠킹이면 LD6도 함께 본다(EditorOnly 필드는 쿠킹에 없다).
    if (point == LevelCheckPoint::EditorSave) {
        if (auto checked = CheckConfiguration(registry, access, membership, levelNodes,
                                              fields.Value(), false, true, allocator, out);
            !checked) {
            return checked;
        }

        // EditorOnly 소속 객체가 없으면 쿠킹 구성 훑기가 찾을 것이 없다(EditorOnly 규칙의 대상이
        // 없다) — 큰 레벨 편집기 저장 비용을 반으로 줄인다(LevelBench 1M — 02장 2.6절).
        if (levelNodes.editorOnly.IsEmpty()) {
            return out.Size() == before ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto checked = CheckConfiguration(registry, access, membership, levelNodes, fields.Value(),
                                          true, point == LevelCheckPoint::Cook, allocator, out);
        !checked) {
        return checked;
    }

    return out.Size() == before ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

StringView LevelDiagnosticCodeName(LevelDiagnosticCode code) noexcept {
    switch (code) {
    case LevelDiagnosticCode::CrossLevelReference:
        return "CrossLevelReference";
    case LevelDiagnosticCode::DuplicateLevelScript:
        return "DuplicateLevelScript";
    case LevelDiagnosticCode::LevelScriptNotInLevel:
        return "LevelScriptNotInLevel";
    case LevelDiagnosticCode::PlacementReferenceRowInvalid:
        return "PlacementReferenceRowInvalid";
    case LevelDiagnosticCode::EditorOnlyAttachment:
        return "EditorOnlyAttachment";
    case LevelDiagnosticCode::EditorOnlyRoot:
        return "EditorOnlyRoot";
    case LevelDiagnosticCode::EditorOnlyStrongReference:
        return "EditorOnlyStrongReference";
    case LevelDiagnosticCode::ExpandedPrefabReference:
        return "ExpandedPrefabReference";
    }

    return "Unknown";
}

} // namespace rocks
