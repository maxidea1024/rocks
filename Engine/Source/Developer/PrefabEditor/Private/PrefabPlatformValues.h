#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabOverride.h>

namespace rocks::prefab_editor_detail {

// 레벨에 놓은 프리팹의 덮어쓰기에 든 플랫폼별 값을 쿠킹 대상 프로파일의 값으로 바꾼다
// (Docs/Design/VirtualTexture 5.4절 4). 배치는 바뀐 값만 갖고 게임이 쿠킹 원형 위에 적용하는데,
// 원형에는 푼 값만 있고 perPlatform 항목은 에디터의 것이라 쿠킹이 뺀다.
//
// - 플랫폼별 값의 일부만 덮어쓴 항목(값 항목 defaultValue, key 항목 perPlatform[이름])은 배치를 다
//   적용한 편집기 원형의 값 하나로 줄인다: Collect로 자리를 모으고 CheckPrefabArchetypeEditorOnly가
//   Reads()를 채운 뒤 Apply가 그 자리의 항목을 defaultValue 값 항목 하나로 바꾼다. 원형의 값과
//   같아도 쓴다.
// - 통째로 적는 값(배열, Map, Optional)의 payload와 추가 노드의 record 안에 든 값은 Apply가 그
//   자리에서 바꾼다.
//
// 사용 예(배치 쿠커):
//   PrefabPlatformValues platform(allocator, types, names, profileId);
//   if (auto found = platform.Collect(set, *expanded); !found) { return found; }
//   // CheckPrefabArchetypeEditorOnly(…, profileId, platform.Reads())
//   if (auto applied = platform.Apply(set); !applied) { return applied; }
//
// 스레드: 쿠커 스레드 하나가 쓴다.
class PrefabPlatformValues {
public:
    // names와 profileId는 이 값보다 오래 산다. profileId가 비면 아무것도 하지 않는다.
    PrefabPlatformValues(Allocator& allocator, TypeRegistry& types, NamePool& names,
                         StringView profileId) noexcept;

    PrefabPlatformValues(const PrefabPlatformValues&) = delete;
    PrefabPlatformValues& operator=(const PrefabPlatformValues&) = delete;

    // set에서 플랫폼별 값 안을 가리키는 항목의 자리를 모은다. expanded는 set을 적용한 편집기
    // 원형이다. 그 원형에 없는 주소(지운 노드, 고아)는 건너뛴다(쿠킹 검사가 판정한다). 오류: 노드
    // 타입 표 읽기의 오류, 주소 찾기의 NotFound 밖 오류, 할당 실패.
    Result<void> Collect(const PrefabOverrideSet& set, const PrefabArchetype& expanded) noexcept;

    // 읽을 값들이다(Collect 뒤, 다음 Collect까지 유효).
    Span<PrefabPlatformRead> Reads() noexcept {
        return reads_.View();
    }

    // 읽은 값으로 set을 고친다. set은 Collect에 준 집합이다. 오류: 저장된 플랫폼별 값의 Record나
    // payload가 깨졌으면 CorruptData, 할당 실패. 실패하면 set은 일부만 바뀐 채다(쿠킹이 실패한다).
    Result<void> Apply(PrefabOverrideSet& set) noexcept;

private:
    struct Row {
        explicit Row(Allocator& allocator) noexcept : path(allocator) {
        }

        uint32 address = 0;
        uint32 node = 0;
        TypeId type{};
        Array<Guid> path;
    };

    static bool RowLess(const Row& left, const Row& right) noexcept;

    // 항목 (address, path)가 든 자리의 번호다(없으면 rows_.Size()).
    usize RowOf(uint32 address, Span<const Guid> path) const noexcept;

    Result<void> ResolvePayload(Name profile, uint32 wireType, Array<uint8>& payload) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    NamePool& names_;
    StringView profileId_;
    // (주소, 경로) 순이고 서로 다르다. 플랫폼별 값은 서로를 담지 않아 한 경로가 다른 경로의 접두가
    // 되지 않는다.
    Array<Row> rows_;
    // rows_와 같은 순서다.
    Array<PrefabPlatformRead> reads_;
};

} // namespace rocks::prefab_editor_detail
