#include "SkinInfluenceRebuild.h"

#include <Core/Math/MathUtility.h>

#include "MeshBuildInternal.h"

// 스킨 영향 다시 만들기(Docs/Design/MeshAnimationAssets 6.8.1절 6·6.8.2절 2)다. 부호화 규칙은
// SkinnedMeshBuilder.cpp BuildInfluences와 같다(6.5절 7·10·11).
namespace rocks::skin_influences {

namespace {

// 8비트 가중치에 곱하면 16비트가 되는 값이다(255 × 257 = 65535). 다시 8비트로 바꾸면 처음 값이다.
constexpr uint32 WeightScale8 = BoneWeightTotal / SkinWeightTotal8;
static_assert(WeightScale8 * SkinWeightTotal8 == BoneWeightTotal);

// base 정점 하나의 영향이다.
struct Decoder {
    const SkinnedMeshBuildResult& base;
    Span<const uint16> boneRemap;
    uint32 limit = MeshCookedInfluencesHigh;

    // out에 메시 본 번호·합 BoneWeightTotal로 쓰고 개수를 돌려준다.
    uint32 Read(Span<const BoneInfluence> encoded, uint32 vertex,
                Span<BoneInfluence> out) const noexcept {
        const uint32 scale = base.weightTotal == SkinWeightTotal8 ? WeightScale8 : 1;
        const usize first = static_cast<usize>(vertex) * base.influencesPerVertex;
        BoneInfluence merged[MeshCookedInfluencesHigh] = {};
        uint32 count = 0;
        for (uint32 slot = 0; slot < base.influencesPerVertex; ++slot) {
            const BoneInfluence& influence = encoded[first + slot];
            if (influence.weight == 0) {
                continue;
            }

            uint16 bone = base.boneMap[influence.boneIndex];
            bone = boneRemap.IsEmpty() ? bone : boneRemap[bone];
            const uint32 weight = influence.weight * scale;
            uint32 at = 0;
            while (at < count && merged[at].boneIndex != bone) {
                ++at;
            }

            count = math::Max(count, at + 1);
            merged[at].boneIndex = bone;
            merged[at].weight = static_cast<uint16>(merged[at].weight + weight);
        }

        bool trimmed = false;
        bool missing = false;
        return ReduceBoneInfluences(Span<const BoneInfluence>(merged, count), limit, out, trimmed,
                                    missing);
    }
};

bool ValidInfluences(const SkinnedMeshBuildResult& base,
                     Span<const BoneInfluence> influences) noexcept {
    const usize vertices = base.mesh.positions.Size();
    if (influences.Size() != vertices * base.influencesPerVertex) {
        return false;
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        uint32 total = 0;
        for (uint32 slot = 0; slot < base.influencesPerVertex; ++slot) {
            const BoneInfluence& influence = influences[vertex * base.influencesPerVertex + slot];
            if (influence.weight != 0 && influence.boneIndex >= base.boneMap.Size()) {
                return false;
            }

            total += influence.weight;
        }

        if (total != base.weightTotal) {
            return false;
        }
    }

    return true;
}

// 메시 본 번호의 상한이다(bone map은 오름차순이다).
uint32 BoneLimit(const SkinnedMeshBuildResult& base, Span<const uint16> boneRemap) noexcept {
    if (!boneRemap.IsEmpty()) {
        return static_cast<uint32>(boneRemap.Size());
    }

    return base.boneMap.IsEmpty() ? 0
                                  : static_cast<uint32>(base.boneMap[base.boneMap.Size() - 1]) + 1;
}

Result<void> Encode(const Decoder& decoder, Span<const BoneInfluence> encoded,
                    Span<const uint32> sources, Span<const uint16> mapped, uint32 slots,
                    Array<BoneInfluence>& out) noexcept {
    if (auto resized = out.TryResize(sources.Size() * slots); !resized) {
        return resized;
    }

    BoneInfluence values[MeshCookedInfluencesHigh] = {};
    for (usize vertex = 0; vertex < sources.Size(); ++vertex) {
        const uint32 count = decoder.Read(encoded, sources[vertex], values);
        const Span<BoneInfluence> written(out.Data() + vertex * slots, count);
        for (uint32 at = 0; at < count; ++at) {
            written[at] = BoneInfluence{mapped[values[at].boneIndex], values[at].weight};
        }

        if (decoder.base.weightTotal == SkinWeightTotal8) {
            QuantizeSkinWeights8(written);
        }
    }

    return Result<void>::Success();
}

} // namespace

bool ValidSkin(const SkinnedMeshBuildResult& base) noexcept {
    if ((base.influencesPerVertex != MeshCookedInfluencesLow &&
         base.influencesPerVertex != MeshCookedInfluencesHigh) ||
        (base.weightTotal != SkinWeightTotal8 && base.weightTotal != BoneWeightTotal) ||
        !ValidInfluences(base, base.influences.View())) {
        return false;
    }

    for (usize index = 1; index < base.boneMap.Size(); ++index) {
        if (base.boneMap[index] <= base.boneMap[index - 1]) {
            return false;
        }
    }

    for (const SkinWeightProfileBuild& profile : base.profiles) {
        if (!ValidInfluences(base, profile.influences.View())) {
            return false;
        }
    }

    for (const MorphTargetBuild& morph : base.morphTargets) {
        for (usize index = 0; index < morph.deltas.Size(); ++index) {
            const MorphTargetDelta& delta = morph.deltas[index];
            if (delta.vertex >= base.mesh.positions.Size() ||
                (index != 0 && delta.vertex <= morph.deltas[index - 1].vertex)) {
                return false;
            }
        }
    }

    return true;
}

Result<void> RebuildInfluences(const SkinnedMeshBuildResult& base, Span<const uint32> sources,
                               Span<const uint16> boneRemap, uint32 limit, Allocator& scratch,
                               SkinnedMeshBuildResult& out) noexcept {
    const Decoder decoder{base, boneRemap, limit};
    // 메시 본 → bone map 안 위치다. 먼저 쓰는 본에 1을 적는다.
    Array<uint16> mapped(scratch);
    if (auto resized = mapped.TryResize(BoneLimit(base, boneRemap)); !resized) {
        return resized;
    }

    uint32 widest = 0;
    BoneInfluence values[MeshCookedInfluencesHigh] = {};
    const auto mark = [&](Span<const BoneInfluence> encoded) noexcept {
        for (const uint32 source : sources) {
            const uint32 count = decoder.Read(encoded, source, values);
            widest = math::Max(widest, count);
            for (uint32 at = 0; at < count; ++at) {
                mapped[values[at].boneIndex] = 1;
            }
        }
    };
    mark(base.influences.View());
    for (const SkinWeightProfileBuild& profile : base.profiles) {
        mark(profile.influences.View());
    }

    for (usize bone = 0; bone < mapped.Size(); ++bone) {
        if (mapped[bone] != 0) {
            mapped[bone] = static_cast<uint16>(out.boneMap.Size());
            if (auto pushed = out.boneMap.TryPushBack(static_cast<uint16>(bone)); !pushed) {
                return Result<void>::Failure(pushed.Error());
            }
        }
    }

    out.influencesPerVertex =
        widest <= MeshCookedInfluencesLow ? MeshCookedInfluencesLow : MeshCookedInfluencesHigh;
    out.weightTotal = base.weightTotal;
    if (auto encoded = Encode(decoder, base.influences.View(), sources, mapped.View(),
                              out.influencesPerVertex, out.influences);
        !encoded) {
        return encoded;
    }

    for (const SkinWeightProfileBuild& profile : base.profiles) {
        SkinWeightProfileBuild written(out.influences.GetAllocator());
        written.sourceAttribute = profile.sourceAttribute;
        if (auto encoded = Encode(decoder, profile.influences.View(), sources, mapped.View(),
                                  out.influencesPerVertex, written.influences);
            !encoded) {
            return encoded;
        }

        if (auto pushed = out.profiles.TryPushBack(Move(written)); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::skin_influences
