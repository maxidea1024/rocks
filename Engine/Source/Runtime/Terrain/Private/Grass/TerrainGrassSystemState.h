#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Terrain/Grass/TerrainGrassConsoleValues.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassCandidate.h"
#include "TerrainGrassEntry.h"
#include "TerrainGrassExclusion.h"
#include "TerrainGrassFrame.h"
#include "TerrainGrassHoldJudgement.h"
#include "TerrainGrassHoldList.h"
#include "TerrainGrassJob.h"
#include "TerrainGrassProxy.h"
#include "TerrainGrassTypeCache.h"

namespace rocks {

class RenderSceneSubsystem;

// TerrainGrassSystem의 상태와 Tick의 단계다. World를 바꾸는 일은 모두 Tick 안에서 한다: 등록
// hook이나 통지는 번호만 바꾼다.
struct TerrainGrassSystem::State {
    // 다시 읽을 component다.
    struct Note {
        Guid terrain{};
        IntVec2 key;
    };

    uint64 NextSerial() noexcept {
        return ++serial;
    }

    // --- 입력 맞추기(TerrainGrassSystem.cpp) ---

    // 알림 온 component의 입력을 다시 읽는다.
    void ReadNotes(World& world, TerrainWorldSubsystem& terrains) noexcept;
    void ReadComponent(World& world, TerrainWorldSubsystem& terrains, const Note& note) noexcept;
    // 색인에서 빠진 component의 항목을 지운다.
    void DropGoneEntries(World& world, TerrainWorldSubsystem& terrains) noexcept;
    // 사라진 주인의 제외 상자를 지운다.
    void DropGoneExclusions(World& world) noexcept;
    // 항목이 있는 지형마다 frame을 만든다.
    void ReadFrames(World& world, TerrainWorldSubsystem& terrains) noexcept;
    // 변환을 정하는 지형 Actor(주인, 없으면 첫 region)의 root가 Movable인지다.
    static bool IsMovable(World& world, const TerrainInfo& info) noexcept;
    // 지형의 frame이다. 자리를 모르는 지형이면 nullptr이다.
    const TerrainGrassFrame* FindFrame(const Guid& terrain) const noexcept;
    // 지형 Actor의 값을 읽고 grass Actor의 위치와 숨김을 맞춘다. 읽지 못하면 앞에 읽은 값을 쓰고,
    // 그것도 없으면 실패다.
    Result<TerrainGrassProxy*> VisitProxy(World& world, ObjectHandle proxy,
                                          const TerrainGrassFrame& frame) noexcept;
    // 이번 Tick에 읽지 않은 지형 Actor의 grass Actor를 지운다.
    void DropUnvisitedProxies(World& world) noexcept;
    // (terrain, key) 이상인 첫 자리와, 바로 그 항목이다(없으면 nullptr).
    usize LowerBound(const Guid& terrain, IntVec2 key) const noexcept;
    TerrainGrassEntry* FindEntry(const Guid& terrain, IntVec2 key) const noexcept;
    void RemoveEntry(World& world, usize index) noexcept;
    // 항목마다 지형 Actor와 patch를 맞춘다.
    void RefreshEntries(World& world) noexcept;

    // --- 배치(TerrainGrassSystemPatches.cpp) ---

    // entry의 patches를 입력에 맞춘다. 바뀐 것이 없으면 아무것도 하지 않는다. 실패하면 다음 Tick에
    // 다시 한다.
    Result<void> RefreshPatches(World& world, TerrainGrassEntry& entry,
                                const TerrainGrassProxy& proxy,
                                const TerrainGrassFrame& frame) noexcept;
    // binding 하나의 patch들을 고친다.
    Result<void> RefreshGrass(World& world, TerrainGrassEntry& entry,
                              const TerrainGrassProxy& proxy, const TerrainGrassFrame& frame,
                              const TerrainGrassTypeBinding& binding) noexcept;
    // 이름과 variety가 같은 patch를 next로 고치거나, 없으면 더한다.
    Result<void> RefreshVariety(World& world, TerrainGrassEntry& entry,
                                TerrainGrassPatch&& next) noexcept;
    // 구역을 거리로 나눈다: 놓을 후보를 카메라 몫과 쥔 몫으로 모으고, 지울 것을 고르고, 다 놓인
    // patch를 보인다.
    void VisitSections(World& world) noexcept;
    // 놓았거나 놓는 중인 구역이 있으면 참이다.
    bool VisitPatch(World& world, usize entryIndex, usize patchIndex,
                    const TerrainGrassFrame& frame) noexcept;
    // 구역에 닿는 제외 상자의 해시를 새로 구한다. out이 있으면 상자도 담는다(실패하면 거짓).
    bool GatherBoxes(const TerrainGrassEntry& entry, const TerrainGrassPatch& patch, usize section,
                     const TerrainGrassFrame& frame, uint64& hash,
                     Array<Box<double>>* out) const noexcept;

    // 카메라 몫을 먼저, 그다음 쥔 몫을 같은 상한으로 따로 시작한다.
    void StartJobs(World& world) noexcept;
    // 한 몫의 가까운 후보부터 작업을 시작한다.
    void StartShare(World& world, Span<const TerrainGrassCandidate> share, bool isHeld) noexcept;
    Result<void> StartJob(World& world, const TerrainGrassCandidate& candidate,
                          const TerrainGrassFrame& frame, bool isHeld) noexcept;
    // 끝난 작업을 받는다. 새로 놓은 결과는 한 번에 몫마다 하나만 넣는다. 도는 동안 입력이 바뀐
    // 결과도 넣는다: 앞의 것보다 새것이고, 다음 Tick에 새 입력으로 다시 놓는다.
    void AcceptJobs(World& world) noexcept;
    // 결과 하나를 넣는다. 넣을 곳이 사라졌으면 버리고 거짓이다.
    bool AcceptJob(World& world, TerrainGrassJob& job) noexcept;
    // 작업을 기다리는 구역과 그 patch다. 그새 없어졌거나 다시 나뉘었으면 거짓이다.
    bool FindJobTarget(const TerrainGrassJob& job, TerrainGrassEntry*& entry,
                       TerrainGrassPatch*& patch, TerrainGrassSection*& section) const noexcept;
    Result<void> PlaceSection(World& world, TerrainGrassEntry& entry, TerrainGrassPatch& patch,
                              TerrainGrassSection& section, TerrainGrassJob& job,
                              const TerrainGrassFrame& frame) noexcept;
    Result<ObjectHandle> EnsureActor(World& world, TerrainGrassEntry& entry,
                                     const TerrainGrassFrame& frame) noexcept;
    // 멀어진 구역 하나를 지운다.
    void ExpireSection(World& world) noexcept;
    // 메시를 읽은 컴포넌트에서 메시의 bounds를 배운다.
    Optional<ComponentBounds> MeshBoundsOf(World& world, const TerrainGrassPatch& patch) noexcept;

    // --- 쥔 자리의 판정(TerrainGrassSystemHolds.cpp) ---

    // 쥔 자리마다 상태와 오류를 정한다. Tick의 끝에 부른다.
    void JudgeHolds(World& world) noexcept;
    // location(world)에 카메라가 있으면 보이는 entry의 구역을 모두 본다. scene이 null이면 메시는
    // 보지 않는다.
    void JudgeEntry(World& world, const RenderSceneSubsystem* scene, const TerrainGrassEntry& entry,
                    const Vec3d& location, TerrainGrassHoldJudgement& out) noexcept;
    void JudgeSection(World& world, const RenderSceneSubsystem* scene,
                      const TerrainGrassPatch& patch, const TerrainGrassSection& section,
                      TerrainGrassHoldJudgement& out) noexcept;

    // --- 컴포넌트 ---

    void ApplyHoldout(World& world, const TerrainGrassPatch& patch, bool holdout) noexcept;
    // 놓은 컴포넌트가 모두 지금의 terrain.grass.ray_tracing을 따르게 한다.
    void ApplyRayTracing(World& world) noexcept;
    void RetireSections(World& world, TerrainGrassPatch& patch) noexcept;
    void RevealSections(World& world, TerrainGrassPatch& patch) noexcept;
    void ClearPatch(World& world, TerrainGrassPatch& patch) noexcept;
    void ClearEntry(World& world, TerrainGrassEntry& entry) noexcept;
    void ClearAll(World& world) noexcept;
    // 도는 작업을 모두 거두거나 기다린다.
    void FinishJobs() noexcept;

    // 할당 실패를 한 번 알린다. 다음에 성공하면 다시 알릴 수 있다.
    void ReportFailure(ErrorCode error) noexcept;

    // 이 상태를 가진 World다.
    World* owner = nullptr;
    // 쥔 자리들이다. Initialize부터 있다.
    SharedPtr<TerrainGrassHoldList> holds;

    TerrainGrassTypeCache types;
    // (terrain, key) 순서다.
    Array<UniquePtr<TerrainGrassEntry>> entries{TerrainAllocator()};
    HashMap<ObjectHandle, TerrainGrassProxy> proxies{TerrainAllocator()};
    Array<Note> notes{TerrainAllocator()};
    // 알림을 적지 못했다: 다음 Tick에 색인 전체를 다시 읽는다.
    bool readAll = false;
    // Tick이 돌고 있다. 화면에 그리지 않는 World(서버)에서는 거짓이고, 그동안 알림을 쌓지 않는다.
    bool running = false;

    Array<TerrainGrassExclusion> exclusions{TerrainAllocator()};
    // 제외 상자나 지형의 위치가 바뀔 때마다 새 번호다.
    uint64 exclusionsSerial = 0;

    Array<UniquePtr<TerrainGrassJob>> jobs{TerrainAllocator()};
    // Tick 하나의 임시 목록이다.
    Array<TerrainGrassFrame> frames{TerrainAllocator()};
    // None이 아니면 frames에 빠진 지형이 있고 그 까닭이다. 그 지형의 grass를 지우지 않는다.
    ErrorCode framesError = ErrorCode::None;
    Array<TerrainGrassCandidate> candidates{TerrainAllocator()};
    // 쥔 자리가 필요한 구역이다. 거리도 쥔 자리에서 잰다. candidates에도 있을 수 있다.
    Array<TerrainGrassCandidate> heldCandidates{TerrainAllocator()};
    // 이번 Tick에 지울 구역 가운데 가장 오래 멀었던 것이다.
    TerrainGrassCandidate expired;
    uint64 expiredFrame = 0;
    bool hasExpired = false;

    TerrainGrassConsoleValues console;
    // 콘솔 값을 한 번이라도 읽었다. 이 World보다 먼저 부른 flush는 할 일이 아니다.
    bool hasConsole = false;
    // 배치에 드는 콘솔 값이나 grass 종류가 바뀔 때마다 새 번호다.
    uint64 settingsSerial = 1;
    bool prioritized = false;
    bool flushRequested = false;
    bool failureReported = false;

    uint64 serial = 1;
    double time = 0.0;
    uint64 frame = 0;
    int32 skippedFrames = 0;
    TerrainGrassSystemStats stats;
};

} // namespace rocks
