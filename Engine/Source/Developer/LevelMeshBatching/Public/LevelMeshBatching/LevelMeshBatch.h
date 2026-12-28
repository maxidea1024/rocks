#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <Object/AssetId.h>
#include <PrefabEditor/EditorLevelWorld.h>

// 레벨에 놓인 정적 메시를 같은 것끼리 인스턴스로 묶어 prefab 하나로 굽는 도구다(UE Packed Level
// Actor — Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43절).
namespace rocks {

// 묶을 원본과 결과를 둘 곳이다. 포인터는 호출 동안 살아 있어야 한다.
struct LevelMeshBatchInput {
    // 묶을 레벨이다. 디스크에 저장된 내용이 아니라 패키지 집합이 쥔 내용을 읽는다(열려 있지 않으면
    // 연다).
    AssetId sourceLevel;
    // 결과 prefab이다. 미리 만들어 둔 빈 prefab이거나 이 도구가 만든 prefab이어야 한다.
    AssetId prefab;
    // 패키지 집합이 쓰는 타입 표와 이름 표다.
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    // 설정 문맥이다(null이어도 된다).
    config::ConfigContext* settings = nullptr;
    // 묶기에 쓸 임시 World의 실행 문맥이다. 살아 있는 다른 World와 겹치지 않아야 한다.
    ContextId context;
    // 같아도 다시 쓴다. 묶은 prefab을 손으로 고친 뒤 되돌리는 길이다(IsLevelMeshBatchCurrent는
    // 보지 않는다).
    bool force = false;
};

// 원본 레벨을 묶어 prefab에 저장한다. 원본과 저장된 묶음이 같으면 쓰지 않고 out.isUpToDate가
// 참이다. 저장할 때 없던 메시나 재질이 그 뒤 생겼으면 같은 내용이어도 다시 쓴다(의존 목록에 넣어야
// 쿠킹할 수 있다). 묶은 prefab을 손으로 고친 것은 알아보지 못하므로 input.force로 다시 쓴다. 묶지
// 못한 컴포넌트가 있어도 저장은 성공하고, 목록은 out과 Warning 로그에 남는다. 이 일을 하며 연
// 패키지는 열린 채 남는다. 열린 다른 World에 놓인 인스턴스는 바꾸지 않는다(호출자가
// RebasePrefabWorldInstances를 부른다).
//
// 사용 예:
//   LevelMeshBatchInput input{level, prefab, &types, &names, nullptr, context};
//   MeshBatchReport report(allocator);
//   AssetDiagnostic failure;
//   auto saved = SaveLevelMeshBatch(allocator, set, lock, input, report, &failure);
//   if (saved && !report.isUpToDate) { /* 놓인 인스턴스를 갱신한다 */ }
//
// 스레드: 편집기 게임 스레드(EditorPackageSet 소유 스레드) 전용이다.
//
// 오류(Error 로그, 파일은 그대로다. failure는 에셋 계층이 낸 오류일 때만 채운다): 빈 id나 null 인자
// InvalidArgument, prefab에 저장하지 않은 편집이 있음 Busy, 이 도구가 만들지 않은 내용이 든 prefab
// InvalidArgument, 온전히 열리지 않은 레벨이나 원본을 잃은 묶음 DependencyFailed, 자기를 담은 레벨
// InvalidArgument, 너무 깊은 레벨 CapacityExceeded, 묶을 메시가 없음 InvalidArgument, 레벨 열기와
// SavePrefab의 오류, 할당 실패. 파일 쓰기에서 실패하면 다른 저장처럼 패키지가 새 내용을 쥔 채
// dirty로 남는다. 저장하거나 버린 뒤 다시 부른다(아직 파일이 없는 prefab은 그대로 다시 불러도
// 된다).
ROCKS_LEVELMESHBATCHING_API Result<void>
SaveLevelMeshBatch(Allocator& allocator, EditorPackageSet& packages, const AssetDatabaseLock& lock,
                   const LevelMeshBatchInput& input, MeshBatchReport& out,
                   AssetDiagnostic* failure = nullptr) noexcept;

// 저장하지 않고 prefab이 원본과 맞는지만 본다(out은 SaveLevelMeshBatch와 같이 채운다). 묶을 메시가
// 없으면 거짓이다. 스레드와 그 밖의 오류는 SaveLevelMeshBatch와 같다(Busy는 없다).
//
// 사용 예(빌드 확인):
//   auto current = IsLevelMeshBatchCurrent(allocator, set, input, report, &failure);
//   if (current && !current.Value()) { /* 다시 묶어야 한다 */ }
ROCKS_LEVELMESHBATCHING_API Result<bool>
IsLevelMeshBatchCurrent(Allocator& allocator, EditorPackageSet& packages,
                        const LevelMeshBatchInput& input, MeshBatchReport& out,
                        AssetDiagnostic* failure = nullptr) noexcept;

// asset(레벨이나 prefab)이 바뀌면 결과가 달라질 수 있는 묶음 prefab을 id 순으로 out에 넣는다(out은
// 비운다). 색인만 읽으므로 저장된 내용이 기준이고, 실제로는 같을 수도 있다(그때
// SaveLevelMeshBatch는 쓰지 않는다). 오류: 할당 실패.
//
// 사용 예(레벨을 저장한 뒤):
//   Array<AssetId> batches(allocator);
//   if (auto found = CollectMeshBatchesOf(allocator, index, level, batches); found) { ... }
ROCKS_LEVELMESHBATCHING_API Result<void> CollectMeshBatchesOf(Allocator& allocator,
                                                              const AssetIndex& index,
                                                              AssetId asset,
                                                              Array<AssetId>& out) noexcept;

// asset(레벨이나 prefab)을 묶을 때 내용을 읽는 레벨과 prefab을 out에 넣는다(out은 비운다).
// CollectMeshBatchesOf의 반대 방향이다: asset 자신이 처음이고, 놓은 레벨과 prefab, 묶음 prefab의
// 원본 레벨을 끝까지 따라간다. 색인만 읽으므로 저장된 내용이 기준이다. 색인에 없는 asset이면 그
// 하나만 넣는다. 오류: 할당 실패.
//
// 사용 예(묶기 전에 저장할 것이 있는지 본다):
//   Array<AssetId> inputs(allocator);
//   if (auto found = CollectMeshBatchInputs(allocator, index, level, inputs); found) { ... }
ROCKS_LEVELMESHBATCHING_API Result<void> CollectMeshBatchInputs(Allocator& allocator,
                                                                const AssetIndex& index,
                                                                AssetId asset,
                                                                Array<AssetId>& out) noexcept;

// 저장된 묶음 prefab의 원본 레벨이다. 색인에 없거나 이 도구가 만든 prefab이 아니면 null id다.
//
// 사용 예(찾은 묶음을 다시 묶는다):
//   input.prefab = batches[index];
//   input.sourceLevel = FindMeshBatchSource(assets.Index(), input.prefab);
ROCKS_LEVELMESHBATCHING_API AssetId FindMeshBatchSource(const AssetIndex& index,
                                                        AssetId prefab) noexcept;

} // namespace rocks
