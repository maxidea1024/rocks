#include <Ai/AiTypes.h>
#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeDirection.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

EnvQueryRecord::EnvQueryRecord(Allocator& allocator,
                               SharedPtr<const EnvQueryTemplate> source) noexcept
    : query(Move(source)), items(allocator), rawData(allocator), values(allocator),
      scores(allocator) {
}

EnvQueryRecord::Key EnvQueryRecord::QueryKey() const noexcept {
    const ObjectHandle asset = query->Asset();
    return Key{.owner = owner, .asset = asset, .source = asset.IsNull() ? query.Get() : nullptr};
}

const EnvQueryTemplate::Option& EnvQueryRecord::Option() const noexcept {
    return query->Options()[option];
}

usize EnvQueryRecord::TestCount() const noexcept {
    return Option().Order(mode).Size();
}

const EnvQueryRuntimeTest& EnvQueryRecord::Test(usize test) const noexcept {
    return *Option().tests[Option().Order(mode)[test]];
}

float EnvQueryRecord::Value(usize item, usize test) const noexcept {
    const usize at = item * TestCount() + test;
    return test < TestCount() && at < values.Size() ? values[at] : 0.0f;
}

float EnvQueryRecord::Score(usize item, usize test) const noexcept {
    const usize at = item * TestCount() + test;
    return test < TestCount() && at < scores.Size() ? scores[at] : 0.0f;
}

Optional<Vec3d> EnvQueryRecord::ItemLocation(World& world, usize item) const noexcept {
    // 방향 item은 VectorBase의 파생이지만 자리가 없다.
    if (item >= items.Size() || itemType == nullptr ||
        !itemType->IsChildOf(EnvQueryItemTypeVectorBase::Get()) ||
        itemType->IsChildOf(EnvQueryItemTypeDirection::Get())) {
        return {};
    }

    const uint8* const raw = rawData.Data() + items[item].dataOffset;
    if (itemType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
        const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*itemType);
        if (!world.Resolve<Actor>(actors.ItemActor(raw))) {
            return {};
        }
    }

    const Vec3d location =
        static_cast<const EnvQueryItemTypeVectorBase&>(*itemType).ItemLocation(world, raw);
    return IsValidAiLocation(location) ? Optional<Vec3d>(location) : Optional<Vec3d>();
}

void EnvQueryRecord::DescribeItem(World& world, usize item, StringBuilderBase& out) const noexcept {
    if (item >= items.Size() || itemType == nullptr) {
        out.Append("none");
        return;
    }

    String text(items.GetAllocator());
    if (auto described =
            itemType->AppendDescription(world, rawData.Data() + items[item].dataOffset, text);
        !described) {
        out.Append("?");
        return;
    }

    out.Append(text.View());
}

} // namespace rocks
