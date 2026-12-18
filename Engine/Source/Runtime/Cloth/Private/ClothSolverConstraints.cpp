#include "ClothSolverInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Platform/PlatformMath.h>

namespace rocks::cloth_solver {

namespace {

// 구속마다 꼭짓점 수다(spring 2, 면적 3 — UE Valence).
constexpr uint32 ClothSpringValence = 2;
constexpr uint32 ClothAreaValence = 3;
constexpr uint32 ClothTriangleCornerCount = 3;
// 인접 요소(e0, e1, p, q)의 꼭짓점 수다.
constexpr uint32 ClothAdjacentElementValence = 4;
// UE UE_SMALL_NUMBER다(면적 결합 역질량 제거·거리 하한).
constexpr float ClothConstraintSmallNumber = 1.0e-8f;
// Chaos TVector::SafeNormalize 기본 epsilon(제곱 길이)이다.
constexpr float ClothSpringSafeNormalizeEpsilon = 1.0e-4f;
// UE FPBDStiffness::DefaultParameterFitBase·ParameterFrequency다.
constexpr float ClothStiffnessFitBase = 1000.0f;
constexpr float ClothStiffnessFrequency = 120.0f;
// UE FPBDStiffness의 UE_DOUBLE_SMALL_NUMBER 경계다(float로 돌리면 아래는 1e-8, 위는 1).
constexpr float ClothStiffnessZeroBound = static_cast<float>(1.0e-8);
constexpr float ClothStiffnessOneBound = static_cast<float>(1.0 - 1.0e-8);
// UE FPBDWeightMap::HasWeightMap의 UE_KINDA_SMALL_NUMBER다.
constexpr float ClothWeightMapRangeThreshold = 1.0e-4f;
// 색칠 사용 색 bitset 한 word의 bit 수다.
constexpr uint32 ClothColorWordBits = 64;
constexpr uint64 ClothColorWordFull = NumericLimits<uint64>::Max();

bool ClothTupleLess(const Array<uint32>& tuples, uint32 valence, uint32 left,
                    uint32 right) noexcept {
    for (uint32 k = 0; k < valence; ++k) {
        const uint32 a = tuples[left * valence + k];
        const uint32 b = tuples[right * valence + k];
        if (a != b) {
            return a < b;
        }
    }

    return false;
}

// tuples(valence개씩)에서 처음 나온 순서의 서로 다른 tuple만 out에 남긴다(UE TSet::Array — 지운 적
// 없는 집합은 넣은 순서다). out은 비어 있어야 한다.
Result<void> ClothUniqueTuples(const Array<uint32>& tuples, uint32 valence, Allocator& allocator,
                               Array<uint32>& out) noexcept {
    const usize count = tuples.Size() / valence;
    Array<uint32> order(allocator);
    if (auto resized = order.TryResize(count); !resized) {
        return resized;
    }

    for (usize i = 0; i < count; ++i) {
        order[i] = static_cast<uint32>(i);
    }

    // heap 정렬이라 같은 tuple은 원래 번호로 가른다.
    order.Sort([&tuples, valence](uint32 left, uint32 right) noexcept {
        if (ClothTupleLess(tuples, valence, left, right)) {
            return true;
        }

        if (ClothTupleLess(tuples, valence, right, left)) {
            return false;
        }

        return left < right;
    });

    Array<uint8> keep(allocator);
    if (auto resized = keep.TryResize(count); !resized) {
        return resized;
    }

    usize keptCount = 0;
    for (usize s = 0; s < count; ++s) {
        if (s == 0 || ClothTupleLess(tuples, valence, order[s - 1], order[s])) {
            keep[order[s]] = 1;
            ++keptCount;
        }
    }

    if (auto reserved = out.TryReserve(keptCount * valence); !reserved) {
        return reserved;
    }

    for (usize i = 0; i < count; ++i) {
        if (keep[i] == 0) {
            continue;
        }

        for (uint32 k = 0; k < valence; ++k) {
            if (auto pushed = out.TryPushBack(tuples[i * valence + k]); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// UE TrimConstraints(Valence 2)다: 두 입자가 모두 고정이면 버리고 작은 번호를 앞에 둔다.
Result<void> ClothPushSpringCandidate(const ClothSolverState& state, uint32 a, uint32 b,
                                      Array<uint32>& candidates) noexcept {
    if (state.invM[a] == 0.0f && state.invM[b] == 0.0f) {
        return Result<void>::Success();
    }

    if (auto pushed = candidates.TryPushBack(a <= b ? a : b); !pushed) {
        return pushed;
    }

    return candidates.TryPushBack(a <= b ? b : a);
}

// 건너 가장자리 표 항목이다(가장자리 정렬 쌍, 맞은편 점, 뒤집힘, 넣은 순서).
struct ClothCrossEdgeEntry {
    uint32 edge0 = 0;
    uint32 edge1 = 0;
    uint32 opposite = 0;
    bool flipped = false;
    uint32 sequence = 0;
};

// 가장자리 하나의 항목 구간과 그 가장자리가 처음 나온 순서다.
struct ClothCrossEdgeGroup {
    uint32 begin = 0;
    uint32 end = 0;
    uint32 firstSequence = 0;
};

ClothCrossEdgeEntry ClothMakeCrossEdgeEntry(uint32 p0, uint32 p1, uint32 opposite, bool flipped,
                                            uint32 sequence) noexcept {
    ClothCrossEdgeEntry entry;
    entry.edge0 = p0 <= p1 ? p0 : p1;
    entry.edge1 = p0 <= p1 ? p1 : p0;
    entry.opposite = opposite;
    entry.flipped = flipped;
    entry.sequence = sequence;
    return entry;
}

bool ClothSameCrossEdge(const ClothCrossEdgeEntry& a, const ClothCrossEdgeEntry& b) noexcept {
    return a.edge0 == b.edge0 && a.edge1 == b.edge1;
}

// UE GetUniqueAdjacentElements의 OrderOppositePoints다: 뒤집히지 않은 쪽을 앞에, 둘이 같으면 작은
// 번호를 앞에 둔다.
void ClothOrderOppositePoints(const ClothCrossEdgeEntry& first, const ClothCrossEdgeEntry& second,
                              uint32& outP, uint32& outQ) noexcept {
    if (!first.flipped && second.flipped) {
        outP = first.opposite;
        outQ = second.opposite;
        return;
    }

    if (first.flipped && !second.flipped) {
        outP = second.opposite;
        outQ = first.opposite;
        return;
    }

    if (first.opposite < second.opposite) {
        outP = first.opposite;
        outQ = second.opposite;
        return;
    }

    outP = second.opposite;
    outQ = first.opposite;
}

// UE FPBDAxialSpringConstraintsBase::FindBary다.
float ClothFindBary(const ClothSolverState& state, uint32 i1, uint32 i2, uint32 i3) noexcept {
    const Vec3 p32 = state.x[i3] - state.x[i2];
    const float bary = Dot(p32, state.x[i3] - state.x[i1]) / p32.LengthSquared();
    return ClothClamp(bary, 0.0f, 1.0f);
}

// UE FPBDStiffness::ApplyPBDValues의 SimulationValue다.
float ClothStiffnessValue(float value, float logBase, float exponent) noexcept {
    if (value <= ClothStiffnessZeroBound) {
        return 0.0f;
    }

    if (value >= ClothStiffnessOneBound) {
        return 1.0f;
    }

    const float fit = (ClothExp(logBase * value) - 1.0f) / (ClothStiffnessFitBase - 1.0f);
    const float logValue = ClothLoge(1.0f - fit);
    return 1.0f - ClothExp(logValue * exponent);
}

// 9.4.2절: 구속마다 강성 표 번호다. weight map이 있고 구속이 있으면 표 16칸, 아니면 1칸이다. 번호는
// 꼭짓점을 저장 순서(면적은 bary 회전 뒤)로 더한 map 값 평균이다(UE 첫 Update의 FPBDStiffness
// 재생성).
Result<void> ClothBuildStiffnessIndices(const ClothSolverLod& lod, const Array<float>* weightMap,
                                        const Array<uint32>& particles, uint32 valence,
                                        ClothStiffness& stiffness,
                                        Array<uint8>& outIndices) noexcept {
    stiffness = ClothStiffness{};
    const usize count = particles.Size() / valence;
    if (weightMap == nullptr || count == 0) {
        return Result<void>::Success();
    }

    stiffness.tableSize = ClothStiffness::TableCapacity;
    if (auto resized = outIndices.TryResize(count); !resized) {
        return resized;
    }

    const float tableScale = static_cast<float>(ClothStiffness::TableCapacity - 1);
    for (usize c = 0; c < count; ++c) {
        float weight = 0.0f;
        for (uint32 k = 0; k < valence; ++k) {
            weight += ClothClamp((*weightMap)[particles[c * valence + k] - lod.offset], 0.0f, 1.0f);
        }

        weight /= static_cast<float>(valence);
        outIndices[c] = static_cast<uint8>(weight * tableScale);
    }

    return Result<void>::Success();
}

float ClothStiffnessAt(const ClothStiffness& stiffness, const Array<uint8>& indices,
                       usize constraint, bool usesMap) noexcept {
    return usesMap ? stiffness.table[indices[constraint]] : stiffness.table[0];
}

// 가장자리·굽힘 spring 묶음 하나를 만든다. UE는 굽힘 spring을 두 번 색칠하지만 탐욕 색칠은 두
// 번째에 같은 순서를 다시 만든다(9.4.3절) — 한 번 칠한다.
Result<void> ClothBuildSprings(const ClothSolverState& state, const ClothSolverLod& lod,
                               const Array<uint32>& pairs, const Array<float>* weightMap,
                               Allocator& allocator, ClothSpringConstraints& springs) noexcept {
    if (auto appended = springs.particles.TryAppend(pairs.View()); !appended) {
        return appended;
    }

    if (auto colored = ColorConstraints(state, lod, ClothSpringValence, allocator,
                                        springs.particles, nullptr, nullptr);
        !colored) {
        return colored;
    }

    // UE는 정리 뒤 x로 기준 길이를 재고 색칠 순서로 옮긴다. 값은 x만의 함수라 색칠 뒤에 재도 같다.
    const usize count = springs.particles.Size() / ClothSpringValence;
    if (auto resized = springs.restLengths.TryResize(count); !resized) {
        return resized;
    }

    for (usize c = 0; c < count; ++c) {
        const uint32 i1 = springs.particles[c * ClothSpringValence];
        const uint32 i2 = springs.particles[c * ClothSpringValence + 1];
        springs.restLengths[c] = (state.x[i1] - state.x[i2]).Length();
    }

    return ClothBuildStiffnessIndices(lod, weightMap, springs.particles, ClothSpringValence,
                                      springs.stiffness, springs.stiffnessIndices);
}

} // namespace

bool UsesWeightMap(const ClothStiffness& stiffness) noexcept {
    return stiffness.tableSize > 1 &&
           math::Abs(stiffness.low - stiffness.high) > ClothWeightMapRangeThreshold;
}

Result<void> CollectEdgePairs(const ClothSolverState& state, const ClothSolverLod& lod,
                              Allocator& allocator, Array<uint32>& outPairs) noexcept {
    Array<uint32> candidates(allocator);
    if (auto reserved = candidates.TryReserve(lod.triangles.Size() * ClothSpringValence);
        !reserved) {
        return reserved;
    }

    // UE FPBDEdgeSpringConstraints: 삼각형마다 (0, 1)·(0, 2)·(1, 2)다.
    constexpr uint32 EdgeCorners[3][2] = {{0, 1}, {0, 2}, {1, 2}};
    for (usize t = 0; t + ClothTriangleCornerCount <= lod.triangles.Size();
         t += ClothTriangleCornerCount) {
        for (const auto& corners : EdgeCorners) {
            const uint32 a = lod.offset + lod.triangles[t + corners[0]];
            const uint32 b = lod.offset + lod.triangles[t + corners[1]];
            if (auto pushed = ClothPushSpringCandidate(state, a, b, candidates); !pushed) {
                return pushed;
            }
        }
    }

    return ClothUniqueTuples(candidates, ClothSpringValence, allocator, outPairs);
}

Result<void> CollectAdjacentElements(const ClothSolverLod& lod, Allocator& allocator,
                                     Array<uint32>& outElements) noexcept {
    Array<ClothCrossEdgeEntry> entries(allocator);
    if (auto reserved = entries.TryReserve(lod.triangles.Size()); !reserved) {
        return reserved;
    }

    uint32 sequence = 0;
    for (usize t = 0; t + ClothTriangleCornerCount <= lod.triangles.Size();
         t += ClothTriangleCornerCount) {
        const uint32 a = lod.offset + lod.triangles[t];
        const uint32 b = lod.offset + lod.triangles[t + 1];
        const uint32 c = lod.offset + lod.triangles[t + 2];
        const ClothCrossEdgeEntry made[3] = {
            ClothMakeCrossEdgeEntry(a, b, c, a > b, sequence),
            ClothMakeCrossEdgeEntry(b, c, a, b > c, sequence + 1),
            ClothMakeCrossEdgeEntry(c, a, b, c > a, sequence + 2),
        };
        sequence += ClothTriangleCornerCount;
        for (const ClothCrossEdgeEntry& entry : made) {
            if (auto pushed = entries.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    // 가장자리별로 모으고 가장자리 안은 넣은 순서다(UE TMap FindOrAdd·AddUnique).
    entries.Sort([](const ClothCrossEdgeEntry& left, const ClothCrossEdgeEntry& right) noexcept {
        if (left.edge0 != right.edge0) {
            return left.edge0 < right.edge0;
        }

        if (left.edge1 != right.edge1) {
            return left.edge1 < right.edge1;
        }

        return left.sequence < right.sequence;
    });

    Array<ClothCrossEdgeGroup> groups(allocator);
    for (usize begin = 0; begin < entries.Size();) {
        usize end = begin + 1;
        while (end < entries.Size() && ClothSameCrossEdge(entries[begin], entries[end])) {
            ++end;
        }

        ClothCrossEdgeGroup group;
        group.begin = static_cast<uint32>(begin);
        group.end = static_cast<uint32>(end);
        group.firstSequence = entries[begin].sequence;
        if (auto pushed = groups.TryPushBack(group); !pushed) {
            return pushed;
        }

        begin = end;
    }

    // TMap 순회는 가장자리가 처음 나온 순서다.
    groups.Sort([](const ClothCrossEdgeGroup& left, const ClothCrossEdgeGroup& right) noexcept {
        return left.firstSequence < right.firstSequence;
    });

    Array<uint32> unique(allocator);
    for (const ClothCrossEdgeGroup& group : groups) {
        unique.Clear();
        for (uint32 e = group.begin; e < group.end; ++e) {
            bool seen = false;
            for (const uint32 kept : unique) {
                if (entries[kept].opposite == entries[e].opposite &&
                    entries[kept].flipped == entries[e].flipped) {
                    seen = true;
                    break;
                }
            }

            if (!seen) {
                if (auto pushed = unique.TryPushBack(e); !pushed) {
                    return pushed;
                }
            }
        }

        for (usize i = 0; i < unique.Size(); ++i) {
            for (usize j = i + 1; j < unique.Size(); ++j) {
                uint32 p = 0;
                uint32 q = 0;
                ClothOrderOppositePoints(entries[unique[i]], entries[unique[j]], p, q);
                const uint32 element[ClothAdjacentElementValence] = {
                    entries[unique[i]].edge0, entries[unique[i]].edge1, p, q};
                if (auto pushed = outElements.TryAppend(
                        Span<const uint32>(element, ClothAdjacentElementValence));
                    !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollectCrossEdgePairs(const ClothSolverState& state, const ClothSolverLod& lod,
                                   Allocator& allocator, Array<uint32>& outPairs) noexcept {
    Array<uint32> elements(allocator);
    if (auto collected = CollectAdjacentElements(lod, allocator, elements); !collected) {
        return collected;
    }

    // UE GetUniqueCrossEdges: 인접 요소마다 맞은편 점 (p, q)다.
    Array<uint32> candidates(allocator);
    for (usize e = 0; e * ClothAdjacentElementValence < elements.Size(); ++e) {
        const uint32 p = elements[e * ClothAdjacentElementValence + 2];
        const uint32 q = elements[e * ClothAdjacentElementValence + 3];
        if (auto pushed = ClothPushSpringCandidate(state, p, q, candidates); !pushed) {
            return pushed;
        }
    }

    return ClothUniqueTuples(candidates, ClothSpringValence, allocator, outPairs);
}

Result<void> BuildStiffnessIndices(const ClothSolverLod& lod, const Array<float>* weightMap,
                                   const Array<uint32>& particles, uint32 valence,
                                   ClothStiffness& stiffness, Array<uint8>& outIndices) noexcept {
    return ClothBuildStiffnessIndices(lod, weightMap, particles, valence, stiffness, outIndices);
}

Result<void> CollectAreaConstraints(const ClothSolverState& state, const ClothSolverLod& lod,
                                    Allocator& allocator, ClothAreaConstraints& out) noexcept {
    Array<uint32> candidates(allocator);
    if (auto reserved = candidates.TryReserve(lod.triangles.Size()); !reserved) {
        return reserved;
    }

    for (usize t = 0; t + ClothTriangleCornerCount <= lod.triangles.Size();
         t += ClothTriangleCornerCount) {
        uint32 sorted[ClothAreaValence] = {lod.offset + lod.triangles[t],
                                           lod.offset + lod.triangles[t + 1],
                                           lod.offset + lod.triangles[t + 2]};
        if (state.invM[sorted[0]] == 0.0f && state.invM[sorted[1]] == 0.0f &&
            state.invM[sorted[2]] == 0.0f) {
            continue;
        }

        for (uint32 k = 1; k < ClothAreaValence; ++k) {
            for (uint32 j = k; j > 0 && sorted[j - 1] > sorted[j]; --j) {
                const uint32 swapped = sorted[j - 1];
                sorted[j - 1] = sorted[j];
                sorted[j] = swapped;
            }
        }

        for (const uint32 index : sorted) {
            if (auto pushed = candidates.TryPushBack(index); !pushed) {
                return pushed;
            }
        }
    }

    if (auto unique = ClothUniqueTuples(candidates, ClothAreaValence, allocator, out.particles);
        !unique) {
        return unique;
    }

    const usize count = out.particles.Size() / ClothAreaValence;
    if (auto reserved = out.barys.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.restLengths.TryReserve(count); !reserved) {
        return reserved;
    }

    // UE FPBDAxialSpringConstraintsBase::Init다.
    for (usize c = 0; c * ClothAreaValence < out.particles.Size();) {
        uint32* constraint = out.particles.Data() + c * ClothAreaValence;
        uint32 i1 = constraint[0];
        uint32 i2 = constraint[1];
        uint32 i3 = constraint[2];
        const float bary1 = ClothFindBary(state, i1, i2, i3);
        const float bary2 = ClothFindBary(state, i2, i3, i1);
        const float bary3 = ClothFindBary(state, i3, i1, i2);
        float bary = bary1;
        const float bary1Distance = math::Abs(bary1 - 0.5f);
        const float bary2Distance = math::Abs(bary2 - 0.5f);
        const float bary3Distance = math::Abs(bary3 - 0.5f);
        if (bary3Distance < bary2Distance && bary3Distance < bary1Distance) {
            constraint[0] = i3;
            constraint[1] = i1;
            constraint[2] = i2;
            bary = bary3;
        } else if (bary2Distance < bary1Distance && bary2Distance < bary3Distance) {
            constraint[0] = i2;
            constraint[1] = i3;
            constraint[2] = i1;
            bary = bary2;
        }

        i1 = constraint[0];
        i2 = constraint[1];
        i3 = constraint[2];
        const Vec3 point = (state.x[i2] - state.x[i3]) * bary + state.x[i3];
        const float pointInverseMass = state.invM[i3] * (1.0f - bary) + state.invM[i2] * bary;
        const float combinedInverseMass = pointInverseMass + state.invM[i1];
        if (combinedInverseMass < ClothConstraintSmallNumber) {
            if (auto removed =
                    out.particles.TryRemoveAtSwap(c * ClothAreaValence, ClothAreaValence);
                !removed) {
                return removed;
            }

            continue;
        }

        if (auto pushed = out.barys.TryPushBack(bary); !pushed) {
            return pushed;
        }

        if (auto pushed = out.restLengths.TryPushBack((state.x[i1] - point).Length()); !pushed) {
            return pushed;
        }

        ++c;
    }

    return Result<void>::Success();
}

Result<void> ColorConstraints(const ClothSolverState& state, const ClothSolverLod& lod,
                              uint32 valence, Allocator& allocator, Array<uint32>& particles,
                              Array<float>* restLengths, Array<float>* barys) noexcept {
    const usize count = particles.Size() / valence;
    if (count == 0) {
        return Result<void>::Success();
    }

    // 입자마다 사용 색 bitset(words개 word)이다. 색이 모자라면 words를 두 배로 늘린다.
    usize words = 1;
    Array<uint64> used(allocator);
    if (auto resized = used.TryResize(static_cast<usize>(lod.count) * words); !resized) {
        return resized;
    }

    Array<uint32> colors(allocator);
    if (auto resized = colors.TryResize(count); !resized) {
        return resized;
    }

    uint32 maxColor = 0;
    for (usize c = 0; c < count; ++c) {
        const uint32* constraint = particles.Data() + c * valence;
        usize color = words * ClothColorWordBits;
        for (usize w = 0; w < words; ++w) {
            uint64 combined = 0;
            for (uint32 k = 0; k < valence; ++k) {
                if (state.invM[constraint[k]] == 0.0f) {
                    continue;
                }

                combined |= used[(constraint[k] - lod.offset) * words + w];
            }

            if (combined != ClothColorWordFull) {
                color = w * ClothColorWordBits +
                        platform::PlatformMath::CountTrailingZeros64(~combined);
                break;
            }
        }

        if (color >= words * ClothColorWordBits) {
            const usize grownWords = words * 2;
            Array<uint64> grown(allocator);
            if (auto resized = grown.TryResize(static_cast<usize>(lod.count) * grownWords);
                !resized) {
                return resized;
            }

            for (usize particle = 0; particle < lod.count; ++particle) {
                for (usize w = 0; w < words; ++w) {
                    grown[particle * grownWords + w] = used[particle * words + w];
                }
            }

            used = Move(grown);
            words = grownWords;
        }

        for (uint32 k = 0; k < valence; ++k) {
            used[(constraint[k] - lod.offset) * words + color / ClothColorWordBits] |=
                static_cast<uint64>(1) << (color % ClothColorWordBits);
        }

        colors[c] = static_cast<uint32>(color);
        maxColor = colors[c] > maxColor ? colors[c] : maxColor;
    }

    // 색 오름차순, 같은 색 안은 원래 순서다(UE ColorGraph 순회).
    Array<uint32> starts(allocator);
    if (auto resized = starts.TryResize(static_cast<usize>(maxColor) + 2); !resized) {
        return resized;
    }

    for (usize c = 0; c < count; ++c) {
        ++starts[colors[c] + 1];
    }

    for (usize color = 1; color < starts.Size(); ++color) {
        starts[color] += starts[color - 1];
    }

    Array<uint32> reordered(allocator);
    Array<float> reorderedRest(allocator);
    Array<float> reorderedBary(allocator);
    if (auto resized = reordered.TryResize(particles.Size()); !resized) {
        return resized;
    }

    if (restLengths != nullptr) {
        if (auto resized = reorderedRest.TryResize(count); !resized) {
            return resized;
        }
    }

    if (barys != nullptr) {
        if (auto resized = reorderedBary.TryResize(count); !resized) {
            return resized;
        }
    }

    for (usize c = 0; c < count; ++c) {
        const uint32 slot = starts[colors[c]]++;
        for (uint32 k = 0; k < valence; ++k) {
            reordered[static_cast<usize>(slot) * valence + k] = particles[c * valence + k];
        }

        if (restLengths != nullptr) {
            reorderedRest[slot] = (*restLengths)[c];
        }

        if (barys != nullptr) {
            reorderedBary[slot] = (*barys)[c];
        }
    }

    particles = Move(reordered);
    if (restLengths != nullptr) {
        *restLengths = Move(reorderedRest);
    }

    if (barys != nullptr) {
        *barys = Move(reorderedBary);
    }

    return Result<void>::Success();
}

Result<void> BuildLodConstraints(const ClothSolverState& state, ClothSolverLod& lod,
                                 const ClothConfig& config, const ClothSimMesh& mesh,
                                 Allocator& allocator) noexcept {
    if (ClothWeightedEnabled(config.edgeStiffnessWeighted)) {
        lod.edgeSprings.enabled = true;
        Array<uint32> pairs(allocator);
        if (auto collected = CollectEdgePairs(state, lod, allocator, pairs); !collected) {
            return collected;
        }

        if (auto built = ClothBuildSprings(
                state, lod, pairs, FindWeightMap(mesh, ClothWeightTarget::EdgeStiffness, lod.count),
                allocator, lod.edgeSprings);
            !built) {
            return built;
        }
    }

    if (!config.useBendingElements && ClothWeightedEnabled(config.bendingStiffnessWeighted)) {
        lod.bendingSprings.enabled = true;
        Array<uint32> pairs(allocator);
        if (auto collected = CollectCrossEdgePairs(state, lod, allocator, pairs); !collected) {
            return collected;
        }

        if (auto built = ClothBuildSprings(
                state, lod, pairs,
                FindWeightMap(mesh, ClothWeightTarget::BendingStiffness, lod.count), allocator,
                lod.bendingSprings);
            !built) {
            return built;
        }
    }

    // 9.5.1절: 굽힘 요소는 굽힘·buckling 강성 어느 쪽이든 0보다 크면 켠다.
    if (config.useBendingElements && (ClothWeightedEnabled(config.bendingStiffnessWeighted) ||
                                      ClothWeightedEnabled(config.bucklingStiffnessWeighted))) {
        if (auto built = BuildBendingElements(state, lod, config, mesh, allocator); !built) {
            return built;
        }
    }

    if (ClothWeightedEnabled(config.areaStiffnessWeighted)) {
        lod.areas.enabled = true;
        if (auto collected = CollectAreaConstraints(state, lod, allocator, lod.areas); !collected) {
            return collected;
        }

        if (auto colored =
                ColorConstraints(state, lod, ClothAreaValence, allocator, lod.areas.particles,
                                 &lod.areas.restLengths, &lod.areas.barys);
            !colored) {
            return colored;
        }

        if (auto indexed = ClothBuildStiffnessIndices(
                lod, FindWeightMap(mesh, ClothWeightTarget::AreaStiffness, lod.count),
                lod.areas.particles, ClothAreaValence, lod.areas.stiffness,
                lod.areas.stiffnessIndices);
            !indexed) {
            return indexed;
        }
    }

    // 9.6절: tether·최대 거리·backstop·anim drive다.
    if (auto attached = BuildLodAttachments(lod, config, mesh); !attached) {
        return attached;
    }

    if (auto field = BuildLodVelocityField(lod, mesh); !field) {
        return field;
    }

    if (auto spheres = BuildLodSelfCollisionSpheres(lod, config, mesh); !spheres) {
        return spheres;
    }

    if (auto springs = BuildLodCollisionSprings(state, lod, config, allocator); !springs) {
        return springs;
    }

    return BuildLodSelfIntersections(lod, config, allocator);
}

void PrepareStiffness(ClothStiffness& stiffness, const ClothWeightedValue& value, float dt,
                      uint32 iterationCount) noexcept {
    const float low = ClothClamp(value.low, 0.0f, 1.0f);
    const float high = ClothClamp(value.high, 0.0f, 1.0f);
    if (stiffness.prepared && stiffness.low == low && stiffness.high == high &&
        stiffness.preparedDt == dt && stiffness.preparedIterations == iterationCount) {
        return;
    }

    stiffness.low = low;
    stiffness.high = high;
    stiffness.preparedDt = dt;
    stiffness.preparedIterations = iterationCount;
    stiffness.prepared = true;

    const float logBase = ClothLoge(ClothStiffnessFitBase);
    const float exponent = dt * ClothStiffnessFrequency / static_cast<float>(iterationCount);
    const float range = high - low;
    const float increment =
        stiffness.tableSize > 1 ? 1.0f / static_cast<float>(stiffness.tableSize - 1) : 1.0f;
    for (uint32 i = 0; i < stiffness.tableSize; ++i) {
        const float weight = static_cast<float>(i) * increment;
        stiffness.table[i] = ClothStiffnessValue(low + weight * range, logBase, exponent);
    }
}

void ApplySprings(ClothSolverState& state, const ClothSpringConstraints& springs) noexcept {
    const bool usesMap = UsesWeightMap(springs.stiffness);
    const usize count = springs.restLengths.Size();
    for (usize c = 0; c < count; ++c) {
        const uint32 i1 = springs.particles[c * ClothSpringValence];
        const uint32 i2 = springs.particles[c * ClothSpringValence + 1];
        const float inverseMass1 = state.invM[i1];
        const float inverseMass2 = state.invM[i2];
        if (inverseMass2 == 0.0f && inverseMass1 == 0.0f) {
            continue;
        }

        // UE GetDelta: Chaos SafeNormalize(짧으면 x축·거리 0, 아니면 성분마다 거리로 나눔)다.
        Vec3 direction = state.p[i1] - state.p[i2];
        const float squareSum = direction.LengthSquared();
        float distance = 0.0f;
        if (squareSum < ClothSpringSafeNormalizeEpsilon) {
            direction = Vec3(1.0f, 0.0f, 0.0f);
        } else {
            distance = math::Sqrt(squareSum);
            direction = direction / distance;
        }

        const float k = ClothStiffnessAt(springs.stiffness, springs.stiffnessIndices, c, usesMap);
        const Vec3 delta = (distance - springs.restLengths[c]) * direction;
        const Vec3 correction = (k * delta) / (inverseMass2 + inverseMass1);
        if (inverseMass1 > 0.0f) {
            state.p[i1] -= inverseMass1 * correction;
        }

        if (inverseMass2 > 0.0f) {
            state.p[i2] += inverseMass2 * correction;
        }
    }
}

void ApplyAreas(ClothSolverState& state, const ClothAreaConstraints& areas) noexcept {
    const bool usesMap = UsesWeightMap(areas.stiffness);
    const usize count = areas.restLengths.Size();
    for (usize c = 0; c < count; ++c) {
        const uint32 i1 = areas.particles[c * ClothAreaValence];
        const uint32 i2 = areas.particles[c * ClothAreaValence + 1];
        const uint32 i3 = areas.particles[c * ClothAreaValence + 2];
        const float bary = areas.barys[c];
        const float inverseMass1 = state.invM[i1];
        const float inverseMass2 = state.invM[i2];
        const float inverseMass3 = state.invM[i3];
        const float pointInverseMass = inverseMass3 * (1.0f - bary) + inverseMass2 * bary;
        if (inverseMass1 == 0.0f && pointInverseMass == 0.0f) {
            continue;
        }

        const Vec3 difference = state.p[i1] - ((state.p[i2] - state.p[i3]) * bary + state.p[i3]);
        const float distance = difference.Length();
        if (distance <= ClothConstraintSmallNumber) {
            continue;
        }

        const Vec3 direction = difference / distance;
        const float k = ClothStiffnessAt(areas.stiffness, areas.stiffnessIndices, c, usesMap);
        const Vec3 delta = (distance - areas.restLengths[c]) * direction;
        const Vec3 correction = (k * delta) / (pointInverseMass + inverseMass1);
        const float oneMinusBary = 1.0f - bary;
        const float multiplier = 2.0f / ((bary > oneMinusBary ? bary : oneMinusBary) + 1.0f);
        if (inverseMass1 > 0.0f) {
            state.p[i1] -= (multiplier * inverseMass1) * correction;
        }

        if (inverseMass2 > 0.0f) {
            state.p[i2] += ((multiplier * inverseMass2) * bary) * correction;
        }

        if (inverseMass3 > 0.0f) {
            state.p[i3] += ((multiplier * inverseMass3) * oneMinusBary) * correction;
        }
    }
}

} // namespace rocks::cloth_solver
