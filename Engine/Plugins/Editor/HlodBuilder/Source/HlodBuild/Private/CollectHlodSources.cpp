#include <HlodBuild/CollectHlodSources.h>

#include "HlodBuildLog.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <HlodBuildInterface/HlodSourceConverter.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

namespace {

// 조건을 통과한 Component 하나다.
struct Candidate {
    explicit Candidate(Allocator& allocator) noexcept : name(allocator) {
    }

    uint32 cell = 0;
    Guid actor;
    String name;
    ObjectHandle component;
    TypeId type;
    HlodBatching batching = HlodBatching::None;
    AssetId layer;
    HlodSourceConverter* converter = nullptr;
};

bool CandidateLess(const Candidate& left, const Candidate& right) noexcept {
    if (left.cell != right.cell) {
        return left.cell < right.cell;
    }

    if (!(left.actor == right.actor)) {
        return GuidLess(left.actor, right.actor);
    }

    return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
}

// 모으는 동안 쓰는 변환이다. 처음 쓸 때 Begin을 부르고 끝나면 모두 End를 부른다.
class ActiveConverters final {
public:
    ActiveConverters(Allocator& allocator, const HlodSourceContext& context) noexcept
        : context_(context), active_(allocator) {
    }

    ~ActiveConverters() noexcept {
        for (HlodSourceConverter* converter : active_) {
            converter->End();
        }
    }

    ActiveConverters(const ActiveConverters&) = delete;
    ActiveConverters& operator=(const ActiveConverters&) = delete;

    Result<void> Use(HlodSourceConverter& converter) noexcept {
        for (const HlodSourceConverter* active : active_) {
            if (active == &converter) {
                return Result<void>::Success();
            }
        }

        // Begin이 성공한 뒤 자리가 없어 End를 놓치지 않게 먼저 잡는다.
        if (auto reserved = active_.TryReserve(active_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto begun = converter.Begin(context_); !begun) {
            return begun;
        }

        return active_.TryPushBack(&converter);
    }

private:
    const HlodSourceContext& context_;
    Array<HlodSourceConverter*> active_;
};

class Collector final {
public:
    Collector(const HlodSourceContext& context, Span<const HlodLevelScope> scopes,
              const LevelStreamingOwners& owners, const HlodSourceTable& table,
              HlodCollectedSources& out) noexcept
        : context_(context), scopes_(scopes), owners_(owners), table_(table), out_(out),
          candidates_(context.allocator), seenActors_(context.allocator),
          seenPlacements_(context.allocator) {
    }

    Result<void> Run() noexcept {
        World& world = context_.world;
        auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
            defaultLayer_ = settings.streaming.defaultHlodLayer.asset;
        });
        if (!read) {
            return read;
        }

        Array<ObjectHandle> actors(context_.allocator);
        Result<void> listed = Result<void>::Success();
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (listed) {
                listed = actors.TryPushBack(actor);
            }
        });
        if (!listed) {
            return listed;
        }

        for (const ObjectHandle actor : actors) {
            if (auto added = AddActor(actor); !added) {
                return added;
            }
        }

        if (auto checked = CheckOwners(); !checked) {
            return checked;
        }

        algo::Sort(candidates_.View(), &CandidateLess);
        return Convert();
    }

private:
    const HlodLevelScope* ScopeOf(ObjectHandle level) const noexcept {
        for (const HlodLevelScope& scope : scopes_) {
            if (scope.level == level) {
                return &scope;
            }
        }

        return nullptr;
    }

    // actor가 든 셀이다. 셀에 들지 않으면 null이다. 배치가 펼친 Actor는 배치를 따라간다.
    Result<const uint32*> CellOf(ObjectHandle actor, ObjectHandle level) noexcept {
        using Out = Result<const uint32*>;
        World& world = context_.world;
        const LevelPlacementMember member = world.GetPlacementMember(actor);
        const bool placed = !(member.instance == Guid{});
        Guid key = placed ? member.instance : world.GetEntityId(actor);
        if (placed) {
            auto instance = world.GetLevelInstanceGuid(level);
            if (!instance) {
                return Out::Failure(instance.Error());
            }

            if (!(instance.Value() == Guid{})) {
                key = DeriveGuid(World::LevelInstanceEntityDomain, instance.Value(), key);
            }
        }

        const uint32* cell = placed ? owners_.placements.Find(key) : owners_.actors.Find(key);
        if (cell != nullptr) {
            auto seen = (placed ? seenPlacements_ : seenActors_).Add(key);
            if (!seen) {
                return Out::Failure(seen.Error());
            }
        }

        return Out::Success(cell);
    }

    Result<void> AddActor(ObjectHandle actor) noexcept {
        World& world = context_.world;
        auto level = world.GetActorLevel(actor);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        const HlodLevelScope* scope = ScopeOf(level.Value());
        if (scope == nullptr) {
            return Result<void>::Success();
        }

        auto cell = CellOf(actor, level.Value());
        if (!cell) {
            return Result<void>::Failure(cell.Error());
        }

        if (cell.Value() == nullptr || !owners_.cells[*cell.Value()].spatial ||
            !scope->includesInHlod) {
            return Result<void>::Success();
        }

        auto editorOnly = IsEditorOnly(actor);
        if (!editorOnly || editorOnly.Value()) {
            return editorOnly ? Result<void>::Success() : Result<void>::Failure(editorOnly.Error());
        }

        Candidate base(context_.allocator);
        base.cell = *cell.Value();
        base.actor = world.GetEntityId(actor);
        bool included = false;
        Array<ObjectHandle> components(context_.allocator);
        auto read = world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
            included = value.IncludesInHlod() && !value.IsHidden();
            base.layer = value.HlodLayer().asset;
            return components.TryAppend(value.Components());
        });
        if (!read || !included) {
            return read;
        }

        if (base.layer.IsNull()) {
            base.layer = scope->layer.IsNull() ? defaultLayer_ : scope->layer;
        }

        for (const ObjectHandle component : components) {
            if (auto added = AddComponent(component, base); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<bool> IsEditorOnly(ObjectHandle object) noexcept {
        auto type = context_.world.Objects().AcquireType(context_.world.Access(), object);
        if (!type) {
            return Result<bool>::Failure(type.Error());
        }

        return Result<bool>::Success(
            (type.Value().Schema().flags & static_cast<uint32>(TypeFlags::EditorOnly)) != 0);
    }

    Result<void> AddComponent(ObjectHandle component, const Candidate& base) noexcept {
        World& world = context_.world;
        Candidate found(context_.allocator);
        {
            auto type = world.Objects().AcquireType(world.Access(), component);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            const TypeSchema& schema = type.Value().Schema();
            if (!type.Value().IsNativeA(NativeTypeKey<PrimitiveComponent>()) ||
                (schema.flags & static_cast<uint32>(TypeFlags::EditorOnly)) != 0) {
                return Result<void>::Success();
            }

            found.type = schema.id;
        }

        bool shown = false;
        bool movable = false;
        auto read =
            world.With<PrimitiveComponent>(component, [&](PrimitiveComponent& value) noexcept {
                // 편집기에서만 숨긴 것은 게임에 보이므로 IsVisible을 쓰지 않는다.
                shown = value.IncludesInHlod() && value.GetVisibleFlag() && !value.IsHiddenInGame();
                movable = value.Mobility() == ComponentMobility::Movable;
                found.batching = value.HlodBatching();
            });
        if (!read || !shown) {
            return read;
        }

        auto converter = table_.Find(world.Objects().Types(), found.type);
        if (!converter) {
            return Result<void>::Failure(converter.Error());
        }

        if (converter.Value() == nullptr) {
            return CountUnsupported(found.type);
        }

        if (movable) {
            ++out_.movable;
            return Result<void>::Success();
        }

        found.cell = base.cell;
        found.actor = base.actor;
        found.layer = base.layer;
        found.component = component;
        found.converter = converter.Value();
        if (auto named = world.Objects().GetName(world.Access(), component, found.name); !named) {
            return named;
        }

        return candidates_.TryPushBack(Move(found));
    }

    Result<void> CountUnsupported(TypeId type) noexcept {
        for (HlodUnsupportedType& row : out_.unsupported) {
            if (row.type == type) {
                ++row.components;
                return Result<void>::Success();
            }
        }

        return out_.unsupported.TryPushBack(HlodUnsupportedType{type, 1});
    }

    // 셀에 든 것이 World에 모두 있는지다. 없으면 저장된 행이 레벨과 다른 것이다.
    Result<void> CheckOwners() noexcept {
        const usize actors = owners_.actors.Count() - seenActors_.Count();
        const usize placements = owners_.placements.Count() - seenPlacements_.Count();
        if (actors == 0 && placements == 0) {
            return Result<void>::Success();
        }

        Log::Error(LogHlodBuild,
                   "{Actors} actors and {Placements} prefab placements of the streaming cells of "
                   "level {Level} are not in the opened level; save the level again before baking "
                   "its HLOD",
                   actors, placements, scopes_[0].asset.value);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Result<void> Convert() noexcept {
        ActiveConverters active(context_.allocator, context_);
        for (Candidate& candidate : candidates_) {
            if (auto used = active.Use(*candidate.converter); !used) {
                return used;
            }

            HlodSource source(context_.allocator);
            source.actor = candidate.actor;
            source.component = Move(candidate.name);
            source.type = candidate.type;
            source.batching = candidate.batching;
            if (auto named = source.builder.TryAssign(candidate.converter->Builder()); !named) {
                return named;
            }

            auto converted = candidate.converter->Convert(context_, candidate.component, source);
            if (!converted) {
                if (auto added = AddMissing(candidate.cell, source, converted.Error()); !added) {
                    return added;
                }

                continue;
            }

            if (!converted.Value()) {
                continue;
            }

            const AssetId layer =
                source.layerOverride.IsNull() ? candidate.layer : source.layerOverride;
            if (layer.IsNull()) {
                ++out_.withoutLayer;
                continue;
            }

            if (auto added = AddSource(candidate.cell, layer, Move(source)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddMissing(uint32 cell, HlodSource& source, ErrorCode error) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        HlodMissingSource row(context_.allocator);
        row.cell = cell;
        row.actor = source.actor;
        row.component = Move(source.component);
        row.mesh = source.mesh;
        row.error = error;
        return out_.missing.TryPushBack(Move(row));
    }

    Result<void> AddSource(uint32 cell, AssetId layer, HlodSource&& source) noexcept {
        // 셀 순서로 오므로 같은 셀의 묶음은 끝에 모여 있다.
        usize at = out_.cells.Size();
        while (at > 0 && out_.cells[at - 1].cell == cell &&
               !GuidLess(out_.cells[at - 1].layer.value, layer.value)) {
            --at;
        }

        if (at == out_.cells.Size() || out_.cells[at].cell != cell ||
            out_.cells[at].layer != layer) {
            HlodCellSources row(context_.allocator);
            row.cell = cell;
            row.layer = layer;
            if (auto added = out_.cells.TryInsert(Move(row), at); !added) {
                return added;
            }
        }

        return out_.cells[at].sources.TryPushBack(Move(source));
    }

    const HlodSourceContext& context_;
    Span<const HlodLevelScope> scopes_;
    const LevelStreamingOwners& owners_;
    const HlodSourceTable& table_;
    HlodCollectedSources& out_;
    AssetId defaultLayer_;
    Array<Candidate> candidates_;
    HashSet<Guid> seenActors_;
    HashSet<Guid> seenPlacements_;
};

} // namespace

Result<void> CollectHlodSources(const HlodSourceContext& context, Span<const HlodLevelScope> scopes,
                                const LevelStreamingOwners& owners, const HlodSourceTable& table,
                                HlodCollectedSources& out) noexcept {
    return Collector(context, scopes, owners, table, out).Run();
}

} // namespace rocks
