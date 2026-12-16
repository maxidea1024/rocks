#include <MeshTools/Clothing/ClothTetherCook.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>
#include <Cloth/ClothUeAlgo.h>

namespace rocks {

namespace {

// 섬·노드 없음 표시다(UE TNumericLimits<int32>::Max()·INDEX_NONE 자리).
constexpr int32 ClothTetherNoIsland = -1;

// (거리, 노드) 쌍이다(UE TPair<float, int32> — 비교는 거리, 같으면 노드).
struct ClothTetherCandidate {
    float distance = 0.0f;
    int32 node = 0;
};

bool ClothTetherCandidateLess(const ClothTetherCandidate& a,
                              const ClothTetherCandidate& b) noexcept {
    return a.distance < b.distance || (!(b.distance < a.distance) && a.node < b.node);
}

// float 성분 차의 길이²다(UE FVector3f::SizeSquared — x² + y² + z² 순서).
float ClothTetherDistanceSquared(const Vec3& a, const Vec3& b) noexcept {
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    return x * x + y * y + z * z;
}

// 한 tether 계산의 작업 표다(UE FClothTetherDataPrivate).
struct ClothTetherWork {
    explicit ClothTetherWork(Allocator& allocator) noexcept
        : scratch(&allocator), neighbors(allocator), nodes(allocator), allDynamic(allocator),
          dynamicTether(allocator), kinematicTether(allocator), islands(allocator),
          slots(allocator), slotCounts(allocator) {
    }

    Allocator* scratch;
    Array<Array<int32>> neighbors;
    Array<int32> nodes;
    Array<int32> allDynamic;
    // allDynamic 안 번호다(UE DynamicTetherNodesDynamicIndex).
    Array<int32> dynamicTether;
    Array<int32> kinematicTether;
    Array<Array<int32>> islands;
    // 동적 tether 노드마다 칸 ClothMaxTetherAttachments개(채운 수는 slotCounts).
    Array<ClothTether> slots;
    Array<uint32> slotCounts;
};

bool ClothTetherContains(Span<const int32> values, int32 value) noexcept {
    for (const int32 item : values) {
        if (item == value) {
            return true;
        }
    }

    return false;
}

// 이웃 표(삼각형 차례, 처음 나온 순서)와 노드 순서(index에서 처음 나온 순서)를 만든다.
Result<void> ClothTetherNeighbors(ClothTetherWork& work, usize vertexCount,
                                  Span<const uint32> indices) noexcept {
    if (auto reserved = work.neighbors.TryReserve(vertexCount); !reserved) {
        return reserved;
    }

    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        (void)work.neighbors.TryPushBack(Array<int32>(*work.scratch));
    }

    Array<uint8> seen(*work.scratch);
    if (auto resized = seen.TryResize(vertexCount); !resized) {
        return resized;
    }

    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        seen[vertex] = 0;
    }

    for (usize at = 0; at < indices.Size(); at += 3) {
        const int32 corner[3] = {static_cast<int32>(indices[at]),
                                 static_cast<int32>(indices[at + 1]),
                                 static_cast<int32>(indices[at + 2])};
        for (uint32 side = 0; side < 3; ++side) {
            const int32 node = corner[side];
            // UE: TMap FindOrAdd 순서가 노드 순서다.
            if (seen[static_cast<usize>(node)] == 0) {
                seen[static_cast<usize>(node)] = 1;
                if (auto pushed = work.nodes.TryPushBack(node); !pushed) {
                    return pushed;
                }
            }

            Array<int32>& list = work.neighbors[static_cast<usize>(node)];
            for (uint32 other = 0; other < 3; ++other) {
                if (other == side || ClothTetherContains(list.View(), corner[other])) {
                    continue;
                }

                if (auto pushed = list.TryPushBack(corner[other]); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 고정 섬을 만든다(UE ComputeKinematicNodeIslands — 합치기·빈 번호 재사용·끝 바꿔 지우기).
Result<void> ClothTetherIslands(ClothTetherWork& work, usize vertexCount) noexcept {
    Array<int32> nodeToIsland(*work.scratch);
    if (auto resized = nodeToIsland.TryResize(vertexCount); !resized) {
        return resized;
    }

    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        nodeToIsland[vertex] = ClothTetherNoIsland;
    }

    Array<int32> freeIslands(*work.scratch);
    for (const int32 kinematic : work.kinematicTether) {
        int32 island = ClothTetherNoIsland;
        for (const int32 neighbor : work.neighbors[static_cast<usize>(kinematic)]) {
            const int32 neighborIsland = nodeToIsland[static_cast<usize>(neighbor)];
            if (neighborIsland == ClothTetherNoIsland) {
                continue;
            }

            if (island == ClothTetherNoIsland) {
                island = neighborIsland;
            } else if (neighborIsland != island) {
                Array<int32>& absorbed = work.islands[static_cast<usize>(neighborIsland)];
                for (const int32 node : absorbed) {
                    nodeToIsland[static_cast<usize>(node)] = island;
                }

                if (auto appended =
                        work.islands[static_cast<usize>(island)].TryAppend(absorbed.View());
                    !appended) {
                    return appended;
                }

                absorbed.Clear();
                if (!ClothTetherContains(freeIslands.View(), neighborIsland)) {
                    if (auto pushed = freeIslands.TryPushBack(neighborIsland); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        if (island == ClothTetherNoIsland) {
            if (freeIslands.IsEmpty()) {
                island = static_cast<int32>(work.islands.Size());
                if (auto pushed = work.islands.TryPushBack(Array<int32>(*work.scratch)); !pushed) {
                    return pushed;
                }
            } else {
                island = freeIslands[freeIslands.Size() - 1];
                (void)freeIslands.TryResize(freeIslands.Size() - 1);
            }
        }

        nodeToIsland[static_cast<usize>(kinematic)] = island;
        if (auto pushed = work.islands[static_cast<usize>(island)].TryPushBack(kinematic);
            !pushed) {
            return pushed;
        }
    }

    // 빈 섬을 끝 원소로 바꿔 지운다(UE RemoveAtSwap — 바꾼 자리는 다시 본다).
    for (usize island = 0; island < work.islands.Size();) {
        if (!work.islands[island].IsEmpty()) {
            ++island;
            continue;
        }

        const usize last = work.islands.Size() - 1;
        if (island != last) {
            work.islands[island] = Move(work.islands[last]);
        }

        (void)work.islands.TryPopBack();
    }

    return Result<void>::Success();
}

// 동적 노드 하나의 tether 칸을 채운다(이미 고른 순서대로).
void ClothTetherFillSlots(ClothTetherWork& work, usize dynamicIndex, int32 dynamicNode,
                          Span<const ClothTetherCandidate> chosen) noexcept {
    const usize base = dynamicIndex * ClothMaxTetherAttachments;
    uint32 count = 0;
    for (const ClothTetherCandidate& candidate : chosen) {
        work.slots[base + count] = ClothTether{candidate.node, dynamicNode, candidate.distance};
        ++count;
    }

    work.slotCounts[dynamicIndex] = count;
}

// Euclidean: 섬마다 가장 가까운 고정 노드(UE GenerateEuclideanTethers).
Result<void> ClothTetherEuclidean(ClothTetherWork& work, Span<const Vec3> points) noexcept {
    Array<ClothTetherCandidate> closest(*work.scratch);
    for (usize index = 0; index < work.dynamicTether.Size(); ++index) {
        const int32 dynamicNode = work.allDynamic[static_cast<usize>(work.dynamicTether[index])];
        closest.Clear();
        for (const Array<int32>& island : work.islands) {
            int32 closestNode = NumericLimits<int32>::Max();
            float closestSquared = NumericLimits<float>::Max();
            for (const int32 kinematic : island) {
                const float squared = ClothTetherDistanceSquared(
                    points[static_cast<usize>(kinematic)], points[static_cast<usize>(dynamicNode)]);
                if (squared < closestSquared) {
                    closestNode = kinematic;
                    closestSquared = squared;
                }
            }

            if (auto pushed = closest.TryPushBack(
                    ClothTetherCandidate{math::Sqrt(closestSquared), closestNode});
                !pushed) {
                return pushed;
            }
        }

        usize kept = closest.Size();
        if (kept > ClothMaxTetherAttachments) {
            cloth_ue_algo::IntroSort(closest.View(), ClothTetherCandidateLess);
            kept = ClothMaxTetherAttachments;
        }

        ClothTetherFillSlots(work, index, dynamicNode,
                             Span<const ClothTetherCandidate>(closest.Data(), kept));
    }

    return Result<void>::Success();
}

// geodesic: 씨앗마다 UE 우선순위 큐 진행(UE GenerateGeodesicTethers — 줄어든 거리를 heap에 다시
// 맞추지 않는다, CXD18).
Result<void> ClothTetherGeodesic(ClothTetherWork& work, Span<const Vec3> points,
                                 Span<const float> values) noexcept {
    const usize vertexCount = points.Size();
    auto isKinematic = [values](int32 node) noexcept {
        return values[static_cast<usize>(node)] < ClothKinematicThreshold;
    };

    // 씨앗: 섬 순서, 섬 안 순서로 고정 아닌 이웃이 있는 고정 노드.
    Array<int32> seeds(*work.scratch);
    Array<usize> islandSeedStarts(*work.scratch);
    for (const Array<int32>& island : work.islands) {
        if (auto pushed = islandSeedStarts.TryPushBack(seeds.Size()); !pushed) {
            return pushed;
        }

        for (const int32 kinematic : island) {
            for (const int32 neighbor : work.neighbors[static_cast<usize>(kinematic)]) {
                if (!isKinematic(neighbor)) {
                    if (auto pushed = seeds.TryPushBack(kinematic); !pushed) {
                        return pushed;
                    }

                    break;
                }
            }
        }
    }

    // 씨앗마다 거리 표(정점 수 — 동적 노드 칸만 쓴다).
    Array<float> distances(*work.scratch);
    if (auto resized = distances.TryResize(seeds.Size() * vertexCount); !resized) {
        return resized;
    }

    for (usize at = 0; at < distances.Size(); ++at) {
        distances[at] = NumericLimits<float>::Max();
    }

    Array<uint8> visited(*work.scratch);
    Array<int32> queue(*work.scratch);
    if (auto resized = visited.TryResize(vertexCount); !resized) {
        return resized;
    }

    for (usize seedIndex = 0; seedIndex < seeds.Size(); ++seedIndex) {
        const int32 seed = seeds[seedIndex];
        float* table = distances.Data() + seedIndex * vertexCount;
        auto less = [table](int32 a, int32 b) noexcept {
            return table[static_cast<usize>(a)] < table[static_cast<usize>(b)];
        };

        for (usize vertex = 0; vertex < vertexCount; ++vertex) {
            visited[vertex] = 0;
        }

        queue.Clear();
        visited[static_cast<usize>(seed)] = 1;
        if (auto pushed = cloth_ue_algo::HeapPush(queue, seed, less); !pushed) {
            return pushed;
        }

        do {
            const int32 parent = cloth_ue_algo::HeapPop(queue, less);
            const float parentDistance = parent != seed ? table[static_cast<usize>(parent)] : 0.0f;
            const Vec3& parentPoint = points[static_cast<usize>(parent)];
            for (const int32 neighbor : work.neighbors[static_cast<usize>(parent)]) {
                if (isKinematic(neighbor)) {
                    continue;
                }

                const float distance =
                    parentDistance + math::Sqrt(ClothTetherDistanceSquared(
                                         points[static_cast<usize>(neighbor)], parentPoint));
                float& stored = table[static_cast<usize>(neighbor)];
                if (distance < stored) {
                    stored = distance;
                    if (visited[static_cast<usize>(neighbor)] == 0) {
                        visited[static_cast<usize>(neighbor)] = 1;
                        if (auto pushed = cloth_ue_algo::HeapPush(queue, neighbor, less); !pushed) {
                            return pushed;
                        }
                    }
                }
            }
        } while (!queue.IsEmpty());
    }

    // 동적 노드마다 섬별 가장 가까운 씨앗, 거리순(UE IntroSort — 불안정), 앞 4개.
    Array<ClothTetherCandidate> closest(*work.scratch);
    for (usize index = 0; index < work.dynamicTether.Size(); ++index) {
        const int32 dynamicNode = work.allDynamic[static_cast<usize>(work.dynamicTether[index])];
        closest.Clear();
        for (usize island = 0; island < islandSeedStarts.Size(); ++island) {
            const usize begin = islandSeedStarts[island];
            const usize end =
                island + 1 < islandSeedStarts.Size() ? islandSeedStarts[island + 1] : seeds.Size();
            int32 closestSeed = ClothTetherNoIsland;
            float closestDistance = NumericLimits<float>::Max();
            for (usize seedIndex = begin; seedIndex < end; ++seedIndex) {
                const float distance =
                    distances[seedIndex * vertexCount + static_cast<usize>(dynamicNode)];
                if (distance < closestDistance) {
                    closestDistance = distance;
                    closestSeed = seeds[seedIndex];
                }
            }

            if (closestSeed != ClothTetherNoIsland) {
                if (auto pushed =
                        closest.TryPushBack(ClothTetherCandidate{closestDistance, closestSeed});
                    !pushed) {
                    return pushed;
                }
            }
        }

        // UE는 씨앗 번호를 거리 비교로 정렬한다 — 같은 거리끼리는 노드를 보지 않는다.
        cloth_ue_algo::IntroSort(closest.View(), [](const ClothTetherCandidate& a,
                                                    const ClothTetherCandidate& b) noexcept {
            return a.distance < b.distance;
        });
        const usize kept =
            closest.Size() > ClothMaxTetherAttachments ? ClothMaxTetherAttachments : closest.Size();
        ClothTetherFillSlots(work, index, dynamicNode,
                             Span<const ClothTetherCandidate>(closest.Data(), kept));
    }

    return Result<void>::Success();
}

// 칸을 묶음으로 편다(UE UpdateCounts·GetBatchedTetherData).
Result<void> ClothTetherBatches(const ClothTetherWork& work, ClothTethers& out) noexcept {
    uint32 usedSlots = 0;
    for (const uint32 count : work.slotCounts) {
        usedSlots = count > usedSlots ? count : usedSlots;
    }

    for (uint32 slot = 0; slot < usedSlots; ++slot) {
        if (auto pushed = out.batchStarts.TryPushBack(static_cast<uint32>(out.tethers.Size()));
            !pushed) {
            return pushed;
        }

        for (usize index = 0; index < work.slotCounts.Size(); ++index) {
            if (work.slotCounts[index] > slot) {
                if (auto pushed = out.tethers.TryPushBack(
                        work.slots[index * ClothMaxTetherAttachments + slot]);
                    !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

// UE FClothTetherData::GenerateTethers(Points, Indices, MaxDistances, bUseGeodesicDistance) — 한
// map이 고정 판정·tether 끝을 함께 정한다.
Result<void> ClothGenerateTethers(Span<const Vec3> points, Span<const uint32> indices,
                                  Span<const float> values, bool useGeodesic, Allocator& scratch,
                                  ClothTethers& out) noexcept {
    ClothTetherWork work(scratch);
    if (auto built = ClothTetherNeighbors(work, points.Size(), indices); !built) {
        return built;
    }

    for (const int32 node : work.nodes) {
        const float value = values[static_cast<usize>(node)];
        if (!(value < ClothKinematicThreshold)) {
            const int32 dynamicIndex = static_cast<int32>(work.allDynamic.Size());
            if (auto pushed = work.allDynamic.TryPushBack(node); !pushed) {
                return pushed;
            }

            if (value >= ClothKinematicThreshold) {
                if (auto pushed = work.dynamicTether.TryPushBack(dynamicIndex); !pushed) {
                    return pushed;
                }
            }
        } else if (auto pushed = work.kinematicTether.TryPushBack(node); !pushed) {
            return pushed;
        }
    }

    if (work.kinematicTether.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto islands = ClothTetherIslands(work, points.Size()); !islands) {
        return islands;
    }

    const usize dynamicCount = work.dynamicTether.Size();
    if (!work.slots.TryResize(dynamicCount * ClothMaxTetherAttachments) ||
        !work.slotCounts.TryResize(dynamicCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < dynamicCount; ++index) {
        work.slotCounts[index] = 0;
    }

    Result<void> generated = useGeodesic ? ClothTetherGeodesic(work, points, values)
                                         : ClothTetherEuclidean(work, points);
    if (!generated) {
        return generated;
    }

    return ClothTetherBatches(work, out);
}

} // namespace

bool ClothNeedsTethers(const ClothConfig& config) noexcept {
    return config.tetherStiffness.low > 0.0f || config.tetherStiffness.high > 0.0f;
}

Result<void> BuildClothTethers(Span<const Vec3> positions, Span<const uint32> indices,
                               Span<const ClothTargetWeights> maps, const ClothConfig& config,
                               Allocator& scratch, ClothTethers& euclidean,
                               ClothTethers& geodesic) noexcept {
    euclidean.tethers.Clear();
    euclidean.batchStarts.Clear();
    geodesic.tethers.Clear();
    geodesic.batchStarts.Clear();
    if (indices.Size() % 3 != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint32 index : indices) {
        if (index >= positions.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // UE는 거리가 모두 FLT_MAX 이상(NaN·inf)이면 check로 멈춘다 — 입구에서 거부한다.
    for (const Vec3& position : positions) {
        if (!math::IsFinite(position.x) || !math::IsFinite(position.y) ||
            !math::IsFinite(position.z)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!ClothNeedsTethers(config)) {
        return Result<void>::Success();
    }

    const ClothTargetWeights* mask = FindClothWeightMap(maps, ClothWeightTarget::TetherEndsMask);
    if (mask == nullptr) {
        mask = FindClothWeightMap(maps, ClothWeightTarget::MaxDistance);
    }

    if (mask == nullptr || mask->values.Size() != positions.Size()) {
        return Result<void>::Success();
    }

    ClothTethers& out = config.useGeodesicDistance ? geodesic : euclidean;
    return ClothGenerateTethers(positions, indices, mask->values.View(), config.useGeodesicDistance,
                                scratch, out);
}

} // namespace rocks
