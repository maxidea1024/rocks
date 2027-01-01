#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Prefab/PrefabArchetype.h>

// 해석된 프리팹 원형 캐시와 조회 길이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5절 PF2d).
namespace rocks {

class NamePool;

// 키 메모의 의존 하나다(그 prefab의 걷기 때 판정 자료 — 같은 걷기에서 다시 만나도 판정한다).
// 높이는 그 prefab 아래 간선 깊이 증가(중첩 +1, 중첩 안 추가 중첩 +2) 합의 최댓값, 사슬 길이는
// 그 prefab부터의 기준 간선 수, 노드 수는 펼침 노드 수 추정이다. contentRevision은 입력 모으기가
// 복사한 지금 내용과 대조한다(어긋나면 메모가 낡았다).
struct PrefabKeyMemoDependency {
    AssetId asset{};
    ContentHash key{};
    ContentHash contentRevision{};
    uint32 height = 0;
    uint32 baseLength = 0;
    uint32 nodes = 0;
};

// 기준·중첩 있는 prefab의 키 메모다(Docs/Design/Prefab 15.13절 — 걷기 사이에 키 재귀를 다시 하지
// 않는다). 의존은 자기 포함 그 아래 모든 prefab이다(AssetId 정렬·중복 없음 — 더 넓을 수는 있다:
// 메모에서 옮긴 prefab의 의존은 옮긴 메모 전체로 센다. 넓으면 Forget이 더 지울 뿐이다). 키는 구성의
// 클래스 기본값 지문을 담으므로 구성이 다른 걷기는 메모를 쓰지 않는다.
struct PrefabKeyMemo {
    explicit PrefabKeyMemo(Allocator& allocator) noexcept : dependencies(allocator) {
    }

    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    Array<PrefabKeyMemoDependency> dependencies;
};

// 해석된 원형 캐시다(Game 스레드 — 만든 쪽이 소유한다). AssetId마다 항목 하나다: 같은 AssetId에
// 다른 revision을 넣으면 옛 항목을 버린다(편집기에서 저장마다 옛 revision이 쌓이지 않는다). 항목은
// 성공(원형) 또는 키를 구한 뒤의 실패(오류·진단 코드)다. 캐시 밖에서 SharedPtr을 쥔 쪽(진행 중
// spawn)은 항목이 버려져도 그대로 쓴다.
//
// 형태는 둘이다:
// - 편집기 형태(관찰자 없음 — EditorPackageSet에는 AssetManager가 없다): 저장 뒤 키가 바뀌면 다음
//   조회가 옛 항목을 바꾸고, 패키지를 닫으면 Forget으로 정리한다.
// - 게임 형태: AttachDiscardObserver로 AssetManager Discard 통지를 걸면 상주가 끝난 에셋의 항목을
//   통지가 버린다(AS 11.7절 15). 캐시는 AssetManager보다 먼저 없앤다.
//
// 수명 조건:
// - 항목의 원형은 본문 타입 TypeLease를 쥔다. 그 타입의 등록 해제(플러그인 내리기)·TypeRegistry
//   종료 전에 Clear하거나 캐시를 없앤다(남은 lease가 있으면 해제는 Busy다).
// - GetPrefabArchetype에 넘긴 allocator(원형 메모리)는 캐시와 캐시 밖에서 쥔 원형보다 오래 산다.
// - 캐시 하나는 구성 하나(Editor 또는 Cooked)에만 쓴다 — 섞으면 같은 AssetId 항목이 서로를
//   밀어낸다.
//
// 사용 예(편집기):
//   PrefabArchetypeCache cache(allocator);
//   auto archetype = GetPrefabArchetype(cache, allocator, types,
//                                       ClassDefaultsConfiguration::Editor, package, asset, id,
//                                       &diagnostic);
//   if (archetype) { spawn(archetype.Value()); }
//   cache.Forget(id);   // 패키지를 닫을 때
class ROCKS_PREFAB_API PrefabArchetypeCache {
public:
    explicit PrefabArchetypeCache(Allocator& allocator) noexcept;

    // 걸린 Discard 관찰자를 해제한다(DetachDiscardObserver).
    ~PrefabArchetypeCache();

    PrefabArchetypeCache(const PrefabArchetypeCache&) = delete;
    PrefabArchetypeCache& operator=(const PrefabArchetypeCache&) = delete;

    // manager의 Discard 통지를 건다(게임 형태 — 통지가 받은 AssetId마다 Forget한다). Game 스레드,
    // AssetManager callback 밖에서 부른다. manager는 Detach·소멸까지 살아야 한다.
    //
    // 사용 예(게임):
    //   PrefabArchetypeCache cache(allocator);
    //   if (auto attached = cache.AttachDiscardObserver(manager); !attached) { return attached; }
    //
    // 오류: 이미 걸었음 AlreadyExists, AssetManager::AddDiscardObserver의 오류(시작 전
    // InvalidArgument, WrongThread, callback 안 WrongContext, Shutdown 뒤 ShuttingDown, 상한
    // CapacityExceeded).
    Result<void> AttachDiscardObserver(AssetManager& manager) noexcept;

    // 걸린 관찰자를 해제한다(없으면 아무것도 하지 않는다 — AssetManager Shutdown 뒤에도 된다).
    // 해제가 실패하면(AssetManager callback·관찰자 안 WrongContext, 다른 스레드 WrongThread 등)
    // 관찰자가 사라진 캐시를 가리키게 되므로 계약 위반이다(오류 이름을 Error 로그로 남기고
    // platform::Fatal). 소멸도 같다.
    void DetachDiscardObserver() noexcept;

    // (asset, revision)의 원형이다(없거나 실패 항목이면 null).
    SharedPtr<const PrefabArchetype> Find(AssetId asset,
                                          const ContentHash& revision) const noexcept;

    // (asset, revision)에 기억한 실패다(없으면 ErrorCode::None). code가 있으면 진단 코드를 받는다.
    ErrorCode FindFailure(AssetId asset, const ContentHash& revision,
                          AssetDiagnosticCode* code = nullptr) const noexcept;

    // 원형을 넣는다(같은 AssetId의 옛 항목 — 다른 revision·실패 — 을 바꾼다). 오류: null
    // InvalidArgument, 할당 실패.
    Result<void> Insert(SharedPtr<const PrefabArchetype> archetype) noexcept;

    // (asset, revision)의 실패를 기억한다(같은 AssetId의 옛 항목을 바꾼다). 할당
    // 실패(OutOfMemory)와 부른 때의 환경이 원인인 실패(WrongContext·Busy)는 기억하지 않는다(3.11절
    // — 같은 내용이 다음에는 될 수 있어 다시 시도한다). 오류: error None InvalidArgument, 할당
    // 실패.
    Result<void> RememberFailure(AssetId asset, const ContentHash& revision, ErrorCode error,
                                 AssetDiagnosticCode code) noexcept;

    // configuration으로 센 asset의 키 메모다(없거나 구성이 다르면 null — 다음 캐시 변경까지 쓴다).
    const PrefabKeyMemo* FindKeyMemo(AssetId asset,
                                     ClassDefaultsConfiguration configuration) const noexcept;

    // asset의 키 메모를 넣는다(옛 메모를 바꾼다). 의존에 asset 자신이 있어야 한다. 오류: 자신이
    // 의존에 없음 InvalidArgument, 할당 실패(메모 없이 계속해도 된다 — 메모는 최적화다).
    Result<void> RememberKeyMemo(AssetId asset, PrefabKeyMemo&& memo) noexcept;

    // (asset, code, related)의 키 전 실패를 처음 보는지다(처음이면 기록하고 참 — 호출자가 Error
    // 로그를 남긴다, 이미 보았으면 거짓). 기록 할당이 실패하면 참이다(로그가 한 번 더 남는다).
    bool NoteFirstFailure(AssetId asset, AssetDiagnosticCode code, AssetId related) noexcept;

    // asset이 뿌리인 실패 로그 기록을 모두 버린다(걷기 성공 뒤 — 고친 뒤 다시 깨지면 다시 로그가
    // 남는다). 없으면 아무것도 하지 않는다.
    void ForgetFailureLog(AssetId asset) noexcept;

    // asset 항목·asset의 키 메모·의존에 asset이 든 키 메모·asset이 뿌리거나 related인 실패 로그
    // 기록을 버린다(없으면 아무것도 하지 않는다 — 없던 기준·중첩이 생겼다 다시 사라지면 다시
    // 로그가 남는다).
    void Forget(AssetId asset) noexcept;

    // 모든 항목·키 메모·실패 로그 기록을 버린다(타입 등록 해제 전 — 위 수명 조건, 키 메모도 지금
    // 등록의 지문으로 센 키다).
    void Clear() noexcept;

    usize Size() const noexcept {
        return entries_.Count();
    }

private:
    struct Entry {
        ContentHash revision{};
        SharedPtr<const PrefabArchetype> archetype;
        ErrorCode error = ErrorCode::None;
        AssetDiagnosticCode code{};
    };

    // 키 전 실패 로그 기록 하나다.
    struct LoggedFailure {
        AssetId asset{};
        AssetDiagnosticCode code{};
        AssetId related{};
    };

    Result<void> Put(AssetId asset, Entry&& entry) noexcept;
    static void OnDiscard(Span<const AssetId> assets, void* user) noexcept;

    HashMap<Guid, Entry> entries_;
    HashMap<Guid, PrefabKeyMemo> memos_;
    Array<LoggedFailure> loggedFailures_;
    AssetManager* manager_ = nullptr;
    AssetDiscardObserverId observer_{};
};

// asset(package의 대표 PrefabAsset, id — 구성 칸 없는 평범한 prefab)의 해석된 원형이다(평범한
// prefab의 조회 길 — Game 전용, 구성 칸이 있을 수 있으면 GetPrefabArchetypeById가 이것을 부른다):
// resolvedRevision 키를 구하고 캐시를 본다. 적중하면 본문을 복사하지 않는다. 기억한 실패면 그
// 오류다. 없으면 입력을 복사해 해석하고 결과를 넣는다(키를 구한 뒤의 해석 실패는 할당 실패 말고는
// 기억한다 — 키 전 실패(미등록 타입·지문 실패)와 입력 복사 실패(지연 읽기)는 기억하지 않는다).
// 기억은 오류와 진단 코드만 담는다(detail·section·related는 첫 실패에만 있다). 실패를 기억하는
// 할당이 실패하면 Warning 로그를 남기고 해석 오류를 그대로 돌려준다(기억은 최적화다). failure는
// 들어올 때 비운다. names는 package를 연 Registry의 이름 pool이다. 편집기 본문에 클래스에서 사라진
// 선언 부분이 있을 때 쓴다(RefreshVanishedPrefabInput).
//
// 사용 예(PF3 spawn):
//   AssetDiagnostic diagnostic;
//   auto archetype = GetPrefabArchetype(cache, allocator, types, configuration, package, asset, id,
//                                       &diagnostic);
//   if (!archetype) { return Fail(archetype.Error(), diagnostic); }
//
// 오류(failure 진단): 구성 칸 있는 prefab은 계약 위반 InvalidArgument와 Error 로그(기억하지
// 않는다 — Docs/Design/Prefab 15.26절), ComputePrefabResolvedRevision의 오류, 기억한 실패(그
// 오류·진단 코드),
// CopyPrefabArchetypeInput의 오류, ResolvePrefabArchetype의 오류, 원형을 넣는 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
GetPrefabArchetype(PrefabArchetypeCache& cache, Allocator& allocator, TypeRegistry& types,
                   ClassDefaultsConfiguration configuration, const Package& package,
                   const PrefabAsset& asset, AssetId id, AssetDiagnostic* failure = nullptr,
                   NamePool* names = nullptr) noexcept;

} // namespace rocks
