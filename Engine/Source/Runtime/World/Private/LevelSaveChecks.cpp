#include "LevelReferenceRows.h"
#include "LevelStreamingChecks.h"

#include <World/Actor.generated.h>
#include <World/ActorReferences.h>
#include <World/Level.generated.h>
#include <World/LevelMembership.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/SoftEntityId.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include <Core/Containers/HashSet.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <stdio.h>

namespace rocks {

namespace {

// 검증 인코딩의 한도다. 저장(LevelAssets LevelBody.h의 MaxLevel* 상수)보다 엄하면 저장할 수 있는
// 레벨을 검증이 막으므로 같은 값을 쓴다(World는 LevelAssets에 의존하지 않아 값을 옮겨 둔다).
constexpr uint32 CheckMaxObjects = 1u << 20;
constexpr uint32 CheckMaxTotalFields = 1u << 24;
constexpr uint32 CheckMaxTotalElements = 1u << 26;
constexpr usize CheckMaxBytes = usize{1} << 30;
constexpr usize CheckMaxValueBytes = usize{256} * 1024 * 1024;

// 텍스트로 쓸 수 없는 경로(Map·Set 항목의 Index 단계)의 맨 위 필드 뒤에 붙이는 표지다.
constexpr StringView UnformattablePathSuffix = "[...]";

// 인코더 hook이 본 집합 밖 참조 하나다. 판정은 저장이 끝난 뒤에 한다(hook 안에서는 Registry를
// 건드리지 않는다 — FieldCodecHooks::AdmitExternalReference 계약).
struct OutsideReference {
    uint32 objectIndex = 0;
    ObjectHandle target;
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    // 그 위치의 유효 플래그다(펼친 노드 참조 행의 editorOnly).
    uint32 effectiveFlags = 0;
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
        reference.effectiveFlags = info.effectiveFlags;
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

// Level 구조 진단 하나를 out에 더한다(fieldPath는 field 또는 "field[index]" — WorldSettings·레벨
// 스크립트 규칙).
Result<void> AddFieldDiagnostic(LevelDiagnosticCode code, ObjectHandle object, ObjectHandle target,
                                const char* field, const usize* index,
                                Array<LevelDiagnostic>& out) noexcept {
    LevelDiagnostic diagnostic(out.GetAllocator());
    diagnostic.code = code;
    diagnostic.object = object;
    diagnostic.target = target;
    char path[48] = {};
    if (index != nullptr) {
        (void)snprintf(path, sizeof(path), "%s[%llu]", field,
                       static_cast<unsigned long long>(*index));
    } else {
        (void)snprintf(path, sizeof(path), "%s", field);
    }

    if (auto named = diagnostic.fieldPath.TryAssign(StringView(path)); !named) {
        return named;
    }

    return out.TryPushBack(Move(diagnostic));
}

// WorldSettings 진단 하나를 out에 더한다(fieldPath는 "actors" 또는 "actors[index]").
Result<void> AddWorldSettingsDiagnostic(LevelDiagnosticCode code, ObjectHandle object,
                                        const usize* index, Array<LevelDiagnostic>& out) noexcept {
    return AddFieldDiagnostic(code, object, ObjectHandle{}, "actors", index, out);
}

// Level actors를 한 번 훑은 결과다(WorldSettings·레벨 스크립트 규칙이 함께 쓴다).
struct LevelActorScan {
    explicit LevelActorScan(Allocator& allocator) noexcept : actors(allocator) {
    }

    Array<ObjectHandle> actors;
    // levelScript 필드 값과 그것이 actors에 있는지다.
    ObjectHandle named;
    bool listed = false;
    // actors의 첫 WorldSettings다(없으면 null).
    ObjectHandle settings;
};

// Level actors를 한 번 훑어(출시 빌드 로드마다 도는 검사라 순회는 하나다) 두 규칙을 본다. 위반을
// out 끝에 담는다.
// - WorldSettings(Docs/Design/WorldSettings 4.2절): WorldSettings 형(파생 포함) Actor가 정확히
//   하나이고 actors 0번이다.
// - LD5(Docs/Design/LevelScript 11.8절): levelScript 필드가 가리키지 않는 레벨 스크립트마다
//   중복이다(필드가 null인데 하나여도 — 4.9절 표).
Result<void> CheckLevelActors(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle level, LevelActorScan& scan,
                              Array<LevelDiagnostic>& out) noexcept {
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        scan.named = owner.Value()->LevelScriptActor();
        if (auto copied = scan.actors.TryAppend(owner.Value()->Actors()); !copied) {
            return copied;
        }
    }

    bool found = false;
    for (usize index = 0; index < scan.actors.Size(); ++index) {
        const ObjectHandle actor = scan.actors[index];
        if (actor.IsNull()) {
            continue;
        }

        const bool named = actor == scan.named;
        scan.listed = scan.listed || named;
        auto type = registry.AcquireType(access, actor);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (type.Value().IsA(ObjectTypeIdOf<WorldSettings>())) {
            const LevelDiagnosticCode code = found ? LevelDiagnosticCode::DuplicateWorldSettings
                                             : index != 0
                                                 ? LevelDiagnosticCode::WorldSettingsNotFirst
                                                 : LevelDiagnosticCode::MissingWorldSettings;
            const bool violation = found || index != 0;
            if (!found) {
                scan.settings = actor;
            }

            found = true;
            if (violation) {
                if (auto added = AddWorldSettingsDiagnostic(code, actor, &index, out); !added) {
                    return added;
                }
            }

            continue;
        }

        if (named || !type.Value().IsA(ObjectTypeIdOf<LevelScript>())) {
            continue;
        }

        if (auto added = AddFieldDiagnostic(LevelDiagnosticCode::DuplicateLevelScript, actor,
                                            ObjectHandle{}, "actors", &index, out);
            !added) {
            return added;
        }
    }

    if (!found) {
        return AddWorldSettingsDiagnostic(LevelDiagnosticCode::MissingWorldSettings, level, nullptr,
                                          out);
    }

    return Result<void>::Success();
}

// 셀 본문의 규칙이다(Docs/Design/WorldStreaming 3.6절): WorldSettings도 레벨 스크립트도 없다.
// 위반을 out 끝에 담는다.
Result<void> CheckCellActors(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle level, Allocator& allocator,
                             Array<LevelDiagnostic>& out) noexcept {
    Array<ObjectHandle> actors(allocator);
    ObjectHandle named;
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        named = owner.Value()->LevelScriptActor();
        if (auto copied = actors.TryAppend(owner.Value()->Actors()); !copied) {
            return copied;
        }
    }

    if (!named.IsNull()) {
        if (auto added = AddFieldDiagnostic(LevelDiagnosticCode::DuplicateLevelScript, level, named,
                                            "levelScript", nullptr, out);
            !added) {
            return added;
        }
    }

    for (usize index = 0; index < actors.Size(); ++index) {
        if (actors[index].IsNull()) {
            continue;
        }

        auto type = registry.AcquireType(access, actors[index]);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (type.Value().IsA(ObjectTypeIdOf<WorldSettings>())) {
            if (auto added = AddWorldSettingsDiagnostic(LevelDiagnosticCode::DuplicateWorldSettings,
                                                        actors[index], &index, out);
                !added) {
                return added;
            }

            continue;
        }

        if (!type.Value().IsA(ObjectTypeIdOf<LevelScript>())) {
            continue;
        }

        if (auto added = AddFieldDiagnostic(LevelDiagnosticCode::DuplicateLevelScript,
                                            actors[index], ObjectHandle{}, "actors", &index, out);
            !added) {
            return added;
        }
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

// 인코더가 본 SoftEntityId 값 하나다(값이 든 노드 순번과 객체 안 경로 — steps의 구간).
struct SoftEntityValue {
    Guid entity;
    uint32 node = 0;
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
};

// 노드를 저장하며 SoftEntityId 값과 그 자리를 모은다(집합 밖 참조는 null로 쓴다 — byte는 버린다).
// 저장 hook에는 객체 순번이 없으므로 노드마다 따로 저장하고 node를 그 순번으로 둔다.
class SoftEntityCollector final : public FieldCodecHooks {
public:
    explicit SoftEntityCollector(Allocator& allocator) noexcept
        : values(allocator), steps(allocator) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame& frame, TypeId type, const void*,
                                         const void* in) noexcept override {
        if (type != GeneratedType<SoftEntityId>::Id()) {
            return Result<const void*>::Success(in);
        }

        const Guid entity = static_cast<const SoftEntityId*>(in)->entity;
        if (entity == Guid{}) {
            return Result<const void*>::Success(in);
        }

        // 프레임 사슬은 안쪽에서 바깥쪽이다. 필드가 있는 프레임만 경로 단계가 되고 컨테이너
        // 프레임의 index가 원소 단계다(Map·Set은 삽입 순번이라 진단이 맨 위 필드로 줄인다).
        const FieldCodecFrame* chain[MaxPropertyPathSteps] = {};
        uint32 depth = 0;
        for (const FieldCodecFrame* at = &frame; at != nullptr; at = at->parent) {
            if (at->field == nullptr) {
                continue;
            }

            if (depth == MaxPropertyPathSteps) {
                // 깊이 한도 밖은 맨 위 필드만 남긴다(진단 경로는 맨 위 필드면 충분하다).
                chain[0] = chain[depth - 1];
                depth = 1;
            }

            chain[depth++] = at;
        }

        SoftEntityValue value;
        value.entity = entity;
        value.node = node;
        value.pathOffset = static_cast<uint32>(steps.Size());
        value.pathCount = depth;
        for (uint32 index = depth; index > 0; --index) {
            const FieldCodecFrame& at = *chain[index - 1];
            PathStep step;
            step.fieldId = at.field->id;
            if (at.index != FieldCodecFrame::NoIndex) {
                step.index = at.index;
                step.selector = PathSelector::Index;
            }

            if (auto pushed = steps.TryPushBack(step); !pushed) {
                return Result<const void*>::Failure(pushed.Error());
            }
        }

        if (auto pushed = values.TryPushBack(value); !pushed) {
            return Result<const void*>::Failure(pushed.Error());
        }

        return Result<const void*>::Success(in);
    }

    Span<const PathStep> PathOf(const SoftEntityValue& value) const noexcept {
        return Span<const PathStep>(steps.Data() + value.pathOffset, value.pathCount);
    }

    Array<SoftEntityValue> values;
    Array<PathStep> steps;
    // 지금 저장하는 노드 순번이다.
    uint32 node = 0;
};

// node를 혼자 저장해 SoftEntityId 값을 모은다. SoftEntityId는 참조를 담지 않아 참조만 저장 모드가
// 건너뛰므로 값까지 저장한다(레벨 스크립트 소속 객체뿐이라 비용이 작다).
Result<void> CollectSoftEntities(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle node, bool cooked, Allocator& allocator,
                                 SoftEntityCollector& collector) noexcept {
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.hooks = &collector;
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

    const ObjectHandle nodes[] = {node};
    auto saved = SaveObjectGraphSet(allocator, registry, access, Span<const ObjectHandle>(nodes, 1),
                                    options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    return Result<void>::Success();
}

// 레벨 스크립트 소속 객체의 SoftEntityId 값은 이 Level Actor의 entity만 가리킨다(Docs/Design/
// LevelScript 11.8절 LD6 — LS2-D1·LS2-D2). 노드는 LD6 소속과 같은 정의(레벨 스크립트와 그 Outer
// 아래 — Component·instanced 하위 객체)를 지점의 구성으로 고른다(저장 불가 클래스·Runtime 출처
// 제외, 쿠킹이면 EditorOnly 클래스 부분 트리와 EditorOnly 필드도 제외). 같은 노드·같은 경로의
// 위반은 하나만 담는다.
Result<void> CheckLevelScriptEntities(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const LevelActorScan& scan, bool cooked, Allocator& allocator,
                                      Array<LevelDiagnostic>& out) noexcept {
    LevelNodes nodes(allocator);
    {
        HashSet<ObjectHandle> seen(allocator);
        if (auto added = AddSubtree(registry, access, scan.named, allocator, nodes, seen); !added) {
            return added;
        }
    }

    const Span<const ObjectHandle> chosen =
        cooked ? nodes.cookedNodes.View() : nodes.editorNodes.View();
    SoftEntityCollector collector(allocator);
    for (usize index = 0; index < chosen.Size(); ++index) {
        collector.node = static_cast<uint32>(index);
        if (auto collected =
                CollectSoftEntities(registry, access, chosen[index], cooked, allocator, collector);
            !collected) {
            return collected;
        }
    }

    if (collector.values.IsEmpty()) {
        return Result<void>::Success();
    }

    // 값 쪽 집합을 만들고 actors를 한 번 훑어 이 Level Actor의 entity를 지운다(집합은 값 수만큼 —
    // 큰 레벨에서도 Actor 수만큼 만들지 않는다). 같은 Level 값은 원래 entityGuid다(WE-D19).
    HashSet<Guid> missing(allocator);
    for (const SoftEntityValue& value : collector.values) {
        if (auto added = missing.Add(value.entity); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const ObjectHandle actor : scan.actors) {
        if (missing.IsEmpty()) {
            return Result<void>::Success();
        }

        if (actor.IsNull()) {
            continue;
        }

        auto borrowed = registry.Resolve<Actor>(access, actor);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        (void)missing.Erase(value.Value()->GetEntityGuid());
    }

    const usize start = out.Size();
    for (const SoftEntityValue& value : collector.values) {
        if (!missing.Contains(value.entity)) {
            continue;
        }

        const ObjectHandle node = chosen[value.node];
        if (auto added = AddDiagnostic(registry, access, LevelDiagnosticCode::CrossLevelReference,
                                       node, ObjectHandle{}, collector.PathOf(value), out);
            !added) {
            return added;
        }

        // 같은 노드·같은 경로(한 원소 안 값 여럿, Map 항목처럼 줄인 경로)는 하나만 둔다.
        const LevelDiagnostic& last = out[out.Size() - 1];
        for (usize index = start; index + 1 < out.Size(); ++index) {
            if (out[index].object == last.object &&
                out[index].fieldPath.View() == last.fieldPath.View()) {
                (void)out.TryPopBack();
                break;
            }
        }
    }

    return Result<void>::Success();
}

// 레벨 스크립트 규칙의 나머지다(Docs/Design/LevelScript 11.8절 — LD5 중복은 CheckLevelActors).
// 필드가 actors 밖이면 LevelScriptNotInLevel만 담고 끝난다(그 레벨 스크립트는 이 Level의 것이
// 아니라 아래 규칙의 대상이 아니다). LD18(레벨 스크립트 Component에 PrimitiveComponent 없음)은 세
// 지점 모두, SoftEntityId(LD6)는 checkEntities일 때 본다. 위반을 out 끝에 담는다.
Result<void> CheckLevelScriptRules(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle level, const LevelActorScan& scan,
                                   bool checkEntities, bool cooked, Allocator& allocator,
                                   Array<LevelDiagnostic>& out) noexcept {
    if (scan.named.IsNull()) {
        return Result<void>::Success();
    }

    if (!scan.listed) {
        return AddFieldDiagnostic(LevelDiagnosticCode::LevelScriptNotInLevel, level, scan.named,
                                  "levelScript", nullptr, out);
    }

    Array<ObjectHandle> components(allocator);
    {
        auto borrowed = registry.Resolve<Actor>(access, scan.named);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto script = borrowed.Value().Get();
        if (!script) {
            return Result<void>::Failure(script.Error());
        }

        if (auto copied = components.TryAppend(script.Value()->Components()); !copied) {
            return copied;
        }
    }

    // LD18: 레벨 스크립트는 충돌체를 갖지 않는다(EditorOnly Component도 — AddComponent 거부와
    // 같다).
    for (usize index = 0; index < components.Size(); ++index) {
        if (components[index].IsNull()) {
            continue;
        }

        auto type = registry.AcquireType(access, components[index]);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(ObjectTypeIdOf<PrimitiveComponent>())) {
            continue;
        }

        if (auto added = AddFieldDiagnostic(LevelDiagnosticCode::LevelScriptCollider, scan.named,
                                            components[index], "components", &index, out);
            !added) {
            return added;
        }
    }

    if (!checkEntities) {
        return Result<void>::Success();
    }

    return CheckLevelScriptEntities(registry, access, scan, cooked, allocator, out);
}

// owner의 path 자리가 펼친 객체 target을 가리킨다는 행을 만들어 rows 끝에 더한다(14.8절 — rows가
// null이면 담을 수 있는지만 본다). 대상에서 Outer를 올라가 첫 Actor까지 이름을 모으고 그 Actor의
// 지역 entityGuid를 쓴다(World::MakeEntityRef(대상, 같은 Level)과 같은 값 — Registry만 본다). Actor
// 아래 경로가 World::MaxEntityRefDepth보다 깊으면 행으로 담을 수 없어 거짓이다.
Result<bool> AddExpandedRow(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle owner, ObjectHandle target, Span<const PathStep> path,
                            uint32 effectiveFlags, Allocator& allocator,
                            Array<LevelExpandedReference>* rows) noexcept {
    if (rows != nullptr && rows->Size() >= MaxLevelExpandedReferences) {
        return Result<bool>::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& storage = rows != nullptr ? rows->GetAllocator() : allocator;
    level_reference_rows::Target described(storage);
    auto addressable = level_reference_rows::DescribeTarget(registry, access, target, described);
    if (!addressable || !addressable.Value() || rows == nullptr) {
        return addressable;
    }

    LevelExpandedReference row(storage);
    row.referrer = WeakObjectRef<Object>(owner);
    row.target = Move(described.id);
    row.editorOnly = described.editorOnly || HasFlag(effectiveFlags, FieldFlags::EditorOnly);
    if (auto saved = level_reference_rows::SavePath(path, row.path); !saved) {
        return Result<bool>::Failure(saved.Error());
    }

    if (auto pushed = rows->TryPushBack(Move(row)); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

// EditorOnly 부분 트리 대상(target이 editorOnly 집합)을 가리키는 참조 하나의 EditorOnly 규칙
// 판정이다: weak는 부착 부모 자리만 EditorOnlyAttachment, 강한 참조는 소유 배열(Level actors·Actor
// components) 자리가 아니면 root 자리 EditorOnlyRoot·그 밖 EditorOnlyStrongReference다. 위반이면
// 참이고 code에 종류를 둔다.
bool JudgeEditorOnlyReference(const OwnershipFields& fields, const OutsideReference& reference,
                              Span<const PathStep> path, LevelDiagnosticCode& code) noexcept {
    const Guid top = path.IsEmpty() ? Guid{} : path[0].fieldId;
    if (reference.weak) {
        // weak는 쿠킹에서 null이 될 뿐이다 — 부착 부모만 위치 기준이 사라진다.
        if (top == fields.attachParent) {
            code = LevelDiagnosticCode::EditorOnlyAttachment;
            return true;
        }

        return false;
    }

    if (top == fields.levelActors || top == fields.actorComponents) {
        return false;
    }

    code = top == fields.actorRoot ? LevelDiagnosticCode::EditorOnlyRoot
                                   : LevelDiagnosticCode::EditorOnlyStrongReference;
    return true;
}

// target이 ChildActorComponent가 만든 자식 Actor나 그 아래 객체인지다.
Result<bool> IsInChildActor(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle target) noexcept {
    auto outermost = registry.GetOutermost(access, target);
    if (!outermost) {
        return Result<bool>::Failure(outermost.Error());
    }

    auto borrowed = registry.Resolve<Actor>(access, outermost.Value());
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto actor = borrowed.Value().Get();
    if (!actor) {
        return Result<bool>::Failure(actor.Error());
    }

    return Result<bool>::Success(actor.Value()->IsChildActor());
}

// 모은 참조를 소속으로 판정해 위반을 더한다. crossLevel이면 LD6을, editorOnlyRules면 EditorOnly
// 규칙을 본다. rows가 있으면 담을 수 있는 자리의 펼친 노드 weak를 행으로 더한다(14.8절).
Result<void> JudgeReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const LevelMembershipMap& membership, const LevelNodes& levelNodes,
                             Span<const ObjectHandle> nodes, const OwnershipFields& fields,
                             const OutsideReferenceCollector& collector, bool crossLevel,
                             bool editorOnlyRules, Array<LevelExpandedReference>* rows,
                             Allocator& allocator, Array<LevelDiagnostic>& out) noexcept {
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

            violated = JudgeEditorOnlyReference(fields, reference, path, code);
            break;
        }
        case LevelMembership::ExpandedPrefab: {
            // 강한 참조는 본문에 둘 수 없다(CrossLevelReference). weak는 경로로 다시 가리킬 수 있는
            // 자리면 펼친 노드 참조 행으로 저장하고(본문 인코더는 그 자리를 0으로 쓴다), 아니면
            // 잃으므로 거부한다(14.8절).
            if (!crossLevel) {
                break;
            }

            if (!reference.weak) {
                violated = true;
                break;
            }

            // 자식 Actor의 ID는 만들 때마다 바뀐다. 행으로 저장하면 다시 열 때 말없이 끊긴다
            // (Docs/Design/EngineRuntime 47.8절).
            auto child = IsInChildActor(registry, access, reference.target);
            if (!child) {
                return Result<void>::Failure(child.Error());
            }

            if (child.Value()) {
                violated = true;
                break;
            }

            // 부착 부모는 World 부착 구조다(편입이 attachParent로 부착을 만든다) — 편입 뒤 값만
            // 되살리면 부착 장부와 어긋나므로 행으로 담지 않는다.
            if (!path.IsEmpty() && path[0].fieldId == fields.attachParent) {
                violated = true;
                code = LevelDiagnosticCode::ExpandedPrefabReference;
                break;
            }

            auto addressable = level_reference_rows::ReadsBackWeak(registry, access, owner, path,
                                                                   reference.target, allocator);
            if (!addressable) {
                return Result<void>::Failure(addressable.Error());
            }

            bool stored = addressable.Value();
            if (stored) {
                auto added = AddExpandedRow(registry, access, owner, reference.target, path,
                                            reference.effectiveFlags, allocator, rows);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                stored = added.Value();
            }

            if (!stored) {
                violated = true;
                code = LevelDiagnosticCode::ExpandedPrefabReference;
            }

            break;
        }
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

// 한 구성으로 훑고 판정한다(rows는 JudgeReferences와 같다).
Result<void> CheckConfiguration(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const LevelMembershipMap& membership, const LevelNodes& levelNodes,
                                const OwnershipFields& fields, bool cooked, bool crossLevel,
                                Array<LevelExpandedReference>* rows, Allocator& allocator,
                                Array<LevelDiagnostic>& out) noexcept {
    const Span<const ObjectHandle> nodes =
        cooked ? levelNodes.cookedNodes.View() : levelNodes.editorNodes.View();
    OutsideReferenceCollector collector(allocator);
    if (auto collected =
            CollectOutsideReferences(registry, access, nodes, cooked, allocator, collector);
        !collected) {
        return collected;
    }

    return JudgeReferences(registry, access, membership, levelNodes, nodes, fields, collector,
                           crossLevel, cooked, rows, allocator, out);
}

} // namespace

Result<void> ValidateLevelForSave(ObjectRegistry& registry, TypeRegistry& types,
                                  const ObjectAccessContext& access, ObjectHandle level,
                                  LevelCheckPoint point, Array<LevelDiagnostic>& out,
                                  Array<LevelExpandedReference>* references) noexcept {
    ObjectAccessScope scope(access);
    Allocator& allocator = out.GetAllocator();
    Array<LevelExpandedReference>* rows =
        point == LevelCheckPoint::EditorSave ? references : nullptr;
    if (rows != nullptr) {
        rows->Clear();
    }

    if (point == LevelCheckPoint::CookedCell) {
        const usize known = out.Size();
        if (auto checked = CheckCellActors(registry, access, level, allocator, out); !checked) {
            return checked;
        }

        return out.Size() == known ? Result<void>::Success()
                                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelMembershipMap membership(allocator);
    if (auto built = membership.Build(registry, access, level); !built) {
        return built;
    }

    // WorldSettings 규칙은 세 지점 모두 본다(Docs/Design/WorldSettings 4.2절).
    const usize before = out.Size();
    // WorldSettings 규칙과 LD5는 actors 한 번 훑기로 본다(세 지점 모두).
    LevelActorScan scan(allocator);
    if (auto checked = CheckLevelActors(registry, access, level, scan, out); !checked) {
        return checked;
    }

    // 레벨 스크립트 규칙의 나머지(Docs/Design/LevelScript 11.8절): LevelScriptNotInLevel·LD18은
    // 세 지점 모두, SoftEntityId(LD6)는 편집기 저장·쿠킹이다(지점의 구성).
    if (auto checked = CheckLevelScriptRules(registry, access, level, scan,
                                             point != LevelCheckPoint::CookedLoad,
                                             point == LevelCheckPoint::Cook, allocator, out);
        !checked) {
        return checked;
    }

    // CookedLoad는 그 밖의 규칙을 보지 않는다(LD5·LD18·WorldSettings만 — 출시 빌드도 끄지 않는다).
    if (point == LevelCheckPoint::CookedLoad) {
        return out.Size() == before ? Result<void>::Success()
                                    : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 켠 스트리밍 설정의 값 규칙이다(Docs/Design/WorldStreaming 2.1절). WorldSettings가 없으면 이미
    // 위반이다.
    if (!scan.settings.IsNull()) {
        if (auto checked =
                detail::CheckWorldStreamingSettings(registry, access, scan.settings, out);
            !checked) {
            return checked;
        }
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

    // 편집기 저장은 EditorOnly 필드까지 저장하므로 LD6을 편집 구성으로 따로 본다. 쿠킹 구성은 두
    // 지점 모두 EditorOnly 규칙을 보고, 쿠킹이면 LD6도 함께 본다(EditorOnly 필드는 쿠킹에 없다).
    if (point == LevelCheckPoint::EditorSave) {
        if (auto checked = CheckConfiguration(registry, access, membership, levelNodes,
                                              fields.Value(), false, true, rows, allocator, out);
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

    if (auto checked =
            CheckConfiguration(registry, access, membership, levelNodes, fields.Value(), true,
                               point == LevelCheckPoint::Cook, nullptr, allocator, out);
        !checked) {
        return checked;
    }

    return out.Size() == before ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ValidateEditorOnlyObjects(ObjectRegistry& registry, TypeRegistry& types,
                                       const ObjectAccessContext& access,
                                       Span<const ObjectHandle> roots,
                                       Array<LevelDiagnostic>& out) noexcept {
    ObjectAccessScope scope(access);
    Allocator& allocator = out.GetAllocator();
    for (const ObjectHandle root : roots) {
        if (root.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto outer = registry.GetOuter(access, root);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        if (!outer.Value().IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    LevelNodes levelNodes(allocator);
    HashSet<ObjectHandle> seen(allocator);
    for (const ObjectHandle root : roots) {
        if (auto added = AddSubtree(registry, access, root, allocator, levelNodes, seen); !added) {
            return added;
        }
    }

    // EditorOnly 부분 트리가 없거나 쿠킹에 남는 노드가 없으면(모두 EditorOnly) 규칙의 대상이
    // 없다.
    if (levelNodes.editorOnly.IsEmpty() || levelNodes.cookedNodes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto fields = FindOwnershipFields(types);
    if (!fields) {
        return Result<void>::Failure(fields.Error());
    }

    const usize before = out.Size();
    OutsideReferenceCollector collector(allocator);
    if (auto collected = CollectOutsideReferences(registry, access, levelNodes.cookedNodes.View(),
                                                  true, allocator, collector);
        !collected) {
        return collected;
    }

    for (const OutsideReference& reference : collector.references) {
        if (!levelNodes.editorOnly.Contains(reference.target)) {
            continue;
        }

        const Span<const PathStep> path = collector.PathOf(reference);
        LevelDiagnosticCode code = LevelDiagnosticCode::EditorOnlyStrongReference;
        if (!JudgeEditorOnlyReference(fields.Value(), reference, path, code)) {
            continue;
        }

        if (auto added =
                AddDiagnostic(registry, access, code, levelNodes.cookedNodes[reference.objectIndex],
                              reference.target, path, out);
            !added) {
            return added;
        }
    }

    return out.Size() == before ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

namespace {

// actor와 그 아래 객체가 actor 밖을 가리키는 참조(쿠킹에 남는 것)를 모은다. nodes는 참조 주체다.
Result<void> CollectActorOutside(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle actor, Allocator& allocator, LevelNodes& nodes,
                                 OutsideReferenceCollector& collector) noexcept {
    auto type = registry.AcquireType(access, actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsA(ObjectTypeIdOf<Actor>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    HashSet<ObjectHandle> seen(allocator);
    if (auto added = AddSubtree(registry, access, actor, allocator, nodes, seen); !added) {
        return added;
    }

    // 쿠킹에서 사라지는 Actor(EditorOnly 클래스·저장하지 않는 객체)는 남기는 참조가 없다.
    return nodes.cookedNodes.IsEmpty()
               ? Result<void>::Success()
               : CollectOutsideReferences(registry, access, nodes.cookedNodes.View(), true,
                                          allocator, collector);
}

// reference가 느슨한 참조인지다: 표시가 있고, 셀 사이 참조 행으로 담아 되쓸 수 있는 자리다(Map·Set
// 항목은 행으로 담을 수 없어 대상과 함께 상주해야 한다).
Result<bool> IsLooseReference(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle owner, const OutsideReference& reference,
                              Span<const PathStep> path, Allocator& allocator) noexcept {
    if (!reference.weak || !HasFlag(reference.effectiveFlags, FieldFlags::LooseReference)) {
        return Result<bool>::Success(false);
    }

    return level_reference_rows::ReadsBackWeak(registry, access, owner, path, reference.target,
                                               allocator);
}

} // namespace

Result<void> CollectActorReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle actor, Array<ObjectHandle>& out,
                                    LooseReferences loose) noexcept {
    ObjectAccessScope scope(access);
    Allocator& allocator = out.GetAllocator();
    LevelNodes nodes(allocator);
    OutsideReferenceCollector collector(allocator);
    if (auto collected = CollectActorOutside(registry, access, actor, allocator, nodes, collector);
        !collected) {
        return collected;
    }

    HashSet<ObjectHandle> known(allocator);
    for (const ObjectHandle earlier : out) {
        if (auto added = known.Add(earlier); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const OutsideReference& reference : collector.references) {
        if (loose == LooseReferences::Skip) {
            auto skipped =
                IsLooseReference(registry, access, nodes.cookedNodes[reference.objectIndex],
                                 reference, collector.PathOf(reference), allocator);
            if (!skipped) {
                return Result<void>::Failure(skipped.Error());
            }

            if (skipped.Value()) {
                continue;
            }
        }

        auto added = known.Add(reference.target);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        if (auto pushed = out.TryPushBack(reference.target); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectLooseReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle actor, Array<LooseActorReference>& out) noexcept {
    ObjectAccessScope scope(access);
    Allocator& allocator = out.GetAllocator();
    LevelNodes nodes(allocator);
    OutsideReferenceCollector collector(allocator);
    if (auto collected = CollectActorOutside(registry, access, actor, allocator, nodes, collector);
        !collected) {
        return collected;
    }

    for (const OutsideReference& reference : collector.references) {
        const ObjectHandle owner = nodes.cookedNodes[reference.objectIndex];
        const Span<const PathStep> path = collector.PathOf(reference);
        auto loose = IsLooseReference(registry, access, owner, reference, path, allocator);
        if (!loose) {
            return Result<void>::Failure(loose.Error());
        }

        if (!loose.Value()) {
            continue;
        }

        LooseActorReference found(allocator);
        found.referrer = owner;
        found.target = reference.target;
        if (auto copied = found.path.TryAppend(path); !copied) {
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(found)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool IsLooseReferenceRow(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const LevelExpandedReference& row) noexcept {
    ObjectAccessScope scope(access);
    PathStep steps[MaxPropertyPathSteps];
    return level_reference_rows::IsLoosePath(
        registry, access, row.referrer.Handle(),
        level_reference_rows::LoadPath(row.path.View(), steps));
}

StringView LevelDiagnosticCodeName(LevelDiagnosticCode code) noexcept {
    switch (code) {
    case LevelDiagnosticCode::CrossLevelReference:
        return "CrossLevelReference";
    case LevelDiagnosticCode::DuplicateLevelScript:
        return "DuplicateLevelScript";
    case LevelDiagnosticCode::LevelScriptNotInLevel:
        return "LevelScriptNotInLevel";
    case LevelDiagnosticCode::EditorOnlyAttachment:
        return "EditorOnlyAttachment";
    case LevelDiagnosticCode::EditorOnlyRoot:
        return "EditorOnlyRoot";
    case LevelDiagnosticCode::EditorOnlyStrongReference:
        return "EditorOnlyStrongReference";
    case LevelDiagnosticCode::ExpandedPrefabReference:
        return "ExpandedPrefabReference";
    case LevelDiagnosticCode::MissingWorldSettings:
        return "MissingWorldSettings";
    case LevelDiagnosticCode::DuplicateWorldSettings:
        return "DuplicateWorldSettings";
    case LevelDiagnosticCode::WorldSettingsNotFirst:
        return "WorldSettingsNotFirst";
    case LevelDiagnosticCode::LevelScriptCollider:
        return "LevelScriptCollider";
    case LevelDiagnosticCode::InvalidStreamingSettings:
        return "InvalidStreamingSettings";
    }

    return "Unknown";
}

} // namespace rocks
