#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/TryoutLevelStreaming.h>
#include <World/World.h>

// Tryout 레벨 복제다(Docs/Design/RocksStrata/35-Tryout.ko.md STD176 — UE
// UEditorEngine::CreatePIEWorldByDuplication 대응). 편집 World의 Level을 메모리 본문(편집 구성)으로
// 쓰고, Tryout World 쪽에서 그 타입 Registry로 임시 Registry에 읽어 EditorOnly 객체를 뺀 뒤(쿠커와
// 같은 변환) Cooked 본문으로 편입한다. 편집 World와 Tryout World는 타입 Registry가 달라도 된다 —
// 본문은 타입·필드 안정 ID로만 잇는다. 두 Registry의 모듈 타입 집합은 같아야 한다(한쪽에만 있는
// 타입은 NotFound). Entity Guid는 그대로다(World 편집 기반 WE-D4). 리플렉션 밖 native 편집
// 데이터(Docs/Design/ChangeNotification.ko.md CN-D30)는 본문 옆 블록으로 따로 싣고 Tryout World
// 쪽에서 등록 전에 읽는다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.8절 — UE PIE 복제의
// Serialize 대응).
//
// 사용 예(Tryout 시작 — 편집 World 소유 스레드):
//   if (auto synced = SyncLevelsForTryout(edit); !synced) { return synced; }
//   TryoutLevelBody body(allocator);
//   // editorHooks: 편집기 에셋 세션의 hook 표(LevelScriptHooks.h FindLevelScriptRegistryBinder).
//   const LevelScriptRegistryBinder* editBinder = FindLevelScriptRegistryBinder(editorHooks);
//   if (auto encoded = EncodeLevelForTryout(allocator, edit, level, editBinder, body); !encoded) {
//       ...
//   }
//   // ... Tryout Engine의 World(WorldKind::Tryout) populate 안에서(binder는 그 World의 Sparks
//   // session이 묶는 것 — Sparks ScriptWorldRegistryBinder::Get(), 없으면 nullptr):
//   AssetDiagnosticCode code = AssetDiagnosticCode::None;
//   auto adopted = AdoptTryoutLevel(allocator, tryoutWorld, body, tryoutBinder, &code);
//   // 맵 열기 prepare·populate로 나눌 때는 PrepareTryoutLevel·AdoptPreparedTryoutLevel(40.20절).
//
// 스레드: 이 헤더의 네 함수 모두 넘긴 World의 소유 스레드 전용이다(binder의 Bind·Release도 그
// 스레드에서 부른다). body는 Encode와 편입 사이에 다른 스레드로 옮겨도 된다(값만 가진다).
//
// Sparks 클래스(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8b): EncodeLevelForTryout과
// PrepareTryoutLevel(AdoptTryoutLevel은 그 안에서)은 본문을 임시 Registry에 다시 쓴다. Sparks
// 클래스 객체를 만들려면 그 Registry에 runtime이 묶여 있어야 하므로 binder가 있으면 임시 Registry를
// 만든 직후 Bind하고 Shutdown 뒤 Release한다(LP8a 계약 — LevelScriptHooks.h). binder가 nullptr이면
// 묶지 않는다(Sparks 클래스 노드는 WrongContext로 실패한다). Bind 실패는 그 함수의 실패이고(진단
// code None) Release를 부르지 않는다.
namespace rocks {

class AssetTypeHookTable;
class LevelScriptRegistryBinder;

// 편집 World에서 쓴 Tryout 복제 본문이다(어느 Registry에도 묶이지 않는다). streaming.hooks만
// 빌린 것이다.
struct TryoutLevelBody {
    explicit TryoutLevelBody(Allocator& allocator) noexcept
        : bytes(allocator), types(allocator), subobjects(allocator), classTypes(allocator),
          nativeData(allocator), nativeNodes(allocator), streaming(allocator) {
    }

    // 레벨 패키지 id다(패키지 없는 Level이면 null — 로그와 Tryout Level의 GetLevelAsset).
    AssetId level{};
    // 편집 World Level의 조명 자료 id다(World::GetLevelLightingData — Tryout Level에 그대로 넘긴다,
    // Docs/Design/Ignis 14.6.7절).
    AssetId lightingData{};
    // 편집 World Level의 레벨 Transform이다(World::GetLevelTransform — 본문은 레벨 좌표로 쓰이므로
    // Tryout 편입에 그대로 넘겨 같은 자리에 놓는다, Docs/Design/Prefab 16.42.2절 T5a).
    Transform levelTransform{};
    // 편집 World Level의 레벨 인스턴스 Guid다(World::GetLevelInstanceGuid — 단독 편입이면 빈 값).
    // Tryout 편입에 그대로 넘겨 World 안 Entity ID가 편집 World와 같다(WE-D15, 16.42.2절 T5a).
    Guid levelInstanceGuid{};
    // 편집 구성 graph v2 본문이다(LevelPackage 3.1절 — 저장 본문과 같은 형식).
    Array<uint8> bytes;
    // 본문 타입 표다(DescribeLevelBody 결과 — 편집 구성 지문).
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    // 본문 타입과, 본문·배치의 값이 고른 클래스다(TypeId 순·중복 없음). 이 사본에는 패키지 의존이
    // 없으므로 Tryout이 이 가운데 Sparks 클래스의 에셋을 상주시킨다(Docs/Design/
    // SparksRelease.ko.md 4.1.1절).
    Array<TypeId> classTypes;
    // 본문 Level의 Actor 수다(EditorOnly 포함).
    uint32 actorCount = 0;
    // 편집 World의 주 Level이었는지다(World::MainLevel — Tryout에서도 주 Level로 편입한다,
    // Docs/Design/WorldSettings 4.3절).
    bool main = false;
    // native 편집 데이터(용도 Tryout — 40.8절 3)와 그 노드다. 같은 순서이고 노드마다 블록 하나다
    // (셀로 나누면 노드가 자기 셀과 함께 읽힌다). 노드는 같은 레벨 값 entityGuid와 Actor 아래 이름
    // 경로다. hook 있는 노드가 없으면 둘 다 빈다.
    Array<Array<uint8>> nativeData;
    Array<EntityRef> nativeNodes;
    // 레벨을 스트리밍 셀로 나눌 값이다(TryoutLevelCells.h — EncodeLevelStreamingForTryout).
    TryoutLevelStreaming streaming;
};

// Tryout World 편입 결과다.
struct TryoutLevelAdoption {
    // 편입 결과다(Level handle·장부에 넣은 Actor 수·실패 수 — World::AdoptLevel).
    LevelAdoption adopted{};
    // 뺀 EditorOnly Actor·Component 수다.
    uint32 removedActors = 0;
    uint32 removedComponents = 0;
    // native 편집 데이터 본문의 노드 수(nativeNodes 수 — 찾지 못하거나 읽기에 실패한 노드도 센다)와
    // 첫 오류다(40.8절 6 — None이면 모두 읽었다). native 실패는 편입 실패가 아니다: 객체는 있고
    // native 상태만 형이 정한 빈 상태이며 원인은 Error 로그다.
    uint32 nativeDataNodes = 0;
    ErrorCode nativeDataError = ErrorCode::None;
};

// edit(WorldKind::Editor)의 level을 body에 쓴다(저장 길의 배치 sync·검증·인코딩과 같다 — 디스크에
// 쓰지 않는다). 먼저 SyncLevelsForTryout을 부른다(안전 지점 정리). 저장하지 않은 편집도 들어간다.
// body는 비운 뒤 채운다. 본문 Actor(배치로 펼친 Actor는 빼고 — Tryout이 배치 기록으로 다시
// 펼친다)와 그 Inner 중 native 편집 데이터 write hook이 있고 쿠킹이 빼지 않는 객체의 데이터를
// nativeData에 싣는다(40.8절 4).
//
// binder(편집기 hook 표의 binder — 없으면 nullptr)는 native 노드 후보가 있을 때 그 확인 다시
// 쓰기의 임시 Registry에 쓴다(후보가 없으면 임시 Registry가 없어 부르지 않는다). hooks(편집기 hook
// 표)는 배치 기록의 타입을 classTypes에 담는 데 쓴다(없으면 배치의 것은 담지 않는다).
//
// 오류: 편집 World가 아님 InvalidArgument(Error 로그), 미룬 일이 남음 Busy(Warning 로그 —
// SyncLevelsForTryout이 정리한다), 레벨 저장 검증 위반 InvalidArgument(위반마다 Error 로그),
// 인코딩 오류(level이 Level이 아님 TypeMismatch 등), native 노드 판정·EntityRef 만들기의 오류(이름
// 없는 Inner InvalidArgument 등 — Error 로그), native 노드 확인 다시 쓰기 오류(binder Bind 실패는
// 그 오류), native 편집 데이터 쓰기 오류(hook 실패 등), 할당 실패. 실패하면 body는 빈다.
ROCKS_LEVELASSETSEDITOR_API Result<void>
EncodeLevelForTryout(Allocator& allocator, World& edit, ObjectHandle level,
                     const LevelScriptRegistryBinder* binder, TryoutLevelBody& out,
                     const AssetTypeHookTable* hooks = nullptr) noexcept;

// body를 tryout(WorldKind::Tryout)에 편입한다: tryout 타입 Registry로 임시 Registry에 읽고
// EditorOnly 객체를 뺀 뒤 Cooked 본문으로 다시 써서 검증하고 편입한다(쿠킹 본문 검사 포함 —
// LevelAssets AdoptLevelBody cookedLoad). 실패하면 tryout에 Level이 남지 않는다(편입 실패로 만든
// 객체는 GC가 회수한다). diagnostic이 있으면 본문 진단(CorruptPackage·UnsupportedVersion 등, 그
// 밖은 None)을 받는다. nativeData가 있으면 Commit 뒤·편입(등록) 전에 노드를 찾아 읽는다(40.8절 6 —
// 결과는 nativeDataNodes·nativeDataError, 편입 실패가 아니다).
//
// binder(tryout의 Sparks session이 묶는 binder — 없으면 nullptr)는 편집 본문 → Cooked 본문 다시
// 쓰기의 임시 Registry에 쓴다. Cooked 본문은 tryout Registry로 읽는다(그 World의 session이 이미
// 묶었다 — binder 몫이 아니다). diagnostic은 nullptr이어도 된다.
//
// DuplicateTransient 필드는 생성자 값으로 둔다(Tryout 복제 규칙 — NonTryoutDuplicateTransient는
// 원본 값). 오류: Tryout World가 아님 InvalidArgument(Error 로그), binder Bind 실패(그 오류 —
// 진단 None), 본문 해석 오류(모르는 타입 NotFound — 두 Registry의 모듈 집합이 다름, 손상
// CorruptData 등), 쿠킹 본문 검사 위반 CorruptData(위반마다 Error 로그 — 쿠커가 막았어야 하는
// 손상), 편입 오류(같은 Entity ID AlreadyExists 등), 할당 실패. 실패는 원인을 아는 곳의 로그(본문
// 해석·검증 위반)와 여기서 남기는 요약 Error 한 줄이다. PrepareTryoutLevel과
// AdoptPreparedTryoutLevel을 잇달아 부르는 것과 같다.
ROCKS_LEVELASSETSEDITOR_API Result<TryoutLevelAdoption>
AdoptTryoutLevel(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                 const LevelScriptRegistryBinder* binder, AssetDiagnosticCode* diagnostic) noexcept;

// AdoptTryoutLevel의 앞 절반이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.20절 TRP1 —
// 맵 열기 prepare, Director가 맵 WorldSettings를 편입 전에 보게): 다시 쓰기 → 해석·검증 →
// PrepareLevelBody(쿠킹 본문 검사, native 편집 데이터 읽기). binder·diagnostic은 AdoptTryoutLevel과
// 같다(binder는 다시 쓰기의 임시 Registry에 Bind·Release 한 번씩). report는 먼저 비우고
// removedActors·removedComponents·nativeDataNodes·nativeDataError를 채운다(adopted는 빈 채다 —
// AdoptPreparedTryoutLevel이 채운다). 돌려준 PreparedLevel을 편입하지 않고 놓으면 Level은 편입되지
// 않고 주 예약도 풀리며 객체는 GC가 회수한다. 오류와 로그는 AdoptTryoutLevel의 편입 전 오류와
// 같다(Tryout World가 아님 InvalidArgument 등). 실패하면 report는 빈다.
//
// 사용 예(맵 열기 prepare·populate):
//   TryoutLevelAdoption report;
//   auto prepared = PrepareTryoutLevel(allocator, tryoutWorld, body, tryoutBinder, report, &code);
//   if (!prepared) { return prepared.Error(); }
//   // 주 Level일 때만 예약한다(body.main — 주가 아닌 Level을 예약하면 그 편입이 InvalidArgument).
//   if (prepared.Value().IsMain()) {
//       (void)tryoutWorld.ReserveMainLevel(prepared.Value().Level());   // Director가 맵 값을 본다
//   }
//   ... Director spawn ...
//   auto adopted = AdoptPreparedTryoutLevel(tryoutWorld, Move(prepared.Value()), report);
ROCKS_LEVELASSETSEDITOR_API Result<PreparedLevel>
PrepareTryoutLevel(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                   const LevelScriptRegistryBinder* binder, TryoutLevelAdoption& report,
                   AssetDiagnosticCode* diagnostic) noexcept;

// AdoptTryoutLevel의 뒤 절반이다: prepared(PrepareTryoutLevel 결과)를 AdoptPreparedLevel로 편입하고
// report.adopted를 채운다. 오류는 AdoptPreparedLevel의 오류다(prepared가 비었거나 다른 World의
// 것이면 InvalidArgument — prepared는 그대로, 같은 Entity ID AlreadyExists 등 — 그때 Level root는
// 편입 시도가 놓고 주 예약도 풀린다. 만든 객체는 GC가 회수한다). 실패하면 요약 Error 한 줄이고
// report는 그대로다.
ROCKS_LEVELASSETSEDITOR_API Result<void>
AdoptPreparedTryoutLevel(World& tryout, PreparedLevel&& prepared,
                         TryoutLevelAdoption& report) noexcept;

} // namespace rocks
