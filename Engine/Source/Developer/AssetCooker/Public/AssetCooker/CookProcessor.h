#pragma once

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/CookUnavailableType.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/ScriptClassCookSource.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageWriter.h>
#include <Object/TypeRegistry.h>

// 쿠킹 처리기와 처리기 테이블이다(Docs/Design/AssetSystem 10.2절 결정 6, "A4c 구현 세부"). 처리기는
// 대표 에셋 타입마다 쿠킹 출력을 만든다(기본 처리기는 에디터 객체 그래프를 그대로 쿠킹 패키지로 —
// A4c2). 정체성(처리기 Guid·버전 Guid)과 설정 키가 build key에 들어간다.
//
// 사용 예:
//   class TextureCookProcessor final : public CookProcessor { ... };
//   CookProcessorTable table(allocator, types, defaultProcessor);
//   table.Register(TypeIdOf<Texture2D>(), textureProcessor);
//   auto processor = table.Find(entry.type);   // 가장 가까운 등록 처리기, 없으면 기본 처리기
namespace rocks {

class CookProcessorTable;
class WorkerScheduler;

// 쿠킹 대상의 의존 패키지를 여는 길이다(Docs/Design/MaterialSystem 16절 MAS7 — 머티리얼 번역이
// 함수·커브·atlas 같은 Build 의존을 읽는다. 패키지 열기는 Hard·EditorOnly 닫힘만 연다). 실행기가
// 쿠킹 문맥에 준다. 연 패키지는 실행기가 대상 쿠킹이 끝난 뒤 닫는다(Release — 처리기는 닫지
// 않는다). 열 때 원본 재구성 hook이 패키지를 dirty로 만들어도 쿠킹은 메모리 값을 쓴다(저장하지
// 않는다).
//
// 스레드: 쿠킹 실행기 스레드(Registry 소유 스레드) 전용이다. 한 번 열기 뒤에는 그 전에 얻은 다른
// 패키지 정보 참조를 다시 쓰지 않는다(열린 집합이 커지며 옮겨질 수 있다 — handle은 그대로다).
class CookDependencyOpener {
public:
    // id 패키지를 열어 그 Package handle을 돌려준다(이미 열렸으면 그 handle — 대표 에셋은
    // Registry FindChild(access, package, "")). 오류: EditorPackageSet::Open과 같다(failure 진단 —
    // 색인에 없음 NotFound 등), 할당 실패.
    virtual Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept = 0;

    // 쿠킹 패키지에 객체 참조만 적을 id를 연다(EditorPackageSet::OpenForReference). 파생 에셋이면
    // 빈 대표 에셋일 수 있으므로 내용을 읽을 때는 Open을 쓴다. 기본 구현은 Open이다.
    virtual Result<ObjectHandle> OpenForReference(AssetId id, AssetDiagnostic* failure) noexcept {
        return Open(id, failure);
    }

    // 열린 id 패키지의 bulk 저장소다(Open 뒤 — 의존 에셋의 원본 bulk를 읽는다, AssetSystem 12.18
    // TP4 텍스처 합성). 열리지 않았거나 저장소가 없으면 null이다(기본 구현).
    virtual PackageBulkSource* BulkSource(AssetId id) noexcept {
        (void)id;
        return nullptr;
    }

    // 참조를 handle로 따라갈 때(머티리얼 인스턴스의 부모처럼 Open을 거치지 않는 길) asset 대신 읽을
    // 객체다. 기본 구현은 asset 그대로다. 에디터는 적용하지 않은 편집이 있는 에셋이면 적용한 판을
    // 준다(Docs/Design/MaterialEditor 15.1절 MED118). asset은 null이 아니다.
    virtual Result<ObjectHandle> Substitute(ObjectHandle asset) noexcept {
        return Result<ObjectHandle>::Success(asset);
    }

protected:
    ~CookDependencyOpener() = default;
};

// 처리기 하나의 쿠킹 문맥이다(실행기가 채운다 — A4c2). 포인터는 Cook 동안만 유효하다.
struct CookContext {
    Allocator* allocator = nullptr;
    // 열린 에디터 패키지의 Registry·접근 문맥·Package handle과 그 색인 항목이다.
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    ObjectHandle package{};
    const AssetIndexEntry* entry = nullptr;
    // 쿠킹 색인이다(처리기가 WriteDerivedKey와 같은 유도를 Cook에서 한다 —
    // Docs/Design/MaterialSystem 16절 MAS5). 색인 없는 호스트·시험은 null이다.
    const AssetIndex* index = nullptr;
    // 쿠킹에서 뺀 에셋이다(CookTargetSet::excluded — id 순). 의존 에셋의 내용을 자기 패키지에
    // 옮기는 처리기(CookDependencyRule::Through)는 여기 든 에셋을 옮기지 않는다.
    Span<const AssetId> excluded{};
    // 이 대상의 패키지 cookKey다(실행기가 Cook 전에 계산한 재사용 키 — 처리기가 쿠킹 패키지와
    // 짝짓는 부가 Record의 키로 쓴다, Docs/Design/MaterialSystem 16절 MAS9).
    ContentHash cookKey{};
    // 대상 프로파일과 그 출력 설정 SHA-256, 쿠커 버전이다(쿠킹 Summary 값).
    const TargetProfile* profile = nullptr;
    ContentHash profileSettings{};
    uint32 cookerVersion = 0;
    // 에디터 패키지의 bulk 원본이다(열린 패키지의 파일 bulk 저장소).
    PackageBulkSource* bulkSource = nullptr;
    // 너겟 캐시다(없으면 null — 기본 처리기는 쓰지 않는다, 텍스처 처리기 A5가 쓴다).
    NuggetCache* nuggets = nullptr;
    // 참이면 처리기는 너겟 적중을 쓰지 않고 다시 만든 결과를 적중 결과와 byte로 대조하고, 다르면
    // failure 코드 NuggetMismatch(오류 InvalidArgument)로 실패한다(10.2절 결정 12 — A4e1).
    bool verifyNuggets = false;
    // 쿠킹 패키지 byte를 받는 곳과 실패 진단이다.
    PackageSink* sink = nullptr;
    // sidecar 파일 byte를 받는 곳이다(AssetSystem 20.5 2 — 빈 출력). null이면 Sidecar 배치를 패키지
    // 안으로 돌린다(서버 프로필은 sidecar를 만들지 않는다).
    PackageSink* sidecar = nullptr;
    // 선택 sidecar 파일 byte를 받는 곳이다(AssetSystem 21.1 6 — 빈 출력). null이면 Optional 배치를
    // Sidecar로(sidecar도 null이면 패키지 안으로) 돌린다. 처리기는 null이면 선택 payload가 없는
    // 것으로 메타를 쓴다(텍스처 선택 mip 수 0 — 21.1 7).
    PackageSink* optionalSidecar = nullptr;
    AssetDiagnostic* failure = nullptr;
    // 처리기 안 병렬 실행이다(AssetSystem 12.17.9 4 — 텍스처 블록 압축). scheduler가 있으면
    // scratch는 동시 Allocate·Deallocate가 안전한 allocator여야 한다. 결과 byte와 무관하다(너겟
    // 키에 넣지 않는다).
    WorkerScheduler* scheduler = nullptr;
    Allocator* scratch = nullptr;
    // 의존 패키지 열기다(MAS7 — null이면 처리기는 Build 의존을 열 수 없다).
    CookDependencyOpener* dependencies = nullptr;
    // 저장한 값에 없는 Hard 의존이다(에셋이 고른 Sparks 클래스가 함수에서 쓰는 에셋 —
    // Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절. 실행기가 채운다, AssetId 순·중복 없음). 기본
    // 쓰기(WriteCookedPackage)가 쿠킹 패키지의 Hard 의존에 더한다.
    Span<const PackageDependencyEntry> residentDependencies{};
    // 이 대상이 저장 태그로 선언한 파생 에셋 가운데 이 프로파일에서 쿠킹하는 것의 id다(id 순 —
    // Docs/Design/AssetSystem 24.5절). 선언을 받는 타입의 처리기는 dependencies->OpenForReference로
    // 열어 그 대표 에셋을 쿠킹 패키지의 참조 필드에 넣는다. 패키지의 일부와 함께 읽는 것은 Soft
    // 참조로 적고 그 부분을 읽는 코드가 먼저 로드한다 (스트리밍 레벨의 셀). 하나라도 쿠킹 패키지의
    // Hard나 Soft 의존이 되지 않으면 실행기가 MissingDependency로 실패시킨다.
    Span<const AssetId> derivedAssets{};
    // 이 실행의 처리기 테이블이다(없으면 null). 다른 에셋의 선언도 싣는 처리기(안쪽 레벨을 굽는
    // 레벨)가 CookDerivedEdges로 거를 때 쓴다.
    const CookProcessorTable* processors = nullptr;
    // 쓰기의 Soft 참조 값 검사다(Docs/Design/LevelPackage 4.3절 — 레벨 패키지 안 객체 경로 거부,
    // 실행기가 색인과 hook 테이블로 채운다). null이면 보지 않는다. 기본 쓰기(WriteCookedPackage)가
    // writer 옵션으로 넘긴다.
    PackageSoftReferenceCheck* softReferenceCheck = nullptr;
    // 쿠킹 패키지에 싣지 않을 객체다(Docs/Design/AssetSystem/10-Cooker/10.6-ExcludedObjects.ko.md —
    // PackageWriteOptions::excludedObjects 규칙). 처리기가 쓰기 전에 채우고, 기본
    // 쓰기(WriteCookedPackage)가 writer 옵션으로 넘긴다. handle은 쓰기가 끝날 때까지 살아 있어야
    // 한다. 뺀 객체의 칸을 담은 목록은 처리기가 쿠킹 사본에서 직접 줄인다(null 칸을 남기지 않는다).
    Span<const ObjectHandle> excludedObjects{};
    // 기본 쓰기가 채운다: 뺀 객체를 가리켜 null로 쓴 강한 참조 수다(PackageWriteResult::
    // excludedReferences). 처리기는 0이 아니면 Warning을 남긴다.
    uint32 excludedReferences = 0;
    // 에디터 패키지 집합의 타입 hook 테이블이다(실행기가 채운다 — 없으면 null). 값 본문 대표 에셋
    // 마커로 의존을 다시 분류하는 처리기(레벨 — LevelPackage 4.1절)가 저장·쓰기 검사와 같은
    // 테이블을 쓴다.
    const AssetTypeHookTable* hooks = nullptr;
    // 처리기 경고를 받는 곳이다(null이면 버린다 — 12.14절 10번). 처리기는 warning = true·asset =
    // 대상 id로 넣고, 실행기가 실행 진단으로 옮긴다(게시를 막지 않는다). push의 할당 실패는
    // OutOfMemory로 돌려준다.
    Array<CookDiagnostic>* warnings = nullptr;
    // 본문(객체 그래프를 값으로 담는 레벨·prefab)을 쓰는 처리기가, 쿠킹한 본문이 만드는 타입을 끝에
    // 더한다(순서와 중복은 정하지 않는다). 실행기가 대상의 게임이 모르는 타입을 찾는다
    // (Docs/Design/BuildTargets 3.15절 BD66). export 타입은 실행기가 패키지에서 읽으므로 넣지
    // 않는다. 볼 것이 없으면 null이다.
    Array<TypeId>* bodyTypes = nullptr;
    // 처리기가 채우는 콘텐츠 해시다(CookProcessor::HasContentHash가 참인 처리기만 — 0이면 안 된다).
    ContentHash contentHash{};
};

// 처리기가 대상의 의존 간선 하나를 어떻게 쓰는지다(Docs/Design/AssetSystem 10.2절 "IG1c1 개정").
enum class CookDependencyRule : uint8 {
    // 지금 규칙이다 — Hard는 따라가고 Soft는 cookSoftReferences일 때만.
    Default,
    // 따라가지 않는다(Hard·Soft) — 쿠킹 패키지에 그 참조를 남기지 않는다는 처리기 약속이다.
    Skip,
    // Soft를 cookSoftReferences와 무관하게 따라간다(진단 규칙은 Soft 그대로). Hard는 Default와
    // 같다.
    Follow,
    // 거쳐 간다: 대상의 의존은 대상에 넣고, 대상 자신은 이 간선으로는 넣지 않는다. 처리기가 그
    // 에셋의 내용을 자기 쿠킹 패키지에 옮겨 담는다는 뜻이다(스트리밍 레벨의 조명 자료 —
    // Docs/Design/Ignis 14.17.4절). Skip처럼 쿠킹 패키지에 그 참조를 남기지 않는다. Hard·Soft와
    // cookSoftReferences를 보지 않는다. 다른 간선이 걸면 대상이 된다.
    Through,
};

// 처리기다. Cook의 기본은 에디터 객체 그래프를 그대로 쿠킹 패키지로 쓴다(UE가 패키지를 대상
// 플랫폼용으로 저장하는 것과 같다 — EditorOnly 필드는 writer가 뺀다).
class ROCKS_ASSETCOOKER_API CookProcessor {
public:
    virtual ~CookProcessor() = default;

    // 처리기 Guid와 버전 Guid다(출력 의미가 바뀌면 버전 Guid를 바꾼다 — 그 처리기의 모든 키가
    // 바뀐다).
    virtual NuggetProcessorId Identity() const noexcept = 0;

    // 쿠킹 pass의 시작과 끝이다(CookPassScope가 부른다). pass는 cookKey 계산부터 그 키로 저장하는
    // 마지막 일까지다. 색인 밖의 설정(예: 등록된 머티리얼 노드)이 pass 도중 바뀌면 옛 키 아래에 새
    // 결과가 저장되므로, 그런 설정을 읽는 처리기는 BeginPass에서 고정하고 EndPass에서 놓는다.
    // pass는 겹칠 수 있다(짝을 센다). 테이블이 처리기를 const로 쥐므로 고정 상태는 mutable이다.
    // BeginPass가 실패하면 그 pass는 시작하지 않고 EndPass도 부르지 않는다. 기본은 아무 일도 하지
    // 않는다.
    virtual Result<void> BeginPass() const noexcept {
        return Result<void>::Success();
    }

    virtual void EndPass() const noexcept {
    }

    // 처리기 설정 키를 쓴다(색인 정보만 — 패키지 안 설정은 콘텐츠 해시가 이미 담는다). 기본은
    // 아무것도 쓰지 않는다. 실패는 writer 상태로 남긴다(NuggetKeyWriter::Fail).
    virtual void WriteSettingsKey(NuggetKeyWriter& writer,
                                  const AssetIndexEntry& entry) const noexcept {
        (void)writer;
        (void)entry;
    }

    // 색인에서 유도한 입력을 writer에 쓰고 썼으면 true다(Docs/Design/MaterialSystem 16절 MAS5 — 예:
    // 머티리얼 사용 대상, 역방향 Hard 참조자의 태그). 쿠커는 이 값을 그 대상 자신의 cookKey에만
    // 섞는다(Hard 전파 뒤 — 대상을 참조하는 에셋의 cookKey는 바뀌지 않는다). 색인은 프로젝트 전체라
    // 부분·전체 쿠킹이 같은 값이다. 기본은 쓰지 않고 false다. 오류: 색인 조회 실패(할당 실패).
    virtual Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                         const AssetIndex& index) const noexcept {
        (void)writer;
        (void)entry;
        (void)index;
        return Result<bool>::Success(false);
    }

    // 이 프로파일에서 entry(대상 — 이 처리기의 타입)가 dependency 간선(Hard·Soft만 묻는다)을
    // 어떻게 쓰는지 답한다(Docs/Design/AssetSystem 10.2절 "IG1c1 개정" — 예: 모바일 프로파일의 HQ
    // 라이트맵 텍스처는 Skip, 레벨의 Soft 조명 자료는 Follow, 스트리밍 레벨이면 Through). 대상
    // 계산과 에디터 소스의 준비 폐포가 이 답으로 간선을 따라간다(CookDependencyFollowed). 색인
    // 정보(entry의 태그·의존)와 프로파일만 본다(패키지를 열지 않는다). 같은 입력이면 같은 답이어야
    // 하고, 할당하지 않으며 Registry와 인스턴스의 가변 상태를 건드리지 않는다 — 에디터 소스 Thread
    // 방식에서는 준비 스레드(대상 계산)와 소스 소유 스레드(Begin의 준비 폐포)가 동시에 부른다.
    // 계약: Skip이라고 답한 의존을 쿠킹 패키지에 남기지 않는다(Through도 같다. 남기면 매니페스트
    // 검증이 실패해 쿠킹이 게시되지 않는다). 기본은 Default다.
    virtual CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept {
        (void)entry;
        (void)profile;
        (void)dependency;
        return CookDependencyRule::Default;
    }

    // entry가 Build로 의존하는 target을 어떻게 쓰는지 답한다(Docs/Design/AssetSystem 10.2절 "Build
    // 간선" — 예: 머티리얼 함수는 Through, 그 함수가 읽는 텍스처는 Follow). 내용을 펼쳐 넣는 에셋의
    // 참조가 이 처리기의 쿠킹 패키지에 Hard로 들어갈 수 있을 때 답한다. Default와 Skip은 따라가지
    // 않는다. Follow는 대상으로 한다(진단은 Hard와 같다). Through는 거쳐 간다(쿠킹에서 빠지는
    // EditorOnly 타입·NeverCook 에셋도 거쳐 간다). target은 색인의 항목이다(없는 의존은 묻지
    // 않는다). 그 밖의 계약은 ClassifyCookDependency와 같다. 기본은 Default다.
    virtual CookDependencyRule
    ClassifyBuildDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                            const AssetIndexEntry& target) const noexcept {
        (void)entry;
        (void)profile;
        (void)target;
        return CookDependencyRule::Default;
    }

    // entry가 저장한 의존에 없는 Hard 의존을 out 끝에 더한다(Docs/Design/SparksRelease.ko.md 4.1절
    // — 예: 레벨에 든 Sparks 클래스가 함수에서 쓰는 에셋). 쿠커는 이 간선을 저장한 Hard와 같게
    // 본다: 대상으로 따라가고(없으면 MissingDependency, 쿠킹에서 뺀 에셋이면 NeverCookReferenced),
    // entry의 cookKey에 그 대상의 키를 넣고, 그 대상을 먼저 쿠킹한다. Cook이 쿠킹 패키지에 Hard로
    // 남기는 의존은 저장한 것이거나 여기서 준 것이어야 한다. 순서·중복·빈 id·이미 저장한 Hard는
    // 쿠커가 정리한다. 입력과 스레드 규칙은 ClassifyCookDependency와 같다. 다만 할당할 수 있다.
    // 기본은 더하지 않는다. 오류: 할당 실패.
    //
    // 사용 예:
    //   Result<void> AppendCookDependencies(const AssetIndexEntry& entry,
    //                                       Array<AssetId>& out) const noexcept override {
    //       return out.TryPushBack(themeOf(entry));
    //   }
    virtual Result<void> AppendCookDependencies(const AssetIndexEntry& entry,
                                                Array<AssetId>& out) const noexcept {
        (void)entry;
        (void)out;
        return Result<void>::Success();
    }

    // 색인을 읽어 entry가 저장한 의존에 없는 Hard 의존을 out 끝에 더한다(Docs/Design/AssetSystem
    // 10.7절 — 예: Plume 시스템이 이름으로 읽는 매개변수 컬렉션, 색인 태그로 namespace를 푼다).
    // 뜻은 AppendCookDependencies와 같다(쿠커가 저장한 Hard와 같게 보고, Cook이 남기는 Hard는 준
    // 것의 부분 집합이어도 된다). 같은 색인이면 같은 답이어야 하고(부분·전체 쿠킹이 같다 —
    // WriteDerivedKey와 같은 규칙) 패키지를 열지 않는다. 스레드 규칙은 ClassifyCookDependency와
    // 같다(대상 계산과 에디터 준비 폐포가 동시에 부른다 — 색인 읽기와 할당만 한다). 기본은 더하지
    // 않는다. 오류: 색인 조회 오류, 할당 실패.
    virtual Result<void> AppendIndexedCookDependencies(const AssetIndexEntry& entry,
                                                       const AssetIndex& index,
                                                       Array<AssetId>& out) const noexcept {
        (void)entry;
        (void)index;
        (void)out;
        return Result<void>::Success();
    }

    // 이 타입의 에셋을 하드 의존 예산(TargetProfile hardDependencyBudgetKb)으로 보는지다. 참이면
    // 게시 전에 에셋마다 Hard 의존 폐포의 패키지 크기를 본다(PrimaryAsset은 타입과 무관하게 본다).
    // 한 번에 통째로 만드는 에셋(prefab)이 참이다. 기본은 거짓이다.
    virtual bool BudgetsHardDependencies() const noexcept {
        return false;
    }

    // 이 타입의 에셋이 게임 서버와 클라이언트에서 같아야 하는지다(레벨과 prefab —
    // Docs/Design/GameNetworking 6.69절). 참이면 Cook이 context.contentHash를 채운다. 그것이
    // 매니페스트에 남아 접속할 때 견주는 전체 해시가 된다. 쿠킹 대상과 압축이 달라도 같은 값이어야
    // 한다. 답을 바꾸면 버전 Guid도 바꾼다(재사용한 항목에는 해시가 없다). 기본은 거짓이다.
    //
    // 사용 예(Cook 안):
    //   NuggetKeyWriter writer;
    //   WriteWorldBodyContent(writer, body, types, subobjects);
    //   auto hash = writer.Finish();
    //   if (!hash) { return Result<void>::Failure(hash.Error()); }
    //   context.contentHash = hash.Value();
    virtual bool HasContentHash() const noexcept {
        return false;
    }

    // 이 타입과 그 파생의 에셋이 cook 설정의 규칙 없이도 PrimaryAsset인지다(Docs/Design/AssetSystem
    // 10.2절 "AB6a 개정"). 아무도 참조하지 않고 실행 때 목록에서 찾아 쓰는 타입이 참으로 답한다(예:
    // 능력의 연출 에셋 — Docs/Design/Abilities 8.5절). 전체 쿠킹에서 뿌리가 된다. 제외 폴더와 꺼진
    // 플러그인은 규칙으로 고른 것과 같이 빠진다. 기본은 거짓이다. 할당하지 않고 profile만 본다.
    virtual bool AlwaysPrimary(const TargetProfile& profile) const noexcept {
        (void)profile;
        return false;
    }

    // 이 타입의 에셋이 디렉터리나 PrimaryAsset 규칙만으로 쿠킹의 뿌리가 될 수 있는지다
    // (Docs/Design/AssetSystem 10.2절 "HL2 개정"). 거짓은 도구의 입력이나 중간 결과라 게임이 읽지
    // 않는 타입이다(예: 레벨의 HLOD 굽기 결과). `/Game/Maps/`처럼 그런 에셋을 품은 디렉터리를
    // 쿠킹해도 진단 없이 빠진다. 에셋 경로로 지정했거나 다른 에셋의 간선이 닿으면 그대로 대상이다.
    // 할당하지 않고 상태를 보지 않는다.
    virtual bool CanBeRuleRoot() const noexcept {
        return true;
    }

    // 이 타입의 에셋이 언어별 에셋 판(`/<마운트>/Localized/<언어>/…` —
    // Docs/Design/Localization 6.5절)을 가질 수 있는지다. 거짓이면 대상 계산이 그 타입의 판을 쿠킹
    // 오류 LocalizedVariantTypeNotSupported로 거부한다(LZ5d2c — 원본 AssetId로 다른 자료와 맞물리는
    // Prefab·레벨). 기본은 참이다. 할당하지 않고 상태를 보지 않는다.
    virtual bool AcceptsLocalizedVariants() const noexcept {
        return true;
    }

    // 쿠킹 패키지를 context.sink에 쓴다. 기본: WritePackage(kind Cooked, profileId·profileSettings·
    // cookerVersion, 프로파일 bulkCodec·bulkAlignment(0이면 PackageDefaultCookedBulkAlignment),
    // bulkSource, softReferenceCheck, sidecar·optionalSidecar — 출력이 null이면 Optional → Sidecar
    // → Package로 배치를 바꿔 쓴다, AssetSystem 21.1 6). 오류: WritePackage의 오류(진단은
    // context.failure).
    virtual Result<void> Cook(CookContext& context) const noexcept;

protected:
    // 기본 Cook의 쓰기다. bulk 정렬은 max(프로파일 값(0이면 기본), minimumBulkAlignment)다 —
    // 처리기가 렌더 요구 같은 더 큰 정렬을 쓸 때(텍스처 스트리밍 덩어리 4 KiB — AssetSystem 12.14절
    // A5j3). minimumBulkAlignment 0이면 프로파일 값 그대로다. 오류는 Cook과 같다.
    static Result<void> WriteCookedPackage(CookContext& context,
                                           uint32 minimumBulkAlignment) noexcept;
};

// 기본 처리기의 정체성이다(기본 Cook의 출력 의미가 바뀌면 버전을 바꾼다).
inline constexpr NuggetProcessorId DefaultCookProcessorId{
    Guid{0x524f434b44454643ull, 0x0000000000000001ull},
    Guid{0x524f434b44454656ull, 0x0000000000000001ull}};

// 기본 처리기다(처리기 테이블의 fallback — Asset 루트).
class DefaultCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }
};

// 사람이 만드는 도구 설정 에셋의 처리기 정체성이다.
inline constexpr NuggetProcessorId ToolInputCookProcessorId{
    Guid{0x524f434b544f4f4cull, 0x0000000000000001ull},
    Guid{0x524f434b544f4f56ull, 0x0000000000000001ull}};

// 에디터 도구만 읽는 설정 에셋의 처리기다(예: HLOD 층). 디렉터리 쿠킹에 딸려 나가지 않는다. 게임
// 에셋이 참조하면 기본 처리기처럼 쿠킹한다. 상태가 없어 여러 타입이 하나를 함께 쓴다.
//
// 사용 예:
//   if (auto added = table.Register(GeneratedType<HlodLayerAsset>::Id(), toolInput); !added) {
//       return added;
//   }
class ToolInputCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return ToolInputCookProcessorId;
    }

    bool CanBeRuleRoot() const noexcept override {
        return false;
    }
};

// 대표 에셋 타입 → 처리기 테이블이다. 처리기는 빌림이다(테이블보다 오래 산다). 등록은 한 스레드에서
// 하고, 등록을 마친 뒤의 Find는 여러 스레드가 동시에 불러도 된다(에디터 소스 Thread 방식 — 준비
// 스레드와 소스 소유 스레드).
class ROCKS_ASSETCOOKER_API CookProcessorTable {
public:
    // fallback은 base 사슬에 등록 처리기가 없을 때 쓰는 처리기다(보통 기본 처리기).
    CookProcessorTable(Allocator& allocator, TypeRegistry& types,
                       const CookProcessor& fallback) noexcept;

    CookProcessorTable(const CookProcessorTable&) = delete;
    CookProcessorTable& operator=(const CookProcessorTable&) = delete;

    // type의 처리기를 등록한다. 오류: 0 type InvalidArgument, 이미 등록한 type AlreadyExists, 할당
    // 실패.
    Result<void> Register(TypeId type, const CookProcessor& processor) noexcept;

    // type부터 base 사슬로 올라가 가장 가까운 등록 처리기를 준다(없으면 fallback). 오류: 사슬의
    // 타입 조회 오류(미등록 NotFound·클래스 아님 TypeMismatch·종료 뒤 ShuttingDown 등 —
    // TypeRegistry Acquire 그대로), 0 type InvalidArgument.
    Result<const CookProcessor*> Find(TypeId type) const noexcept;

    // AlwaysPrimary가 profile에서 참인 처리기의 등록 타입을 out에 등록 순서로 붙인다. 파생은 넣지
    // 않는다(쓰는 쪽이 파생까지 고른다). 오류: 할당 실패.
    Result<void> AppendAlwaysPrimaryTypes(const TargetProfile& profile,
                                          Array<TypeId>& out) const noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    // 처리기를 등록 순서로 도는 길이다. 마지막은 기본 처리기다. 여러 타입에 등록한 처리기는 여러 번
    // 나온다.
    usize ProcessorCount() const noexcept {
        return entries_.Size() + 1;
    }

    // index는 ProcessorCount보다 작다.
    const CookProcessor& ProcessorAt(usize index) const noexcept {
        return index < entries_.Size() ? *entries_[index].processor : *fallback_;
    }

    // 이 프로파일에서 생성기의 파생 에셋을 쿠킹하는지 답한다. 같은 프로파일이면 같은 답이어야 하고,
    // 여러 스레드가 함께 부른다.
    using DerivedCookFilter = bool (*)(const TargetProfile& profile) noexcept;

    // 파생 에셋 생성기를 등록한다(빌림 — 테이블보다 오래 산다. Docs/Design/AssetSystem 24.3절).
    // isCooked가 거짓을 답하는 프로파일은 이 생성기의 선언을 없는 것으로 본다(24.5절 — null이면 늘
    // 쿠킹한다). 오류: 이름 규칙 위반 InvalidArgument, 같은 이름 AlreadyExists, 할당 실패(어느 쪽도
    // 테이블은 그대로다).
    //
    // 사용 예:
    //   table.AddDerivedGenerator(polyteMesh, [](const TargetProfile& profile) noexcept {
    //       return profile.polyte;
    //   });
    Result<void> AddDerivedGenerator(const DerivedAssetGenerator& generator,
                                     DerivedCookFilter isCooked = nullptr) noexcept;

    // 생성기 이름 generator의 파생 에셋을 profile에서 쿠킹하는지다. 등록하지 않은 이름과 거르개가
    // 없는 생성기는 참이다. 색인의 간선에는 CookDerivedEdges를 쓴다.
    bool CooksDerived(StringView generator, const TargetProfile& profile) const noexcept;

    // 등록한 파생 에셋 생성기다(색인 풀기 ResolveDerivedAssets와 패키지 집합의 설정에 준다).
    const DerivedAssetGeneratorTable& DerivedGenerators() const noexcept {
        return derivedGenerators_;
    }

    // 테이블이 타입을 조회하는 등록소다(처리기 등록 함수가 처리기에 건다 — 생성 때 등록소를 모르는
    // 처리기).
    TypeRegistry& Types() const noexcept {
        return *types_;
    }

    // 에셋이 고른 Sparks 클래스(색인 태그 Asset.ScriptClass — Docs/Design/ScriptRuntime/
    // 54-EI11.ko.md 54.8절)의 쿠킹 공급을 건다. 처리기와 관계없이 모든 타입의 에셋에 쓴다. null이면
    // Sparks 클래스가 없는 것으로 본다. 공급은 표보다 오래 산다(프로그램을 여닫는 쪽은
    // ScriptClassCookSourceLink를 건다). 처리기 등록과 같은 때에 부른다.
    //
    // 사용 예: table.SetScriptClassCookSource(&processors.scriptClasses);
    void SetScriptClassCookSource(const ScriptClassCookSource* source) noexcept {
        scriptClasses_ = source;
    }

    // entry가 고른 Sparks 클래스들이 함수에서 쓰는 하드 에셋을 out 끝에 더한다(순서·중복은 정하지
    // 않는다). 해석하지 못한 태그 값은 건너뛴다(WriteScriptClassKey가 그 수를 키에 담는다). 오류:
    // 할당 실패.
    Result<void> AppendScriptClassAssets(const AssetIndexEntry& entry,
                                         Array<AssetId>& out) const noexcept;

    // entry가 고른 Sparks 클래스들의 코드를 writer에 쓰고 true다. 고른 클래스가 없으면 쓰지 않고
    // false다(그런 에셋의 cookKey는 그대로다). 오류: 공급의 오류, 할당 실패.
    Result<bool> WriteScriptClassKey(NuggetKeyWriter& writer,
                                     const AssetIndexEntry& entry) const noexcept;

    // 이 실행의 쿠킹 규칙이다(호스트가 처리기를 등록하기 전에 건다 — 빌리고, 표보다 오래 산다).
    // 결과가 쿠킹 규칙에 달린 처리기가 등록 때 읽는다(예: 머티리얼의 렌더 경로 — LayeredSurface
    // 8.4절). 걸지 않으면 null이다(기본 규칙으로 본다).
    void SetSettings(const CookSettings* settings) noexcept {
        settings_ = settings;
    }

    const CookSettings* Settings() const noexcept {
        return settings_;
    }

    // 쿠킹 대상의 게임이 모르는 타입이다(type의 GuidLess 순서 — ProjectCookPluginMounts가 모은다,
    // Docs/Design/BuildTargets 3.15절 BD66). 이 타입이 든 쿠킹 결과는 오류다. 호스트가 처리기를
    // 등록하기 전에 건다(본문 처리기가 등록 때 읽어 키에 넣는다). 빌리고, 이 테이블로 하는 쿠킹이
    // 끝날 때까지 산다. 걸지 않으면 아무 타입도 막지 않는다.
    //
    // 사용 예: table.SetUnavailableTypes(pluginMounts.UnavailableTypes());
    void SetUnavailableTypes(Span<const CookUnavailableType> types) noexcept {
        unavailable_ = types;
    }

    Span<const CookUnavailableType> UnavailableTypes() const noexcept {
        return unavailable_;
    }

private:
    struct Entry {
        TypeId type{};
        const CookProcessor* processor = nullptr;
    };

    TypeRegistry* types_;
    const CookProcessor* fallback_;
    const ScriptClassCookSource* scriptClasses_ = nullptr;
    const CookSettings* settings_ = nullptr;
    Span<const CookUnavailableType> unavailable_{};
    Array<Entry> entries_;
    // 거르개가 있는 생성기다.
    struct DerivedFilter {
        const DerivedAssetGenerator* generator = nullptr;
        DerivedCookFilter isCooked = nullptr;
    };

    DerivedAssetGeneratorTable derivedGenerators_;
    Array<DerivedFilter> derivedFilters_;
};

} // namespace rocks
