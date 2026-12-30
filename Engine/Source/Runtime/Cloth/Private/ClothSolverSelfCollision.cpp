#include "ClothSolverInternal.h"

#include <Core/Math/MathUtility.h>

namespace rocks::cloth_solver {

namespace {

// UE TSpatialHashGridBase::FHashIndex::GetTypeHash 곱수다(x·y·z·LOD 자리).
constexpr uint32 ClothSphereHashX = 73856093u;
constexpr uint32 ClothSphereHashY = 19349663u;
constexpr uint32 ClothSphereHashZ = 83492791u;
// LOD 자리 INDEX_NONE(−1) × 67867979의 int32 wrap bit다(점 격자는 LOD −1 — 12.3.3절 5).
constexpr uint32 ClothSphereHashLod = 0xFBF46AB5u;
// 해시 사슬·버킷의 끝(INDEX_NONE)이다.
constexpr int32 ClothSphereNone = -1;
// UE MaxNumExpectedConnectionsPerParticle(쌍 목록 처음 용량 = 3 × 항목 수)다.
constexpr usize ClothSphereExpectedPairsPerEntry = 3;
// 쌍 하나의 입자 번호 수다.
constexpr usize ClothSpherePairValence = 2;
// 칸 번호 성분 수다.
constexpr usize ClothSphereCellValence = 3;
// UE 좁은 시험의 결합 역질량 문턱 (FSolverReal)1e-7이다.
constexpr float ClothSphereMinCombinedMass = 1.0e-7f;
// UE CellIdxForPoint의 FloatOneHalf다.
constexpr float ClothSphereHalf = 0.5f;
// cvtps2dq가 int32로 바꿀 수 있는 float 범위 [−2³¹, 2³¹)다.
constexpr float ClothSphereIntRange = 2147483648.0f;
// 앞쪽 이웃 칸 13개다(UE FindAllSelfProximities 칸 반경 1 차례 — 12.3.3절 6).
constexpr int32 ClothSphereForwardCells[][ClothSphereCellValence] = {
    {0, 0, 1},  {0, 1, -1}, {0, 1, 0}, {0, 1, 1},  {1, -1, -1}, {1, -1, 0}, {1, -1, 1},
    {1, 0, -1}, {1, 0, 0},  {1, 0, 1}, {1, 1, -1}, {1, 1, 0},   {1, 1, 1}};

// UE FMath::RoundUpToPowerOfTwo(N)다(N ≥ 1).
usize ClothSphereRoundUpToPowerOfTwo(usize value) noexcept {
    usize result = 1;
    while (result < value) {
        result <<= 1;
    }

    return result;
}

// int32 성분의 wrap 덧셈이다(UE VectorIntAdd).
int32 ClothSphereWrapAdd(int32 a, int32 b) noexcept {
    return static_cast<int32>(static_cast<uint32>(a) + static_cast<uint32>(b));
}

bool ClothSphereSameCell(const Array<int32>& cells, usize element,
                         const int32 (&key)[ClothSphereCellValence]) noexcept {
    const usize base = element * ClothSphereCellValence;
    return cells[base] == key[0] && cells[base + 1] == key[1] && cells[base + 2] == key[2];
}

// 좁은 시험을 지난 쌍을 붙인다. 용량을 넘으면 ArrayGrowthCapacity 규칙으로 늘린다.
Result<void> ClothSphereAddPair(const ClothSolverState& state, ClothSelfCollisionSpheres& spheres,
                                uint32 first, uint32 second) noexcept {
    if (state.invM[first] + state.invM[second] < ClothSphereMinCombinedMass) {
        return Result<void>::Success();
    }

    if (auto grown = spheres.pairs.TryEnsureCapacity(spheres.pairs.Size() + ClothSpherePairValence);
        !grown) {
        return grown;
    }

    (void)spheres.pairs.TryPushBack(first);
    (void)spheres.pairs.TryPushBack(second);
    return Result<void>::Success();
}

// element에서 시작하는 버킷 사슬의 원소 가운데 열쇠가 key인 것마다 쌍 (this, 그 원소)를 붙인다.
Result<void> ClothSphereAddChain(const ClothSolverState& state, ClothSelfCollisionSpheres& spheres,
                                 uint32 thisParticle, int32 element,
                                 const int32 (&key)[ClothSphereCellValence]) noexcept {
    for (; element != ClothSphereNone; element = spheres.next[static_cast<usize>(element)]) {
        if (ClothSphereSameCell(spheres.cells, static_cast<usize>(element), key)) {
            if (auto added = ClothSphereAddPair(state, spheres, thisParticle,
                                                spheres.particles[static_cast<usize>(element)]);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

usize ClothSphereBucket(const ClothSelfCollisionSpheres& spheres,
                        const int32 (&key)[ClothSphereCellValence]) noexcept {
    const uint32 hash = ClothSelfCollisionHash(key[0], key[1], key[2]);
    return static_cast<usize>(hash) & (spheres.heads.Size() - 1);
}

} // namespace

int32 ClothSseRoundToInt32(float value) noexcept {
    // SSE cvtss2si·cvtps2dq: 범위 밖·NaN은 INT32_MIN(integer indefinite), 안이면 짝수 반올림이다.
    int32 rounded = NumericLimits<int32>::Min();
    if (value >= -ClothSphereIntRange && value < ClothSphereIntRange) {
        const float floored = math::Floor(value);
        rounded = static_cast<int32>(floored);
        const float fraction = value - floored;
        if (fraction > ClothSphereHalf || (fraction == ClothSphereHalf && (rounded & 1) != 0)) {
            ++rounded;
        }
    }

    return rounded;
}

int32 ClothSelfCollisionCell(float position, float cellSize) noexcept {
    const float t = position / cellSize;
    const float u = t + (t - ClothSphereHalf);
    return ClothSseRoundToInt32(u) >> 1;
}

uint32 ClothSelfCollisionHash(int32 x, int32 y, int32 z) noexcept {
    return (static_cast<uint32>(x) * ClothSphereHashX) ^
           (static_cast<uint32>(y) * ClothSphereHashY) ^
           (static_cast<uint32>(z) * ClothSphereHashZ) ^ ClothSphereHashLod;
}

Result<void> BuildLodSelfCollisionSpheres(ClothSolverLod& lod, const ClothConfig& config,
                                          const ClothSimMesh& mesh) noexcept {
    ClothSelfCollisionSpheres& spheres = lod.selfCollisionSpheres;
    const Array<int32>& vertices = mesh.selfCollisionVertices;
    if (!config.useSelfCollisionSpheres || config.useSelfCollisions || vertices.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize count = vertices.Size();
    if (auto resized = spheres.particles.TryResize(count); !resized) {
        return resized;
    }

    for (usize i = 0; i < count; ++i) {
        spheres.particles[i] = lod.offset + static_cast<uint32>(vertices[i]);
    }

    if (auto resized = spheres.cells.TryResize(count * ClothSphereCellValence); !resized) {
        return resized;
    }

    if (auto resized = spheres.next.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = spheres.heads.TryResize(ClothSphereRoundUpToPowerOfTwo(count)); !resized) {
        return resized;
    }

    if (auto reserved = spheres.pairs.TryReserve(count * ClothSphereExpectedPairsPerEntry *
                                                 ClothSpherePairValence);
        !reserved) {
        return reserved;
    }

    // 12.3.1절: R = FMath::Max(r, 0)((0 < r) ? r : 0 — NaN·−0은 +0)다.
    spheres.radius =
        0.0f < config.selfCollisionSphereRadius ? config.selfCollisionSphereRadius : 0.0f;
    spheres.enabled = true;
    return Result<void>::Success();
}

Result<void> InitSelfCollisionSpheres(const ClothSolverState& state,
                                      ClothSelfCollisionSpheres& spheres,
                                      float stiffness) noexcept {
    spheres.pairs.Clear();
    const float diameter = 2.0f * spheres.radius;
    const float diameterSquared = diameter * diameter;
    // 12.3.3절 2·3: k ≤ 0이면 끝이다. D² = 0(D = 0, 또는 아주 작은 R로 underflow)이면 모든 쌍이
    // 적용에서 빠지므로 찾지 않는다(개정 85).
    if (stiffness <= 0.0f || diameterSquared == 0.0f) {
        return Result<void>::Success();
    }

    for (int32& head : spheres.heads) {
        head = ClothSphereNone;
    }

    // 12.3.3절 5: 항목 차례로 칸을 정하고 버킷 앞에 넣는다.
    const usize count = spheres.particles.Size();
    const usize mask = spheres.heads.Size() - 1;
    for (usize i = 0; i < count; ++i) {
        const Vec3& position = state.x[spheres.particles[i]];
        const usize base = i * ClothSphereCellValence;
        spheres.cells[base] = ClothSelfCollisionCell(position.x, diameter);
        spheres.cells[base + 1] = ClothSelfCollisionCell(position.y, diameter);
        spheres.cells[base + 2] = ClothSelfCollisionCell(position.z, diameter);
        const usize bucket =
            static_cast<usize>(ClothSelfCollisionHash(spheres.cells[base], spheres.cells[base + 1],
                                                      spheres.cells[base + 2])) &
            mask;
        spheres.next[i] = spheres.heads[bucket];
        spheres.heads[bucket] = static_cast<int32>(i);
    }

    // 12.3.3절 6: 같은 칸의 사슬 뒤 원소, 그다음 앞쪽 이웃 13칸이다.
    for (usize i = 0; i < count; ++i) {
        const uint32 thisParticle = spheres.particles[i];
        const usize base = i * ClothSphereCellValence;
        const int32 key[ClothSphereCellValence] = {spheres.cells[base], spheres.cells[base + 1],
                                                   spheres.cells[base + 2]};
        if (auto added = ClothSphereAddChain(state, spheres, thisParticle, spheres.next[i], key);
            !added) {
            return added;
        }

        for (const auto& offset : ClothSphereForwardCells) {
            const int32 neighbor[ClothSphereCellValence] = {ClothSphereWrapAdd(key[0], offset[0]),
                                                            ClothSphereWrapAdd(key[1], offset[1]),
                                                            ClothSphereWrapAdd(key[2], offset[2])};
            const int32 head = spheres.heads[ClothSphereBucket(spheres, neighbor)];
            if (auto added = ClothSphereAddChain(state, spheres, thisParticle, head, neighbor);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void ApplySelfCollisionSpheres(ClothSolverState& state, const ClothSelfCollisionSpheres& spheres,
                               float stiffness) noexcept {
    const float diameter = 2.0f * spheres.radius;
    const float diameterSquared = diameter * diameter;
    const usize count = spheres.pairs.Size();
    for (usize c = 0; c < count; c += ClothSpherePairValence) {
        const uint32 i1 = spheres.pairs[c];
        const uint32 i2 = spheres.pairs[c + 1];
        const float inverseMass1 = state.invM[i1];
        const float inverseMass2 = state.invM[i2];
        const float combinedMass = inverseMass1 + inverseMass2;
        const Vec3 difference = state.p[i1] - state.p[i2];
        const float distanceSquared = difference.LengthSquared();
        // 12.3.4절 3·4: 겹치지 않으면 건너뛴다. 거리 0은 방향이 없어 건너뛴다(CXD27 — UE는 NaN).
        if (distanceSquared >= diameterSquared || distanceSquared == 0.0f) {
            continue;
        }

        const float distance = math::Sqrt(distanceSquared);
        const Vec3 delta =
            ((stiffness * (distance - diameter)) * difference) / (combinedMass * distance);
        if (inverseMass1 > 0.0f) {
            state.p[i1] -= inverseMass1 * delta;
        }

        if (inverseMass2 > 0.0f) {
            state.p[i2] += inverseMass2 * delta;
        }
    }
}

} // namespace rocks::cloth_solver
