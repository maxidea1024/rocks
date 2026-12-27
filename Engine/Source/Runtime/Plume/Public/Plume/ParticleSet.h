#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleBindingInput.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmIdTable.h>

namespace rocks {

// 이미터 하나의 입자 데이터셋이다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.6·5.8.3절, UE
// FNiagaraDataSet). 현재 버퍼(지난 프레임 결과)를 읽어 쓰기 버퍼에 새 프레임을 쓰고, 끝나면 쓰기
// 버퍼가 현재가 된다. 렌더러가 읽는 버퍼(읽기 참조가 있는 버퍼)에는 쓰지 않는다.
//
// 한 프레임(CPU 이미터):
//   set.BeginSimulate();                              // 쓰기 버퍼를 잡는다
//   set.Allocate(liveCount + spawnCount);             // 쓰기 버퍼 크기·ID 표
//   set.BeginIdUpdate(spawnCount);                    // 영속 ID를 쓸 때
//   PlumeVmDataSetBinding update = set.MakeVmBinding(0, true);
//   ... ExecutePlumeVm(update 스크립트) → kept
//   PlumeVmDataSetBinding spawn = set.MakeVmBinding(kept, false);
//   ... ExecutePlumeVm(spawn 스크립트, rowCount = spawnCount) → spawned
//   set.EndIdUpdate();
//   set.SetDestinationCount(kept + spawned);
//   set.EndSimulate();                                // 쓰기 버퍼가 현재가 된다
//
// 순서 계약: BeginIdUpdate를 열었으면 EndSimulate 전에 EndIdUpdate로 닫는다. 열린 동안
// Allocate·BeginIdUpdate는 WrongContext다(VM이 쓰는 표를 옮기거나 되돌리지 않게). 닫지 않고
// EndSimulate하면 계약 위반 Error 로그를 남기고 닫아서 ID 표를 맞춘다(잃으면 ID가 중복된다).
// 수명: Init에 준 layout은 셋보다 오래 살아야 한다. 버퍼는 참조 수로 소유한다(ParticleBuffer):
// 셋이 없어지거나 Init으로 다시 만들면 소유 참조를 놓고, 읽기 참조가 남은 버퍼는 마지막 읽기
// 참조를 놓을 때 해제된다.
// 스레드: 셋은 한 스레드(이미터를 도는 스레드)에서 쓴다. 버퍼 읽기 참조 규칙은 ParticleBuffer.
class ROCKS_PLUME_API ParticleSet {
public:
    // 버퍼 수 상한이다. 넘으면 렌더러가 버퍼를 놓지 않는 결함이라 BeginSimulate가 실패한다.
    static constexpr int32 MaxBuffers = 8;

    ParticleSet() noexcept;
    ~ParticleSet() noexcept;

    ParticleSet(const ParticleSet&) = delete;
    ParticleSet& operator=(const ParticleSet&) = delete;
    ParticleSet(ParticleSet&&) = delete;
    ParticleSet& operator=(ParticleSet&&) = delete;

    // 버퍼 둘을 만들고 빈 현재 버퍼를 둔다. 다시 부르면 지금 버퍼의 소유 참조를 놓고(읽히는 버퍼는
    // 읽는 쪽이 놓을 때 해제) 새 layout으로 다시 만든다. 오류: OutOfMemory.
    Result<void> Init(const PlumeDataSetLayout& layout) noexcept;

    const PlumeDataSetLayout* Layout() const noexcept;

    // 쓰기 버퍼를 잡는다: 현재가 아니고 읽기 참조가 없는 버퍼, 없으면 새 버퍼. resetDestination이면
    // 인스턴스 수를 0으로 둔다. clearSpawnedIds면 생성 ID 목록을 비우고 쓰기 버퍼 생성 수를 0으로
    // 둔다(프레임 처음). 같은 프레임의 이벤트 처리기 버퍼는 거짓으로 연다(이번 프레임 생성 ID를
    // 그대로 두고 현재 버퍼의 생성 수를 이어받는다 — UE BeginSimulate, 08.21.5절, 09.16.3절).
    // 오류: WrongContext(Init 전이거나 이미 쓰는 중), CapacityExceeded(MaxBuffers), OutOfMemory.
    Result<ParticleBuffer*> BeginSimulate(bool resetDestination = true,
                                          bool clearSpawnedIds = true) noexcept;

    // 쓰기를 끝낸다. setCurrent면 쓰기 버퍼가 현재가 된다. 쓰는 중이 아니면 아무것도 하지 않는다.
    void EndSimulate(bool setCurrent = true) noexcept;

    // 쓰기 버퍼가 count 인스턴스를 담게 한다. maintainExisting이면 현재 버퍼 앞 행을 복사해 둔다.
    // 영속 ID를 쓰면 ID 표를 max(count, maxUsedId + 1)로 키우고(새 ID는 큰 것부터 free 목록에 넣어
    // 작은 ID부터 나간다) 쓰기 버퍼 idToIndex를 −1로 채우며 maxUsedId를 −1로 되돌린다(UE와 같다).
    // 오류: WrongContext(쓰는 중이 아니거나 ID 갱신이 열림), InvalidArgument(음수),
    // CapacityExceeded(PlumeMaxCpuParticlesPerEmitter 초과), OutOfMemory.
    Result<void> Allocate(int32 count, bool maintainExisting = false) noexcept;

    // 현재 버퍼(읽기)·쓰기 버퍼다. 쓰는 중이 아니면 쓰기 버퍼는 nullptr다.
    ParticleBuffer* CurrentData() noexcept;
    const ParticleBuffer* CurrentData() const noexcept;
    ParticleBuffer* DestinationData() noexcept;

    int32 BufferCount() const noexcept;

    // PlumeVm 실행 바인딩을 만든다. readCurrent면 현재 버퍼 전체 행을 입력으로 한다. 출력은 쓰기
    // 버퍼의 outputOffset 행부터다. 영속 ID를 쓰면 ids가 BeginIdUpdate가 준비한 표를 가리킨다.
    // 전제: 쓰는 중이고 Allocate를 마쳤다.
    PlumeVmDataSetBinding MakeVmBinding(int32 outputOffset, bool readCurrent) noexcept;

    // 입력 시작 행과 입력 버퍼를 고르는 꼴이다(8.16.6절). 입력 행 r은 그 버퍼의 inputOffset +
    // r행이고 행 수는 Current면 현재 인스턴스 수, Destination이면 쓰기 버퍼 할당 수다. 두 인자 꼴은
    // MakeVmBinding(0, outputOffset, readCurrent ? Current : None)과 같다.
    //
    // 사용 예(시스템 생성 — 기존 행 뒤에 새 행):
    //   set.Allocate(existing + spawn, true);
    //   auto binding = set.MakeVmBinding(existing, existing, ParticleBindingInput::Destination);
    PlumeVmDataSetBinding MakeVmBinding(int32 inputOffset, int32 outputOffset,
                                        ParticleBindingInput input) noexcept;

    // 현재 버퍼의 row행을 지우고 마지막 행을 그 자리로 옮긴다(UE RemoveAtSwap — 시스템 인스턴스
    // 제거). 현재 버퍼에 읽기 참조가 있으면 제자리에서 바꾸지 않고 새 쓰기 버퍼에 남은 행을 복사해
    // 현재로 바꾼다(읽는 쪽 버퍼는 그대로다).
    // 오류: WrongContext(Init 전이거나 쓰는 중), InvalidArgument(행 범위 밖), Unsupported(영속 ID
    // layout — 입자 제거는 VM이 한다), BeginSimulate·Allocate 오류. 실패하면 행은 그대로다.
    // 수명: 성공하면 현재 버퍼 포인터가 바뀔 수 있다(읽기 참조가 있을 때) — CurrentData()를 다시
    // 읽는다.
    //   set.RemoveRowSwap(1); // [A, B, C] → [A, C]
    Result<void> RemoveRowSwap(int32 row) noexcept;

    // 현재 버퍼를 제자리에서 고칠 수 있게 한다(LWC tile rebase — 08.19-Pu5eSpaceAndBounds.ko.md
    // 8.19.3절). 읽기 참조가 없으면 그대로, 있으면 새 쓰기 버퍼에 지금 행을 모두 복사해 현재로
    // 바꾼다(읽는 쪽 버퍼는 그대로다). 복사할 때 생성 수·이번 프레임 생성 ID·영속 ID 표·MaxUsedId를
    // 그대로 옮긴다(09.16.3절). 현재 버퍼가 없으면 아무것도 하지 않는다.
    // 오류: WrongContext(Init 전이거나 쓰는 중), BeginSimulate·Allocate 오류. 실패하면 현재 버퍼는
    // 그대로다. 수명: 성공하면 현재 버퍼 포인터가 바뀔 수 있다 — CurrentData()를 다시 읽는다.
    //   if (set.MakeCurrentWritable()) { set.CurrentData()->FloatComponent(0)[0] += 1.0f; }
    Result<void> MakeCurrentWritable() noexcept;

    // source(이 셋과 같은 layout 객체로 만든 버퍼 — 다른 셋의 버퍼이거나 이 셋의 현재 버퍼)의
    // row행을 현재 버퍼 끝에 붙이고 그 행 번호를 돌려준다(UE TransferInstance — 시스템 인스턴스
    // 일시정지·풂). 늘 새 쓰기 버퍼에 지금 행을 복사하고 끝에 붙여 현재로 바꾼다(읽는 쪽 버퍼는
    // 그대로다). 오류: WrongContext(Init 전이거나 쓰는 중), InvalidArgument(다른 layout 객체·행
    // 범위 밖·이 셋의 현재 아닌 버퍼 — 쓰기 버퍼로 다시 쓰일 수 있다), Unsupported(영속 ID layout),
    // BeginSimulate·Allocate 오류. 실패하면 현재 버퍼는 그대로다. 수명: 성공하면 현재 버퍼 포인터가
    // 바뀐다 — CurrentData()를 다시 읽는다.
    //   auto row = paused.AppendRow(*running.CurrentData(), 2); // paused 끝에 running의 2행
    Result<int32> AppendRow(const ParticleBuffer& source, int32 row) noexcept;

    // 이번 프레임 실행들이 쓸 ID 표를 준비한다(생성 ID 목록 용량 ≥ 지금 + spawnRows). 한 프레임의
    // update·spawn 실행이 같은 표를 차례로 갱신하고 EndIdUpdate가 셋에 되돌린다.
    // 오류: WrongContext(쓰는 중이 아님·영속 ID를 안 씀·이미 열림·음수), OutOfMemory.
    Result<void> BeginIdUpdate(int32 spawnRows) noexcept;
    void EndIdUpdate() noexcept;

    // 영속 ID 표에 쓰기 버퍼 앞 rows행(Allocate(.., true)가 복사한 행 — 실행이 지나지 않는다)의
    // ID를 다시 넣는다: 행 r의 ID 열(int32 열 idColumn — Particles.ID의 index 성분) 값 id에
    // idToIndex[id] = r, maxUsedId = max(maxUsedId, id)다(08.21.5절 — 처리기 버퍼가 처리하지 않는
    // 행). 표 밖 ID는 CorruptData다.
    // 전제: 영속 ID layout, 쓰는 중, Allocate 뒤·BeginIdUpdate 전, rows ≤ 쓰기 버퍼 인스턴스 수.
    // 오류: WrongContext(전제 위반), CorruptData.
    //   set.Allocate(count, true);
    //   set.CarryIds(idColumn, untouchedRows);
    //   set.BeginIdUpdate(0);
    Result<void> CarryIds(uint32 idColumn, int32 rows) noexcept;

    // 실행 뒤 쓰기 버퍼의 유효 행 수를 적는다. 쓰기 버퍼 생성 수가 count보다 크면 count로 줄인다
    // (처리기 패스가 입자를 죽인 경우). 전제: 0 ≤ count ≤ 할당 수.
    void SetDestinationCount(int32 count) noexcept;
    // 이번 프레임 시뮬레이션이 새로 만든 입자 수를 쓰기 버퍼에 적는다(09.16.3절 — 이미터 생성
    // 단계가 SetDestinationCount 바로 뒤에 부른다). 전제: 쓰는 중, 0 ≤ count ≤ 쓰기 버퍼 인스턴스
    // 수.
    void SetDestinationSpawnedCount(int32 count) noexcept;

    // 영속 ID 상태다(UE FreeIDsTable·NumFreeIDs·SpawnedIDsTable·MaxUsedID).
    Span<const int32> FreeIds() const noexcept; // 앞 FreeIdCount개가 유효
    int32 FreeIdCount() const noexcept;
    Span<const int32> SpawnedIds() const noexcept; // 이번 프레임 생성 ID(행 순서)
    int32 MaxUsedId() const noexcept;
    int32 IdTableSize() const noexcept;

    // acquire_id가 tag 출력에 쓰는 값이다(UE IDAcquireTag — 프레임마다 바꿔 같은 ID의 재사용을
    // 구별).
    void SetAcquireTag(int32 tag) noexcept;
    int32 AcquireTag() const noexcept;

    // ID 표를 비우고 빈 현재 버퍼를 둔다(시뮬레이션 처음으로). 읽히는 버퍼는 그대로 두고 다른
    // 버퍼를 쓴다. 오류: BeginSimulate와 같다. 실패해도 ID 표는 비었고 현재 버퍼가 없다(입자 0개 —
    // CurrentData() nullptr). 다음 BeginSimulate가 빈 버퍼로 시작한다.
    Result<void> ResetBuffers() noexcept;

private:
    Result<ParticleBuffer*> AcquireFreeBuffer() noexcept;
    void ReleaseBuffers() noexcept;

    const PlumeDataSetLayout* layout_ = nullptr;
    Array<ParticleBuffer*> buffers_; // 소유 참조를 하나씩 가진다
    ParticleBuffer* current_ = nullptr;
    ParticleBuffer* destination_ = nullptr;
    Array<int32> freeIds_;
    int32 freeCount_ = 0;
    Array<int32> spawnedIds_;
    int32 spawnedCount_ = 0;
    int32 maxUsedId_ = -1;
    int32 idTableSize_ = 0;
    int32 acquireTag_ = 0;
    PlumeVmIdTable vmIds_;
    bool idUpdateOpen_ = false;
};

} // namespace rocks
