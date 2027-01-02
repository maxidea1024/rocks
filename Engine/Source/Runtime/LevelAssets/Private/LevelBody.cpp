#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <LevelAssets/LevelBody.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelTransformSaveSwap.h>
#include <World/SoftEntityId.generated.h>
#include <World/VanishedComponents.h>

// 레벨 본문의 레벨 전용 부분이다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.5절,
// 03-SaveLoad.ko.md 3.1절 — 공용 부분은 WorldBody 모듈).
namespace rocks {

namespace {

// Guid 정렬 키(high, low)다.
bool BodyGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 레벨 인코딩의 호출자 hook이다: SoftEntityId 값의 entity를 모은다(저장은 값을 바꾸지 않는다).
class LevelEntityHooks final : public FieldCodecHooks {
public:
    explicit LevelEntityHooks(Allocator& allocator) noexcept : entities_(allocator) {
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame&, TypeId type, const void*,
                                         const void* in) noexcept override {
        if (type == GeneratedType<SoftEntityId>::Id()) {
            const Guid entity = static_cast<const SoftEntityId*>(in)->entity;
            if (!(entity == Guid{})) {
                if (auto pushed = entities_.TryPushBack(entity); !pushed) {
                    return Result<const void*>::Failure(pushed.Error());
                }
            }
        }

        return Result<const void*>::Success(in);
    }

    // 모은 entity다(본문 밖 강한 참조는 Include가 끌어오므로 Admit hook은 부르지 않는다 — 기본
    // Reject와 같다).
    Array<Guid>& Entities() noexcept {
        return entities_;
    }

private:
    Array<Guid> entities_;
};

// 사라진 선언 Component의 자리를 옮긴 뒤 호출자의 prepare를 부른다.
struct RelocatingPrepare {
    WorldBodyStage& stage;
    Allocator& allocator;
    WorldBodyPrepare inner;
};

Result<void> RelocateAndPrepare(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                                void* user) noexcept {
    const RelocatingPrepare& relocating = *static_cast<const RelocatingPrepare*>(user);
    if (auto moved = RelocateVanishedComponents(relocating.allocator, transaction,
                                                relocating.stage.Bytes(), nodes);
        !moved) {
        return moved;
    }

    return relocating.inner.prepare != nullptr
               ? relocating.inner.prepare(transaction, nodes, relocating.inner.user)
               : Result<void>::Success();
}

} // namespace

ObjectGraphLimits MakeLevelGraphLimits() noexcept {
    ObjectGraphLimits limits;
    limits.maxObjects = MaxLevelObjects;
    limits.maxExternalReferences = 0;
    limits.maxTotalFields = MaxLevelTotalFields;
    limits.maxTotalElements = MaxLevelTotalElements;
    limits.maxBytes = MaxLevelBodyBytes;
    limits.maxValueBytes = MaxLevelValueBytes;
    limits.maxWork = 8 * (uint64{MaxLevelTotalFields} + uint64{MaxLevelTotalElements} +
                          uint64{MaxLevelBodyBytes});
    limits.maxMigrationBytes = MaxLevelValueBytes;
    return limits;
}

Result<void> DescribeLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                               const ObjectAccessContext& access, Span<const uint8> bytes,
                               ClassDefaultsConfiguration configuration,
                               WorldBodyDescription& out) noexcept {
    return DescribeWorldBody(allocator, registry, types, access, bytes, configuration,
                             MakeLevelGraphLimits(), out);
}

Result<void> EncodeLevelBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                             const ObjectAccessContext& access, ObjectHandle level,
                             LevelSaveConfig config, LevelBodyEncodeResult& out,
                             WorldBodyRewrite rewrite, Array<LevelExpandedReference>* references,
                             StringView profileId, bool packStructArrays) noexcept {
    out.bytes.Clear();
    out.softUses.Clear();
    out.classUses.Clear();
    out.crossLevelEntities.Clear();
    out.nodes.Clear();
    out.actorCount = 0;
    const bool cooked = config == LevelSaveConfig::Cooked;

    // 이 본문 Actor의 entityGuid(같은 Level 값 — WE-D19)와 Actor 수. 펼친 Actor(spawnedActors)의
    // 지역 entityGuid와 저장하는 행의 대상 entity도 같은 Level 값이다(Prefab 14.8절).
    Array<Guid> own(allocator);
    {
        auto borrowed = objects.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const Span<const ObjectHandle> actors = value.Value()->Actors();
        const Span<const ObjectHandle> spawned = value.Value()->SpawnedActors();
        const Span<const LevelExpandedReference> rows =
            references != nullptr ? references->View() : value.Value()->ExpandedReferences();
        if (auto reserved = own.TryReserve(actors.Size() + spawned.Size() + rows.Size());
            !reserved) {
            return reserved;
        }

        for (const ObjectHandle actor : actors) {
            if (actor.IsNull()) {
                continue;
            }

            auto owner = objects.Resolve<Actor>(access, actor);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            auto pointer = owner.Value().Get();
            if (!pointer) {
                return Result<void>::Failure(pointer.Error());
            }

            (void)own.TryPushBack(pointer.Value()->GetEntityGuid());
            ++out.actorCount;
        }

        for (const ObjectHandle actor : spawned) {
            if (actor.IsNull()) {
                continue;
            }

            auto owner = objects.Resolve<Actor>(access, actor);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            auto pointer = owner.Value().Get();
            if (!pointer) {
                return Result<void>::Failure(pointer.Error());
            }

#if ROCKS_WITH_EDITOR_DATA
            // 끌어 놓기의 미리보기는 레벨의 것이 아니다(RocksStrata 42.10절 6).
            if (pointer.Value()->IsEditorPreview()) {
                continue;
            }
#endif

            // 편입한 레벨에 펼친 Actor가 있으면 그것을 가리키는 참조 행이 있어야 한다.
            if (value.Value()->IsAdopted() && references == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            (void)own.TryPushBack(pointer.Value()->GetEntityGuid());
        }

        for (const LevelExpandedReference& row : rows) {
            if (!row.target.IsNull()) {
                (void)own.TryPushBack(row.target.entity);
            }
        }
    }

    // 저장 검증이 만든 행을 인코딩 동안 Level 필드에 넣는다(끝나면 — 실패 포함 — 되돌린다).
    LevelExpandedReferenceSwap swap;
    if (references != nullptr) {
        if (auto begun = swap.Begin(objects, access, level, *references); !begun) {
            return begun;
        }
    }

    // 옮긴 World Level이면 인코딩 동안 상대 Transform을 레벨 좌표로 둔다(Prefab 16.42절 T5 — 끝나면
    // 실패 포함 되돌린다).
    LevelTransformSaveSwap transformSwap(allocator);
    if (auto begun = transformSwap.Begin(objects, access, level); !begun) {
        return begun;
    }

    LevelEntityHooks hooks(allocator);
    WorldBodyEncodeOptions options;
    options.configuration =
        cooked ? ClassDefaultsConfiguration::Cooked : ClassDefaultsConfiguration::Editor;
    options.limits = MakeLevelGraphLimits();
    options.nodes = WorldBodyNodePolicy::Include;
    if (cooked) {
        options.unsaveableTypeFlags = static_cast<uint32>(TypeFlags::EditorOnly);
    }

    options.rewrite = rewrite;
    options.hooks = &hooks;
    options.profileId = profileId;
    options.packStructArrays = packStructArrays;
    WorldBodyEncodeResult encoded(allocator);
    const ObjectHandle roots[] = {level};
    if (auto made = EncodeWorldBody(allocator, objects, types, access, roots, options, encoded);
        !made) {
        return made;
    }

    out.bytes = Move(encoded.bytes);
    out.description = Move(encoded.description);
    out.softUses = Move(encoded.softUses);
    out.classUses = Move(encoded.classUses);
    out.nodes = Move(encoded.nodes);

    // 다른 Level 값의 entity(이 본문 Actor의 원래 값이 아닌 것).
    algo::Sort(own.View(), &BodyGuidLess);
    Array<Guid>& entities = hooks.Entities();
    algo::Sort(entities.View(), &BodyGuidLess);
    for (const Guid& entity : entities) {
        usize low = 0;
        usize high = own.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (BodyGuidLess(own[middle], entity)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        const bool sameLevel = low < own.Size() && own[low] == entity;
        const bool repeated = !out.crossLevelEntities.IsEmpty() &&
                              out.crossLevelEntities[out.crossLevelEntities.Size() - 1] == entity;
        if (sameLevel || repeated) {
            continue;
        }

        if (auto pushed = out.crossLevelEntities.TryPushBack(entity); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<WorldBodyStage>>
BeginLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
               const ObjectAccessContext& access, Span<const uint8> bytes,
               const WorldBodyTables& tables, const WorldBodyLoadOptions& options) noexcept {
    WorldBodyLoadOptions level = options;
    level.limits = MakeLevelGraphLimits();
    level.label = "Level body";
    return BeginWorldBody(allocator, registry, types, access, bytes, tables, level);
}

Result<RootRef<Object>> CommitLevelBody(WorldBodyStage& stage, ConstructionContext& transaction,
                                        const WorldBodyPrepare& prepare) noexcept {
    const uint32 roots[] = {0};
    RootRef<Object> held[1];
    RelocatingPrepare relocating{stage, stage.GetAllocator(), prepare};
    WorldBodyPrepare used = prepare;
    if (!stage.VanishedNodes().IsEmpty()) {
        used = WorldBodyPrepare{&RelocateAndPrepare, &relocating};
    }

    if (auto committed = CommitWorldBody(stage, transaction, roots, held, used); !committed) {
        return Result<RootRef<Object>>::Failure(committed.Error());
    }

    return Result<RootRef<Object>>::Success(Move(held[0]));
}

} // namespace rocks
