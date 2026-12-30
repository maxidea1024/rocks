#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Grass/TerrainGrassPlane.h>
#include <Terrain/Grass/TerrainNamedGrassType.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Grass/TerrainGrassBuildSummary.h>
#include <TerrainEditor/Grass/TerrainGrassMapResult.h>
#include <TerrainEditor/Grass/TerrainGrassOutdated.h>

namespace rocks {

class ProgressScope;
class TerrainCollisionMap;
class TerrainGrassMapRenderer;
class TerrainGrassMaterialSource;
class TerrainInfo;
class TerrainWorldSubsystem;
class World;
struct TerrainGrassMaterial;

namespace editor {
class TransactionHistory;
struct PackageDirtyState;
} // namespace editor

// 편집 World의 낡은 grass map을 찾아 다시 만들고 component에 저장한다(Docs/Design/Terrain 6.8.2절
// "에디터에서 만들기" — UE FLandscapeGrassMapsBuilder, ULandscapeSubsystem::BuildGrassMaps).
// 낡았는지는 생성 키(TerrainGrassMapKey)와 자리의 해시로 본다. map은 다른 데이터에서 계산한 값이라,
// 넣어도 undo 기록에 들지 않고 레벨을 dirty로 만들지 않는다. 머티리얼만 바뀐 레벨은 MarkUnsaved로
// dirty로 만든다.
//
// 같은 그림에서 충돌을 바꾸는 값(TerrainCollisionMap — 4.7절: 물리 머티리얼 번호와 WPO가 옮긴
// 높이)도 만들어 함께 저장한다. 그 값이 바뀐 component는 Collision 병합을 예약하고, 부르는 쪽은
// TakeCollisionRequested를 보고 병합 처리기에 알린다.
//
// Tick마다 조금씩 한다: 바뀐 것이 있을 때만 훑고, 해시는 몇 개씩 계산하고, 한 번에 몇 개만 그린다.
// 카메라에 가까운 것부터다. Transaction이 열려 있거나 끄는 중이면 쉰다. 병합이나 렌더 자료의 예약이
// 남은 지형도 그것이 끝날 때까지 미룬다. spline 갱신의 예약은 기다리지 않는다: 실패한 갱신은
// 예약으로 남고, 갱신이 weight를 바꾸면 키가 달라져 다시 만든다.
//
// 사용 예(편집 World 서비스):
//   TerrainGrassBuilder grass(world, history, materials);
//   grass.SetRenderer(&renderer);
//   merge.Tick();
//   grass.Tick();              // 매 프레임
//   if (grass.TakeCollisionRequested()) { merge.NoticeRequests(); }
//   grass.ProcessBeforeSave(); // 레벨을 저장하기 직전
//
// 수명: world, history, materials, 렌더러를 빌린다. World가 끝나기 전에 부순다. 스레드: 게임 스레드
// 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainGrassBuilder final {
public:
    TerrainGrassBuilder(World& world, editor::TransactionHistory& history,
                        TerrainGrassMaterialSource& materials) noexcept;
    ~TerrainGrassBuilder();

    TerrainGrassBuilder(const TerrainGrassBuilder&) = delete;
    TerrainGrassBuilder& operator=(const TerrainGrassBuilder&) = delete;

    // 그리는 쪽을 바꾼다. 앞의 것에 시작한 요청은 버린다. null이거나 World를 그릴 수 없으면 grass를
    // 내지 않는 머티리얼의 map만 지우고, 낡은 map은 그대로 둔다.
    void SetRenderer(TerrainGrassMapRenderer* renderer) noexcept;

    // 한 번에 그리는 component 수다(1 이상 — 콘솔 변수 terrain.grass.map.max_rendering).
    void SetMaxRendering(uint32 count) noexcept;

    // Finish가 렌더러의 읽기를 기다리는 한도다: 남은 수가 이 시간 동안 그대로면 그만둔다. 처음 값은
    // 10분이고, 0이면 나아가지 않은 첫 Wait에서 그만둔다.
    void SetLoadingStallLimit(uint32 milliseconds) noexcept;

    // 끝난 결과를 저장하고 다음 일을 한다. 매 프레임 부른다.
    void Tick() noexcept;

    // 앞서 물은 뒤 Collision 병합을 예약했는지다. Tick이나 Finish, ProcessBeforeSave 뒤에 묻는다.
    bool TakeCollisionRequested() noexcept;

    // 한동안 Tick이 오지 않는다(에디터의 Tryout). 남은 일이 있어도 World가 프레임을 더 요구하지
    // 않게 한다. 다음 Tick이 이어 간다.
    void Suspend() noexcept;

    // 아직 견주거나 그릴 component 수다. 병합이나 머티리얼의 저장을 기다리는 것과 그릴 수 없는 것은
    // 세지 않는다.
    usize PendingCount() const noexcept;

    // 렌더러가 있고 World를 그릴 수 있는지다.
    bool CanRender() const noexcept;

    // 다시 만들거나 저장할 map의 수다: 낡은 map과, 넣은 뒤 레벨을 저장하지도 dirty로 만들지도 않은
    // map이다. 아직 견주지 않은 것과 머티리얼을 기다리는 것은 세지 않는다.
    usize OutdatedCount() const noexcept;

    // 아직 견주지 않아 낡았는지 모르는 component 수다.
    usize UncheckedCount() const noexcept;

    // 머티리얼에 저장하지 않은 편집이 있거나 머티리얼을 읽지 못해 견줄 수 없는 component 수다.
    usize WaitingCount() const noexcept;

    // 만들어야 할 map이 남은 component를 지형 순서로 out에 담는다(먼저 비운다). 오류: 할당
    // 실패(out은 앞의 것만 담는다).
    Result<void> CollectOutdated(Array<TerrainGrassOutdated>& out) const noexcept;

    // 넣은 뒤 저장하지 않은 map이 있는 패키지를 dirty로 만들고 그 map의 수를 준다. undo 기록에는
    // 들지 않는다. Transaction이 열려 있으면 아무것도 하지 않고 0이다.
    usize MarkUnsaved() noexcept;

    // 낡지 않은 map까지 모두 다시 만들게 한다. 텍스처처럼 생성 키가 따르지 않는 것을 고쳤을 때
    // 쓴다. 앞서 실패한 것도 다시 한다. 편집 중이거나 component를 훑지 못했으면 다음에 훑을 때
    // 시작한다.
    void RebuildAll() noexcept;

    // 남은 일을 이 호출 안에서 끝낸다. 진행 창을 띄우고 취소할 수 있다. Transaction이 열려 있으면
    // 시작하지 않는다.
    TerrainGrassBuildSummary Finish() noexcept;

    // 저장 직전에 부른다. Finish 뒤 낡은 map이 남았으면 수와 처음 몇 곳을 Warning 하나로 알린다.
    // 저장은 막지 않는다. 여러 레벨을 한 번에 저장할 때는 첫 호출이 모두 만들고, 사용자가
    // 취소했으면 다음 Tick까지 다시 묻지 않는다.
    void ProcessBeforeSave() noexcept;

private:
    enum class State : uint8 {
        // 생성 키를 견줘야 한다.
        Unchecked,
        // 지금 입력으로 만든 map이 있거나, 머티리얼에서 만들 것이 없다.
        Current,
        // 머티리얼을 저장하지 않았거나 읽지 못해 견줄 수 없다.
        Waiting,
        // 그려야 한다.
        Outdated,
        // 그리는 중이다(ticket).
        Rendering,
        // 지금은 그릴 수 없다. 이따금 다시 묻는다.
        Hidden,
        // 그리지 못했다. 입력이 바뀔 때까지 다시 하지 않는다.
        Failed,
    };

    // 요청할 때의 입력이다. 결과와 함께 저장한다.
    struct Capture {
        ContentHash key{};
        ContentHash placement{};
        int32 componentSizeQuads = 0;
        uint32 weightCount = 0;
        uint64 mergedRevision = 0;
        bool bakesHeight = false;
        // 물리 머티리얼 출력의 순서다. 비면 번호를 청하지 않았다.
        Array<AssetId> physicalMaterials{TerrainAllocator()};
        // 결과를 채울 평면과 그 셰이더 출력 번호다.
        Array<TerrainGrassPlane> planes{TerrainAllocator()};
        Array<uint32> indices{TerrainAllocator()};
        Array<TerrainNamedGrassType> types{TerrainAllocator()};
        Array<uint8> holeWeights{TerrainAllocator()};
    };

    struct Entry {
        ObjectHandle component{};
        // component의 지형 Actor다.
        ObjectHandle proxy{};
        // terrains_의 자리다.
        usize terrain = 0;
        // 지형 안의 component 칸이다(로그용).
        IntVec2 cell{};
        AssetId material{};
        ContentHash materialHash{};
        uint64 mergedRevision = 0;
        ContentHash placement{};
        ContentHash key{};
        // 지형이 머티리얼의 높이를 충돌에 굽는다(bakeMaterialPositionOffsetIntoCollision).
        bool bakesHeight = false;
        // 저장한 충돌 값이 바뀌었다. 충돌을 다시 만들지는 RequestCollision이 견준다.
        bool isCollisionChanged = false;
        // 충돌을 예약하지 못해 Error를 남겼다. 예약할 때까지 다시 알리지 않는다.
        bool isCollisionFailed = false;
        // key가 지금 mergedRevision과 materialHash, bakesHeight의 것이다.
        bool isKeyed = false;
        // 키가 같아도 다시 만든다(RebuildAll).
        bool isForced = false;
        // 저장된 map이 지금 입력의 것이다. isForced인 동안만 뜻이 있다.
        bool hasCurrentMap = false;
        State state = State::Unchecked;
        Vec3d center{};
        // 마지막으로 NotReady나 NotFound를 받은 Tick이다. 숨긴 것은 같은 지형 Actor의 다른
        // component가 받은 때도 적는다. 0은 없음이다.
        uint64 triedTick = 0;
        // Finish가 그리지 못하고 돌려받은 횟수다. 한도에 닿으면 그 Finish는 더 요청하지 않는다.
        uint32 retryCount = 0;
        uint64 ticket = 0;
        // map을 넣거나 지웠고, 그때 패키지의 저장 수다. 저장 수가 그대로면 아직 저장하지 않았다.
        bool isMapChanged = false;
        uint64 savesAtChange = 0;
        Capture capture;
    };

    // proxy root의 자리다.
    struct GrassRoot {
        Transform toWorld;
        Transform toLevel;
    };

    struct TerrainState {
        Guid guid{};
        // 병합이나 렌더 자료의 예약이 남았다.
        bool isBusy = false;
    };

    // 이미 알린 grassTypeOverrides의 이름이다.
    struct UnknownOverride {
        ObjectHandle proxy{};
        Name name;
    };

    // 색인에서 읽은 뒤 사라진 객체인지다. 다음에 다시 훑을 때 빠진다.
    static bool IsGone(ErrorCode error) noexcept;
    // 낡지 않은 map의 다시 만들기만 남았는지다.
    static bool IsRebuildLeft(const Entry& entry) noexcept;
    usize CountState(State state) const noexcept;

    // --- TerrainGrassBuilderScan.cpp ---

    // 바뀐 것이 있으면 모든 component를 훑어 entries_를 맞춘다. 할당에 실패하면 Error를 남기고
    // 거짓을 준다. 그때 entries_는 옛 입력의 것일 수 있어 쓰지 않고, 다음 Tick에 다시 훑는다.
    bool ScanIfChanged() noexcept;
    Result<void> Scan(TerrainWorldSubsystem& subsystem) noexcept;
    // terrains_[terrain]의 entries_[first]부터 end 앞까지를 지금 입력에 맞춘다.
    Result<void> ScanTerrain(const TerrainInfo& info, usize first, usize end) noexcept;
    // component와 머티리얼의 지금 입력을 entry에 옮기고 상태를 정한다. root는 proxy의 자리다.
    // 입력이 바뀌었으면 다시 견주게 한다.
    void ScanComponent(const TerrainInfo& info, const GrassRoot& root, Entry& entry) noexcept;
    // 머티리얼의 해시를 entry에 옮기고 참을 준다. 머티리얼을 읽을 수 없으면 Waiting으로, 만들 것이
    // 없으면(NeedsMap) 저장된 map을 지우고 Current로 두고 거짓을 준다.
    bool ApplyMaterial(Entry& entry) noexcept;
    // 그림을 만드는지다(4.7.2절): grass나 물리 머티리얼을 내는 머티리얼이거나, 머티리얼이 있는
    // 지형이 높이를 굽는다. 쿠커가 같은 규칙으로 낡았는지 본다(CookGrassMap).
    static bool NeedsMap(const TerrainGrassMaterial* material, bool bakesHeight) noexcept;
    // 지형의 proxy마다 머티리얼에 없는 grassTypeOverrides 이름을 한 번 알린다. entries는 그 지형의
    // 것이다. 오류: 할당 실패.
    Result<void> WarnUnknownOverrides(const TerrainInfo& info, Span<const Entry> entries) noexcept;
    Result<void> CollectOverrides(ObjectHandle proxy, Span<const Name> known,
                                  Array<UnknownOverride>& found) noexcept;
    // 견주지 않은 component를 저장된 map과 견준다. 생성 키는 많아야 limit개 계산한다.
    void CheckEntries(usize limit) noexcept;
    // 키를 계산한다. 편집 소스를 읽지 못하면 Error를 남기고 Failed로 둔다.
    bool ComputeKey(Entry& entry) noexcept;
    // 만들 것이 없는 component로 둔다.
    void SetNothingToBuild(Entry& entry) noexcept;
    // RebuildAll이 시킨 것을 모든 component에 옮긴다.
    void ForceEntries() noexcept;
    void CompareStored(Entry& entry) noexcept;
    // 예약이 남은 지형을 다시 본다.
    void RefreshBusy() noexcept;

    // --- TerrainGrassBuilder.cpp ---

    bool IsEditing() const noexcept;
    // 낡은 것을 가까운 순으로 maxRendering_개까지 그리기 시작한다. 남는 자리로 숨긴 것을 다시
    // 묻는다.
    void StartRequests() noexcept;
    Entry* NextRequest() noexcept;
    void Start(Entry& entry) noexcept;
    // 숨겼던 지형 Actor가 다시 보이는지(isShown) 하나를 물어 안 것을 나머지 숨긴 component에
    // 옮긴다.
    void SpreadHidden(const Entry& asked, bool isShown) noexcept;
    Result<void> CaptureInputs(Entry& entry, const TerrainGrassMaterial& material) noexcept;
    // 끝난 결과를 모두 저장하고 저장한 수를 준다.
    uint32 TakeResults() noexcept;
    // 결과가 아직 없어 다시 요청하게 둔다.
    void Retry(Entry& entry, State state) noexcept;
    Result<void> StoreResult(Entry& entry, TerrainGrassMapResult& result) noexcept;
    // 결과의 충돌 값이다. 바꾸는 것이 없으면 null이다. 오류: 요청한 뒤 병합 높이가 바뀌었으면
    // NotReady, 어긋난 결과 InvalidArgument, 할당 실패.
    Result<SharedPtr<const TerrainCollisionMap>>
    MakeCollisionMap(const Entry& entry, TerrainGrassMapResult& result) noexcept;
    // 저장한 충돌 값이 충돌 데이터의 것과 다른 component마다 Collision 병합을 예약한다.
    void RequestCollision() noexcept;
    // component의 충돌 데이터가 저장한 충돌 값과 다른 것으로 만들어졌는지다.
    bool IsCollisionOutdated(const TerrainInfo& info, const Entry& entry) noexcept;
    void Fail(Entry& entry, ErrorCode error) noexcept;
    // 저장된 map이 바뀐 것을 적는다.
    void NoteMapChanged(Entry& entry) noexcept;
    // 바뀐 뒤 저장하지 않은 map인지다. 참이면 state는 그 패키지의 상태다.
    bool IsMapUnsaved(const Entry& entry, editor::PackageDirtyState& state) const noexcept;
    void CancelRequest(Entry& entry) noexcept;
    void CancelAll() noexcept;
    usize RenderingCount() const noexcept;
    // 남은 것을 모두 견주고 그린다. summary의 built, isCancelled, isUnknown을 채운다.
    void FinishRequests(ProgressScope& progress, TerrainGrassBuildSummary& summary) noexcept;
    void UpdatePending() noexcept;
    // 지금 상태의 수를 summary에 담는다.
    void CountRemaining(TerrainGrassBuildSummary& summary) const noexcept;
    // 낡은 map의 수와 처음 몇 component의 칸을 알린다.
    void WarnOutdated(const TerrainGrassBuildSummary& summary) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    TerrainGrassMaterialSource& materials_;
    TerrainGrassMapRenderer* renderer_ = nullptr;
    Array<Entry> entries_{TerrainAllocator()};
    Array<TerrainState> terrains_{TerrainAllocator()};
    Array<UnknownOverride> unknownOverrides_{TerrainAllocator()};
    uint32 maxRendering_;
    uint32 loadingStallMilliseconds_;
    uint64 tick_ = 0;
    // 마지막으로 훑은 때의 번호다.
    uint64 scannedInputs_ = 0;
    uint64 scannedMaterials_ = 0;
    // 마지막 저장 경고가 알린 수다. Tick이 0으로 되돌린다.
    uint32 warnedCount_ = 0;
    bool isScanned_ = false;
    // Collision 병합을 예약했고 아직 TakeCollisionRequested가 가져가지 않았다.
    bool isCollisionRequested_ = false;
    // RebuildAll을 받았고 아직 component에 옮기지 않았다.
    bool isRebuildPending_ = false;
    // Tick이 멈췄다(Suspend).
    bool isSuspended_ = false;
    // Finish 안이다.
    bool isFinishing_ = false;
    // 저장 전에 만들기를 사용자가 취소했다. Tick이 거짓으로 되돌린다.
    bool isSaveCancelled_ = false;
    // Finish가 멈춘 렌더러를 기다리다 그만두었다. 이어지는 저장이 같은 시간을 다시 기다리지 않게
    // 한다. Tick이 거짓으로 되돌린다.
    bool isStalled_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
