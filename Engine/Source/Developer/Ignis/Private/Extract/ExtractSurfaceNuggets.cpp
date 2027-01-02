#include "ExtractSurfaceNuggets.h"

#include "../Surface/BakeSurfacePlan.h"

#include <AssetNugget/NuggetCache.h>
#include <Base/NumericLimits.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>
#include <Serialization/Archive.h>

namespace rocks::bake_extract {

namespace {

namespace extract_surface_nuggets {

// 채널 하나가 100 MB에 이를 수 있어 표기 한도를 두지 않는다(길이는 읽기가 검사한다).
ArchiveLimits Unlimited() noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = NumericLimits<usize>::Max();
    limits.maxValueBytes = NumericLimits<usize>::Max();
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

struct ChannelCheck {
    const BakeSurfaceImage* image;
    bool BakeSurfaceChannelUse::* use;
};

// 있는 채널과 크기가 계획과 같은지다.
bool HasPlannedShape(const BakeSurfaceChannels& channels,
                     const SurfaceNuggetShape& shape) noexcept {
    const bake_surface::BakeSurfacePlan& plan = *shape.plan;
    const bool isInstanced = shape.instanceSize != 0;
    const ChannelCheck checks[] = {
        {&channels.albedo, &BakeSurfaceChannelUse::albedo},
        {&channels.opacity, &BakeSurfaceChannelUse::opacity},
        {&channels.transmission, &BakeSurfaceChannelUse::transmission},
        {&channels.emissive, &BakeSurfaceChannelUse::emissive},
        {&channels.normal, &BakeSurfaceChannelUse::normal},
    };
    for (const ChannelCheck& check : checks) {
        uint32 size = 0;
        bool present = false;
        for (uint32 pass = 0; pass < plan.passCount; ++pass) {
            if (plan.passes[pass].isInstanced == isInstanced &&
                plan.passes[pass].channels.*check.use) {
                present = true;
                size = isInstanced ? shape.instanceSize : plan.passes[pass].size;
            }
        }

        if (check.image->IsPresent() != present || check.image->size != size) {
            return false;
        }
    }

    return true;
}

ErrorCode FailureOf(ErrorCode error) noexcept {
    return error != ErrorCode::None ? error : ErrorCode::IoError;
}

} // namespace extract_surface_nuggets

} // namespace

Result<SurfaceNuggetRead> ReadSurfaceNugget(Allocator& allocator, NuggetCache& nuggets,
                                            const ContentHash& key, const SurfaceNuggetShape& shape,
                                            BakeSurfaceChannels& channels) noexcept {
    using namespace extract_surface_nuggets;
    SurfaceNuggetRead read;
    const NuggetCacheGetResult got = nuggets.Get(NuggetCacheGet{NuggetBucketBakeSurface, key});
    if (got.failed && nuggets.IsRequired()) {
        return Result<SurfaceNuggetRead>::Failure(FailureOf(got.error));
    }

    if (got.status != NuggetStatus::Hit) {
        return Result<SurfaceNuggetRead>::Success(read);
    }

    read.broken = true;
    read.digest = got.digest;
    if (got.values.Size() != 1 || got.values[0].id != 0) {
        return Result<SurfaceNuggetRead>::Success(read);
    }

    auto reader = ArchiveReader::Create(got.values[0].bytes.View(), Unlimited());
    if (!reader) {
        return Result<SurfaceNuggetRead>::Success(read);
    }

    BakeSurfaceChannels loaded(allocator);
    if (auto parsed = ReadBakeSurfaceChannels(reader.Value(), shape.sampling, loaded); !parsed) {
        return parsed.Error() == ErrorCode::OutOfMemory
                   ? Result<SurfaceNuggetRead>::Failure(parsed.Error())
                   : Result<SurfaceNuggetRead>::Success(read);
    }

    if (!reader.Value().AtEnd() || !HasPlannedShape(loaded, shape)) {
        return Result<SurfaceNuggetRead>::Success(read);
    }

    channels = Move(loaded);
    read.broken = false;
    read.hit = true;
    return Result<SurfaceNuggetRead>::Success(read);
}

Result<void> WriteSurfaceNugget(Allocator& allocator, NuggetCache& nuggets, const ContentHash& key,
                                const BakeSurfaceChannels& channels) noexcept {
    ArchiveWriter writer(allocator, extract_surface_nuggets::Unlimited());
    if (auto written = WriteBakeSurfaceChannels(writer, channels); !written) {
        return written;
    }

    NuggetValue value(allocator);
    value.bytes = writer.TakeBytes();
    NuggetCachePut put;
    put.bucket = NuggetBucketBakeSurface;
    put.key = key;
    put.values = Span<NuggetValue>(&value, 1);
    const NuggetCachePutResult stored = nuggets.Put(put);
    return stored.failed && nuggets.IsRequired()
               ? Result<void>::Failure(extract_surface_nuggets::FailureOf(stored.error))
               : Result<void>::Success();
}

} // namespace rocks::bake_extract
