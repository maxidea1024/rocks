#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Placement/FoliageTraceSegment.h>
#include <FoliageTools/Search/FoliageFoundInstance.h>
#include <FoliageTools/Search/FoliageInstanceGrid.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Stroke/FoliageStroke.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <FoliageTools/Surface/FoliageSurfaceItem.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <FoliageTools/Surface/FoliageTerrainWeights.h>
#include <FoliageTools/Surface/FoliageVertexColors.h>

#include "FoliageStrokeEdits.h"

namespace rocks {

// FoliageStroke의 내부다(Docs/Design/Foliage 9.7절).
struct FoliageStroke::State {
    // 규칙을 모두 지난 자리다.
    struct Candidate {
        FoliageSurfaceHit hit;
        // 기울기와 맞춤에 쓰는 법선이다. 둘레를 섞은 것일 수 있다.
        Vec3d normal{0.0, 0.0, 1.0};
        ObjectHandle level;
        // 가중치 묶음이다(FoliagePlacementRules::WeightBucket).
        usize bucket = 0;
    };

    // 이번에 뽑은 후보들의 자리다. 후보끼리 radius를 지킨다.
    struct CandidateSpacing {
        Vec3d origin{};
        FoliageInstanceGrid grid;
    };

    // 이미 찾은 칸이다.
    struct KnownCell {
        ObjectHandle level;
        IntVec2 cell{};
        // FoliageCellComponent다.
        ObjectHandle component;
    };

    struct BaseKey {
        ObjectHandle cell;
        uint32 base = 0;

        bool operator==(const BaseKey&) const noexcept = default;
    };

    struct BaseKeyHash {
        uint64 operator()(const BaseKey& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.cell), key.base);
        }
    };

    // 칸마다 모은 새 식생이다.
    struct NewInstances {
        ObjectHandle cell;
        Array<FoliageInstance> instances{FoliageAllocator()};
    };

    State(World& ownerWorld, FoliageChangeSink& changeSink, FoliageInstanceSearch& instanceSearch,
          FoliagePaintSettings&& paintSettings, uint64 seed) noexcept;

    // 고친 것을 되돌리고 만든 칸을 지운다.
    void Revert() noexcept;

    // --- 칠하기(FoliageStrokePaint.cpp) ---

    Result<FoliageStrokeOutcome> Paint(const FoliagePaintType& type,
                                       const FoliageBrush& brush) noexcept;
    Result<FoliageStrokeOutcome> PlaceOne(const FoliagePaintType& type,
                                          const FoliageBrush& brush) noexcept;
    // 붓 안에 desired개가 되도록 채운다. search는 이미 이 붓에 맞춰져 있고 existing은 붓 안의
    // 것이다.
    Result<FoliageStrokeOutcome> FillBrush(const FoliagePaintType& type, const FoliageBrush& brush,
                                           usize desired,
                                           Span<const FoliageFoundInstance> existing) noexcept;
    // segment에서 놓을 자리를 찾는다. 규칙에 맞지 않으면 거짓이다.
    Result<bool> FindCandidate(const FoliagePaintType& type, const FoliageTraceSegment& segment,
                               double spacing, CandidateSpacing& others, Candidate& out,
                               FoliageStrokeOutcome& outcome) noexcept;
    // position이 놓은 식생과 others에서 spacing(0보다 크다)보다 멀면 others에 더하고 참이다.
    Result<bool> TakeSpace(const Vec3d& position, double spacing,
                           CandidateSpacing& others) noexcept;
    // 정점 색의 규칙이다. 색을 보지 않는 종류나 색이 없는 면이면 참이다. 오류: 메시를 아직 읽는 중
    // NotReady.
    Result<bool> AcceptsColor(const FoliagePaintType& type, const FoliageSurfaceHit& hit) noexcept;
    // 지형 가중치의 규칙이다. bucket에 가중치 묶음을 적는다.
    Result<bool> AcceptsLayers(const FoliagePaintType& type, const FoliageSurfaceHit& hit,
                               usize& bucket) noexcept;
    // existing을 가중치 묶음마다 센다.
    Result<void> CountBuckets(const FoliagePaintType& type,
                              Span<const FoliageFoundInstance> existing,
                              Span<usize> counts) noexcept;
    // 후보마다 크기와 회전을 뽑아 칸에 더한다.
    Result<void> Place(const FoliagePaintType& type, Span<const Candidate> candidates,
                       FoliageStrokeOutcome& outcome) noexcept;
    // 후보 하나를 collected의 제 칸에 넣는다. 충돌 검사에서 떨어지면 넣지 않는다.
    Result<void> PlaceCandidate(const FoliagePaintType& type, const Candidate& candidate,
                                Array<NewInstances>& collected) noexcept;

    // --- 지우기(FoliageStrokeErase.cpp) ---

    Result<FoliageStrokeOutcome> Erase(const FoliagePaintType& type,
                                       const FoliageBrush& brush) noexcept;
    // found가 kept개보다 많으면 넘는 것의 pressure만큼을 지운다.
    Result<void> Thin(Span<const FoliageFoundInstance> found, usize kept, float pressure,
                      FoliageStrokeOutcome& outcome) noexcept;
    Result<FoliageStrokeOutcome> EraseOnActor(const FoliagePaintType& type,
                                              ObjectHandle actor) noexcept;
    // found 가운데 count개를 무작위로 골라 지운다. 필터와 레벨이 허락하는 것만 고른다.
    Result<void> RemoveRandom(Span<const FoliageFoundInstance> found, usize count,
                              FoliageStrokeOutcome& outcome) noexcept;
    Result<void> RemoveAll(Span<const FoliageInstanceKey> keys) noexcept;

    // --- 다시 적용(FoliageStrokeReapply.cpp) ---

    enum class ReapplyVerdict : uint8 {
        Kept,
        Changed,
        Removed,
        // 메시를 읽는 중이라 다음에 다시 본다.
        Waiting
    };

    // 식생 하나를 다시 적용하는 동안의 값이다.
    struct ReapplyTarget {
        FoliageInstanceKey key;
        FoliageInstance before;
        FoliageInstance after;
        // 칸의 월드 변환이다.
        Transform cell;
        // 땅에 닿는 자리다. ground는 칸 공간, worldGround는 월드다.
        Vec3d ground{};
        Vec3d worldGround{};
        // 식생 자신이다. 질의에서 뺀다.
        FoliageSurfaceItem self;
        // 회전이 바뀌어 법선에 다시 맞춰야 하는지다.
        bool realigns = false;
    };

    Result<FoliageStrokeOutcome> Reapply(const FoliagePaintType& type,
                                         const FoliageBrush& brush) noexcept;
    Result<void> ReapplyDensity(const FoliagePaintType& type, const FoliageBrush& brush,
                                FoliageStrokeOutcome& outcome) noexcept;
    // removing은 이번에 지우기로 한 식생이다.
    Result<ReapplyVerdict> ReapplyTo(const FoliagePaintType& type, const FoliageInstanceKey& key,
                                     const FoliageBrush& brush,
                                     HashSet<FoliageInstanceKey>& removing) noexcept;
    Result<ReapplyTarget> ReadTarget(const FoliageInstanceKey& key) noexcept;
    // 난수로 정하는 값(yaw, pitch, 크기, zOffset)과 법선 맞춤 여부를 정한다.
    void RandomizeTarget(const FoliagePaintType& type, ReapplyTarget& target) noexcept;
    // 바닥이 필요한 항목이다.
    Result<ReapplyVerdict> ReapplySurface(const FoliagePaintType& type,
                                          ReapplyTarget& target) noexcept;
    Result<bool> KeepsSpace(const FoliagePaintType& type, const ReapplyTarget& target,
                            const FoliageBrush& brush,
                            HashSet<FoliageInstanceKey>& removing) noexcept;
    Result<bool> StillFits(const FoliagePaintType& type, const ReapplyTarget& target) noexcept;

    // --- 채우기(FoliageStrokeFill.cpp) ---

    Result<uint64> EstimateFill(const FoliagePaintType& type, ObjectHandle actor) noexcept;
    Result<FoliageStrokeOutcome> FillActor(const FoliagePaintType& type,
                                           ObjectHandle actor) noexcept;

    // --- 칸과 바닥(FoliageStrokeCells.cpp) ---

    // 칸이 든 Level을 고칠 수 있는지다.
    bool CanEditCell(ObjectHandle cell) noexcept;

    // hit에 놓는 식생이 들어갈 Level이다.
    ObjectHandle LevelFor(const FoliageSurfaceHit& hit) const noexcept;
    // position을 받는 칸의 FoliageCellComponent다. 없으면 만든다.
    Result<ObjectHandle> CellAt(ObjectHandle level, const Vec3d& position) noexcept;
    // base를 칸의 바닥 표에 넣고 번호를 준다. 바닥이 없으면 FoliageInstance::NoBase다.
    Result<uint32> BaseNumber(ObjectHandle cell, ObjectHandle level,
                              const FoliageSurfaceBase& base) noexcept;
    // 식생이 놓인 바닥의 컴포넌트다. 바닥이 없거나 찾지 못하면 null이다.
    Result<ObjectHandle> BaseOf(const FoliageInstanceKey& key) noexcept;

    World& world;
    FoliageChangeSink& sink;
    FoliageInstanceSearch& search;
    FoliagePaintSettings settings;
    RandomStream random;
    FoliageSurfaceTracer tracer;
    FoliageVertexColors colors;
    FoliageTerrainWeights weights;
    FoliageStrokeEdits edits;
    Array<KnownCell> cells{FoliageAllocator()};
    // 이 획이 만든 칸 Actor다.
    Array<ObjectHandle> spawnedCells{FoliageAllocator()};
    HashMap<BaseKey, ObjectHandle, BaseKeyHash> bases{FoliageAllocator()};
    // 이 획이 이미 다시 적용한 식생이다.
    HashSet<FoliageInstanceKey> reapplied{FoliageAllocator()};
    // 다시 적용하는 동안 search가 맞춰진 구의 반지름이다. 가운데는 붓이다.
    double reapplyReach = 0.0;
};

} // namespace rocks
