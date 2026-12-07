#pragma once

#include <Prefab/PrefabArchetype.h>

// 해석된 프리팹 원형 캐시와 조회 길이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5절 PF2d).
namespace rocks {

// 해석된 원형 캐시다(Game 스레드 — 만든 쪽이 소유한다). AssetId마다 항목 하나다: 같은 AssetId에
// 다른 revision을 넣으면 옛 항목을 버린다(편집기에서 저장마다 옛 revision이 쌓이지 않는다). 항목은
// 성공(원형) 또는 키를 구한 뒤의 실패(오류·진단 코드)다. 캐시 밖에서 SharedPtr을 쥔 쪽(진행 중
// spawn)은 항목이 버려져도 그대로 쓴다.
//
// 이 생성자는 편집기 형태다(관찰자 없음 — 저장 뒤 키가 바뀌면 다음 조회가 옛 항목을 바꾸고,
// 패키지를 닫으면 Forget으로 정리한다). 게임 형태(AssetManager Discard 관찰자)는 PF2d3이 더한다.
//
// 사용 예(편집기):
//   PrefabArchetypeCache cache(allocator);
//   auto archetype = GetPrefabArchetype(cache, allocator, types,
//   ClassDefaultsConfiguration::Editor,
//                                       package, asset, id, &diagnostic);
class ROCKS_PREFAB_API PrefabArchetypeCache {
public:
    explicit PrefabArchetypeCache(Allocator& allocator) noexcept;

    PrefabArchetypeCache(const PrefabArchetypeCache&) = delete;
    PrefabArchetypeCache& operator=(const PrefabArchetypeCache&) = delete;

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
    // 실패(OutOfMemory)는 기억하지 않는다(3.11절 — 다시 시도한다). 오류: error None
    // InvalidArgument, 할당 실패.
    Result<void> RememberFailure(AssetId asset, const ContentHash& revision, ErrorCode error,
                                 AssetDiagnosticCode code) noexcept;

    // asset 항목을 버린다(없으면 아무것도 하지 않는다).
    void Forget(AssetId asset) noexcept;

    usize Size() const noexcept {
        return entries_.Count();
    }

private:
    struct Entry {
        ContentHash revision{};
        SharedPtr<const PrefabArchetype> archetype;
        ErrorCode error = ErrorCode::None;
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
    };

    Result<void> Put(AssetId asset, Entry&& entry) noexcept;

    HashMap<Guid, Entry> entries_;
};

// asset(package의 대표 PrefabAsset, id)의 해석된 원형이다(PF3 spawn이 쓰는 조회 길 — Game 전용):
// resolvedRevision 키를 구하고 캐시를 본다. 적중하면 본문을 복사하지 않는다. 기억한 실패면 그
// 오류다. 없으면 입력을 복사해 해석하고 결과를 넣는다(키를 구한 뒤의 해석 실패는 할당 실패 말고는
// 기억한다 — 키 전 실패(미등록 타입·지문 실패)와 입력 복사 실패(지연 읽기)는 기억하지 않는다).
// failure는 들어올 때 비운다.
//
// 오류(failure 진단): ComputePrefabResolvedRevision의 오류, 기억한 실패(그 오류·진단 코드),
// CopyPrefabArchetypeInput의 오류, ResolvePrefabArchetype의 오류, 캐시 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
GetPrefabArchetype(PrefabArchetypeCache& cache, Allocator& allocator, TypeRegistry& types,
                   ClassDefaultsConfiguration configuration, const Package& package,
                   const PrefabAsset& asset, AssetId id,
                   AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
