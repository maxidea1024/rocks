// 정점의 본 가중치를 맞추고 섞는 시험이다(Docs/Design/DynamicMesh 5.5.3절).
#include <Core/Math/RandomStream.h>
#include <DynamicMesh/MeshBoneWeights.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace mesh_bone_weights_tests_file {

// 합, 차례, 겹치지 않는 본을 본다.
bool IsOrdered(const MeshBoneWeights& weights) noexcept {
    const Span<const MeshBoneWeight> items = weights.Items();
    uint32 total = 0;
    bool ordered = true;
    for (usize index = 0; index < items.Size(); ++index) {
        total += items[index].weight;
        ordered = ordered && weights.WeightOf(items[index].bone) == items[index].weight;
        ordered = ordered && (index == 0 || items[index - 1].weight > items[index].weight ||
                              (items[index - 1].weight == items[index].weight &&
                               items[index - 1].bone < items[index].bone));
    }

    return ordered && total == (weights.IsEmpty() ? 0 : MeshBoneWeights::Total);
}

TEST(MeshBoneWeights_KeepRatios) {
    CHECK(MeshBoneWeights().IsEmpty() && MeshBoneWeights().Count() == 0);
    CHECK(MeshBoneWeights::From({}).IsEmpty());
    const MeshBoneWeight zero[] = {{3, 0}, {4, 0}};
    CHECK(MeshBoneWeights::From(zero) == MeshBoneWeights());

    const MeshBoneWeight items[] = {{9, 1}, {2, 3}, {5, 0}};
    const MeshBoneWeights weights = MeshBoneWeights::From(items);
    REQUIRE(weights.Count() == 2 && IsOrdered(weights));
    CHECK((weights.Items()[0] == MeshBoneWeight{2, 49151}));
    CHECK((weights.Items()[1] == MeshBoneWeight{9, 16384}));
    CHECK(weights.WeightOf(5) == 0 && weights.WeightOf(70000) == 0);
    // 이미 맞춘 값은 그대로다.
    CHECK(MeshBoneWeights::From(weights.Items()) == weights);

    // 같은 본은 더한다. 차례가 달라도 결과가 같다.
    const MeshBoneWeight repeated[] = {{2, 1}, {9, 1}, {2, 2}};
    CHECK(MeshBoneWeights::From(repeated) == weights);
    // 나누어떨어지지 않아도 합이 맞고, 번호가 작은 본이 앞이다.
    const MeshBoneWeight even[] = {{8, 1}, {7, 1}};
    const MeshBoneWeights halves = MeshBoneWeights::From(even);
    CHECK(IsOrdered(halves) && halves.Items()[0].weight == 32768);
}

TEST(MeshBoneWeights_KeepTheLargest) {
    MeshBoneWeight items[20];
    for (uint32 index = 0; index < 20; ++index) {
        items[index] = {static_cast<uint16>(index), static_cast<uint16>(index * 10 + 1)};
    }

    const MeshBoneWeights weights = MeshBoneWeights::From(items);
    CHECK(weights.Count() == MeshBoneWeights::MaxCount && IsOrdered(weights));
    CHECK(weights.Items()[0].bone == 19 && weights.WeightOf(8) > 0 && weights.WeightOf(7) == 0);
}

TEST(MeshBoneWeights_BlendFollowsFactors) {
    const MeshBoneWeight first[] = {{1, 1}};
    const MeshBoneWeight second[] = {{1, 1}, {2, 1}};
    const MeshBoneWeights sets[] = {MeshBoneWeights::From(first), MeshBoneWeights::From(second),
                                    MeshBoneWeights()};
    const auto blend = [&](double a, double b, double c) noexcept {
        const double factors[] = {a, b, c};
        return MeshBoneWeights::Blend(sets, factors);
    };
    // 끝에서는 값이 그대로고, 빈 값은 섞지 않는다.
    CHECK(blend(1.0, 0.0, 0.0) == sets[0] && blend(0.0, 1.0, 0.0) == sets[1]);
    CHECK(blend(0.0, 0.3, 0.7) == sets[1] && blend(0.0, 0.0, 1.0).IsEmpty());
    const MeshBoneWeights mixed = blend(0.5, 0.5, 0.0);
    CHECK(IsOrdered(mixed) && mixed.Count() == 2);
    CHECK(mixed.WeightOf(2) >= 16383 && mixed.WeightOf(2) <= 16384);
}

TEST(MeshBoneWeights_RandomBlendsStayOrdered) {
    RandomStream random(11);
    for (uint32 round = 0; round < 5000; ++round) {
        MeshBoneWeights sets[3];
        double factors[3];
        for (uint32 set = 0; set < 3; ++set) {
            MeshBoneWeight items[16];
            const uint32 count = random.NextUInt32Below(17);
            for (uint32 index = 0; index < count; ++index) {
                items[index] = {static_cast<uint16>(random.NextUInt32Below(24)),
                                static_cast<uint16>(random.NextUInt32Below(65536))};
            }

            sets[set] = MeshBoneWeights::From(Span<const MeshBoneWeight>(items, count));
            factors[set] = random.NextDouble01();
            REQUIRE(IsOrdered(sets[set]));
            REQUIRE(MeshBoneWeights::From(sets[set].Items()) == sets[set]);
        }

        REQUIRE(IsOrdered(MeshBoneWeights::Blend(sets, factors)));
    }
}

} // namespace mesh_bone_weights_tests_file
