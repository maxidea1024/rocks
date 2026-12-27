#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.h>
#include <WorldBody/WorldBody.h>

// 프리팹 쿠킹 평탄화다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 — 편집기 원형을 게임이
// 그대로 해석할 쿠킹 원형으로 다시 쓴다). 쿠커 전처리 몫이라 편집기 데이터 빌드에만 있다.
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// CookPrefabArchetype의 결과다.
struct PrefabCookedArchetype {
    explicit PrefabCookedArchetype(Allocator& allocator) noexcept
        : softUses(allocator), classUses(allocator) {
    }

    // 쿠킹 원형이다(Cooked 구성, ResolvedRevision = 쿠킹 키). 쿠커는 이 원형의 칸(본문·표·노드
    // 정보·경로 번호·경로 행·별칭)을 쿠킹 패키지에 쓴다 — 게임이 같은 칸으로 Finish를 다시 하므로
    // 게임 원형과 같다.
    SharedPtr<const PrefabArchetype> archetype;
    // Cooked 본문의 Soft 쓰임이다(EncodeWorldBody softUses — 의존 다시 분류 입력).
    Array<WorldBodySoftUse> softUses;
    // Cooked 본문 값이 고른 클래스다(TypeId 순·중복 없음 — EncodeWorldBody classUses). 쿠커가 그
    // 클래스의 하드 에셋을 이 prefab과 함께 상주시킨다(Docs/Design/ScriptRuntime/54-EI11.ko.md
    // 54.4절).
    Array<TypeId> classUses;
    // 뺀 노드 수다(EditorOnly 노드와 그 Outer 아래).
    uint32 omitted = 0;
};

// 편집기 원형 editor(Editor 구성 — GetPrefabArchetypeById로 펼친 것)를 쿠킹 원형으로 다시 쓴다
// (16.37.2절 C5):
//   1. 정책 없는 임시 Registry(names)에 editor 그래프 전부를 Editor 구성으로 한 트랜잭션에
//      올린다(부분 그래프 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E5).
//   2. 쿠킹 EditorOnly 검증(ValidateEditorOnlyObjects — 레벨 쿠킹과 같은 규칙)을 한다.
//   3. Outer 사슬에 EditorOnly 클래스 객체가 있는 노드를 빼고, 남는 Actor의 components에서 뺀
//      Component를 순서를 지켜 뺀다(StripEditorOnlyComponents).
//   4. 남은 노드를 원형 노드 순서로 편집기 그래프 구간마다 Cooked 구성 인코딩한다(16.38.1절 E7 —
//      남은 노드가 없는 그래프는 없애고, 그래프 사이 참조는 import). 뺀 노드를 가리키는 weak와
//      SoftEntityId는 빈 값(그래프 사이 weak는 PrefabGraphImportNone import)이다. Soft 쓰임은
//      그래프마다 합친다.
//   5. 경로 행·접두 별칭은 모두 남기고, 주소 별칭은 대상이 남은 것만 대상 정규 주소로 남긴다.
//      FinishPrefabArchetype(Cooked, resolvedRevision = cookedRevision)로 원형을 만든다.
// 남은 노드가 없으면 노드 0 원형(빈 본문)이고 Warning을 남긴다. 소유 스레드(쿠커 스레드) 전용이다.
// out은 들어올 때 비우고, failure는 들어올 때 비운다(진단 없는 실패도 failure.error에 담는다).
//
// 사용 예(쿠커):
//   PrefabCookedArchetype cooked(allocator);
//   auto made = CookPrefabArchetype(allocator, types, names, *editor, revision, cooked, &failure);
//   if (!made) { return made; }
//
// 오류(failure 진단 — asset = editor.Asset()): names null·editor가 Editor 구성이 아님·쿠킹 키 0
// InvalidArgument와 Error 로그, EditorOnly 검증 위반 InvalidArgument(첫 위반의 같은 이름 코드 —
// EditorOnlyRoot·EditorOnlyAttachment·EditorOnlyStrongReference, detail = 위반 수, 위반마다 Error
// 로그), Stage·Commit·EncodePrefabNodes·표 판정·FinishPrefabArchetype의 오류,
// 임시 Registry 닫기 오류, 할당 실패.
//
// profileId는 쿠킹 대상 프로파일 id다. 있으면 플랫폼별 값(PerPlatformFloat 등)을 그 프로파일의
// 값으로 쓴다(Docs/Design/VirtualTexture 5.4절). 비면 덮어쓴 값을 버리고 기본값을 쓴다.
ROCKS_PREFAB_API Result<void> CookPrefabArchetype(Allocator& allocator, TypeRegistry& types,
                                                  NamePool* names, const PrefabArchetype& editor,
                                                  const ContentHash& cookedRevision,
                                                  PrefabCookedArchetype& out,
                                                  AssetDiagnostic* failure = nullptr,
                                                  StringView profileId = {}) noexcept;

// CheckPrefabArchetypeEditorOnly가 원형에서 읽는 플랫폼별 값 하나다(레벨 배치 쿠커 — 배치가 그 값의
// 일부만 덮어썼을 때 다 합친 값이 필요하다, Docs/Design/VirtualTexture 5.4절 4).
struct PrefabPlatformRead {
    // 읽을 곳이다: 원형 노드 번호, 그 노드의 플랫폼별 값 필드까지의 필드 ID 사슬(읽는 동안 살아
    // 있어야 한다), 그 타입(IsPerPlatformType).
    uint32 node = 0;
    Span<const Guid> path{};
    TypeId type{};
    // 읽은 값이다: 대상 프로파일의 값(덮어쓴 값이 없으면 기본값)의 wire와 그 byte다.
    uint32 wireType = 0;
    uint32 byteCount = 0;
    uint8 bytes[sizeof(uint64)] = {};
};

// 편집기 구성 원형 archetype의 쿠킹 EditorOnly 검증이다(CookPrefabArchetype의 1–2단계와 같은
// 코드 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B8). 레벨 배치 쿠커가 배치 집합을 적용한
// 원형(ExpandPrefabOverrideSet)에 불러 집합이 바꾼 부착·참조도 본다. 노드 0 원형은 늘 지난다.
// 소유 스레드(쿠커 스레드) 전용이다. failure는 들어올 때 비운다.
//
// 사용 예(레벨 배치 쿠커):
//   if (auto checked = CheckPrefabArchetypeEditorOnly(allocator, types, names, *expanded,
//                                                     &failure);
//       !checked) { return checked; }
//
// reads가 있으면 검증을 지난 뒤 profileId 프로파일의 플랫폼별 값을 읽어 채운다(원형을 한 번만
// 올리려고 여기서 같이 한다).
//
// 오류(failure 진단 — asset = archetype.Asset()): names null·Editor 구성이 아님 InvalidArgument와
// Error 로그, reads의 노드가 원형 밖이거나 타입이 플랫폼별 값이 아님 InvalidArgument, 값 읽기의
// 오류(둘 다 Error 로그), 검증 위반 InvalidArgument(CookPrefabArchetype과 같은 코드·detail·위반마다
// Error 로그), Stage·Commit의 오류, 임시 Registry 닫기 오류, 할당 실패.
ROCKS_PREFAB_API Result<void>
CheckPrefabArchetypeEditorOnly(Allocator& allocator, TypeRegistry& types, NamePool* names,
                               const PrefabArchetype& archetype, AssetDiagnostic* failure = nullptr,
                               StringView profileId = {},
                               Span<PrefabPlatformRead> reads = {}) noexcept;

// 쿠킹 패키지 PrefabAsset의 원형 칸이다(16.37.2절 C1·30-Pf8cPartialGraphs 16.38.1절 E6). 쿠커가
// 에디터 객체의 같은 칸과 맞바꿔 쓰고, body는 패키지 bulk로 쓴다.
struct PrefabCookedFields {
    explicit PrefabCookedFields(Allocator& allocator) noexcept
        : body(allocator), nodeInfo(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          cookedPaths(allocator), cookedNodePaths(allocator), cookedAliases(allocator),
          cookedPathAliases(allocator), cookedGraphs(allocator) {
    }

    // 그래프 byte를 그래프 순서로 이은 본문이다(노드 0 원형은 빈다).
    Array<uint8> body;
    Array<PrefabNodeInfo> nodeInfo;
    Array<WorldBodyType> bodyTypes;
    Array<WorldBodySubobject> bodySubobjects;
    uint32 objectCount = 0;
    ContentHash cookedRevision{};
    Array<PrefabCookedPath> cookedPaths;
    Array<uint32> cookedNodePaths;
    Array<PrefabCookedAlias> cookedAliases;
    Array<PrefabCookedPathAlias> cookedPathAliases;
    Array<PrefabCookedGraph> cookedGraphs;
};

// 쿠킹 원형 cooked(CookPrefabArchetype 결과 — Cooked 구성)의 패키지 칸을 out에 채운다: 본문(그래프
// byte를 이음)·그래프 목록(byte 수·노드 수·표·import), 노드 정보, 표(그래프 표의 합집합), 노드 수,
// cookedRevision = ResolvedRevision(), 경로 행, 노드 경로 번호, 주소 별칭(대상 정규 주소 —
// PrefabCookedAliasLess 순), 접두 별칭(PrefabCookedPathAliasLess 순). 게임 해석이 이 칸으로 같은
// 원형을 만든다. out은 들어올 때와 실패할 때 비운다. 오류: cooked가 Cooked 구성이 아니거나 키 0
// InvalidArgument와 Error 로그, 그래프 표 합집합의 같은 키 지문이 다름 InvalidArgument와 Error
// 로그(인코딩 결함), 할당 실패.
//
// 사용 예(쿠커·시험의 쿠킹 패키지 쓰기):
//   PrefabCookedFields fields(allocator);
//   if (auto made = MakePrefabCookedFields(*cooked.archetype, fields); !made) { return made; }
ROCKS_PREFAB_API Result<void> MakePrefabCookedFields(const PrefabArchetype& cooked,
                                                     PrefabCookedFields& out) noexcept;

#endif

} // namespace rocks
