#include <HlodBuild/CollectHlodStandInSources.h>

#include "ActiveHlodConverters.h"

#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Text/StringView.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <Object/ObjectRegistry.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

struct StandInPart {
    explicit StandInPart(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    ObjectHandle component;
    TypeId type;
};

class StandInCollector final {
public:
    StandInCollector(const HlodSourceContext& context, const HlodSourceTable& table,
                     Array<HlodSource>& out, Array<HlodMissingSource>& missing) noexcept
        : context_(context), table_(table), converters_(context.allocator, context), out_(out),
          missing_(missing) {
    }

    Result<void> Add(ObjectHandle actor) noexcept {
        World& world = context_.world;
        Array<ObjectHandle> components(context_.allocator);
        auto read = world.With<HlodActor>(actor, [&components](HlodActor& value) noexcept {
            return components.TryAppend(value.Components());
        });
        if (!read) {
            return read;
        }

        Array<StandInPart> parts(context_.allocator);
        for (const ObjectHandle component : components) {
            if (auto added = AddPart(component, parts); !added) {
                return added;
            }
        }

        algo::Sort(parts.View(), [](const StandInPart& left, const StandInPart& right) noexcept {
            return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
        });
        const Guid entity = world.GetEntityId(actor);
        for (StandInPart& part : parts) {
            if (auto converted = Convert(entity, part); !converted) {
                return converted;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> AddPart(ObjectHandle component, Array<StandInPart>& parts) noexcept {
        World& world = context_.world;
        StandInPart part(context_.allocator);
        {
            auto type = world.Objects().AcquireType(world.Access(), component);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            // root는 그리지 않는다.
            if (!type.Value().IsNativeA(NativeTypeKey<PrimitiveComponent>())) {
                return Result<void>::Success();
            }

            part.type = type.Value().Schema().id;
        }

        part.component = component;
        if (auto named = world.Objects().GetName(world.Access(), component, part.name); !named) {
            return named;
        }

        return parts.TryPushBack(Move(part));
    }

    Result<void> Convert(const Guid& entity, StandInPart& part) noexcept {
        World& world = context_.world;
        HlodSource source(context_.allocator);
        source.actor = entity;
        source.component = Move(part.name);
        source.type = part.type;
        auto read = world.With<PrimitiveComponent>(part.component,
                                                   [&source](PrimitiveComponent& value) noexcept {
                                                       source.batching = value.HlodBatching();
                                                   });
        if (!read) {
            return read;
        }

        auto converter = table_.Find(world.Objects().Types(), part.type);
        if (!converter) {
            return Result<void>::Failure(converter.Error());
        }

        if (converter.Value() == nullptr) {
            return AddMissing(source, ErrorCode::Unsupported);
        }

        if (auto used = converters_.Use(*converter.Value(), source); !used) {
            return used;
        }

        auto converted = converter.Value()->Convert(context_, part.component, source);
        if (!converted) {
            return AddMissing(source, converted.Error());
        }

        // 층은 앞 단계 층의 부모로 이미 정해졌다.
        source.layerOverride = AssetId{};
        return converted.Value() ? out_.TryPushBack(Move(source)) : Result<void>::Success();
    }

    Result<void> AddMissing(HlodSource& source, ErrorCode error) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        HlodMissingSource row(context_.allocator);
        row.actor = source.actor;
        row.component = Move(source.component);
        row.mesh = source.mesh;
        row.error = error;
        return missing_.TryPushBack(Move(row));
    }

    const HlodSourceContext& context_;
    const HlodSourceTable& table_;
    ActiveHlodConverters converters_;
    Array<HlodSource>& out_;
    Array<HlodMissingSource>& missing_;
};

} // namespace

Result<void> CollectHlodStandInSources(const HlodSourceContext& context,
                                       Span<const ObjectHandle> actors,
                                       const HlodSourceTable& table, Array<HlodSource>& out,
                                       Array<HlodMissingSource>& missing) noexcept {
    const usize first = out.Size();
    StandInCollector collector(context, table, out, missing);
    for (const ObjectHandle actor : actors) {
        if (auto added = collector.Add(actor); !added) {
            return added;
        }
    }

    // actors는 셀 차례라 Actor의 ID 차례가 아니다. 빌더는 0단계와 같은 차례를 받는다.
    algo::Sort(out.View().Slice(first, out.Size() - first), [](const HlodSource& left,
                                                               const HlodSource& right) noexcept {
        return left.actor == right.actor
                   ? StringView::CompareBytes(left.component.View(), right.component.View()) < 0
                   : GuidLess(left.actor, right.actor);
    });
    return Result<void>::Success();
}

} // namespace rocks
