#pragma once

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/ClassDefaults.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabAsset.h>

// 프리팹 revision 해시다(Docs/Design/Prefab 11.4절·15.3절 contentRevision, 11.5절 resolvedRevision
// 형식).
namespace rocks {

// contentRevision 해시 도메인이다(형식 v2 — 15.3절).
inline constexpr char PrefabContentRevisionDomain[] = "Rocks.Prefab.Content.v2";

// contentRevision이 담는 variant·중첩 입력과 주소 별칭이다(PrefabAsset의 base·overrides·nested·
// crossReferences·aliases — 가리키는 값이 살아 있는 동안 쓴다). overrides가 null이면 빈 집합이다.
struct PrefabCompositionView {
    AssetId base{};
    const PrefabOverrideSet* overrides = nullptr;
    Span<const PrefabPlacement> nested;
    Span<const PrefabCrossReference> crossReferences;
    Span<const PrefabNodeAlias> aliases;
    Span<const PrefabPathAlias> pathAliases;
};

// asset의 variant·중첩 입력과 별칭이다(asset이 살아 있는 동안 쓴다).
inline PrefabCompositionView MakePrefabCompositionView(const PrefabAsset& asset) noexcept {
    return PrefabCompositionView{asset.base.asset,     &asset.overrides,
                                 asset.nested.View(),  asset.crossReferences.View(),
                                 asset.aliases.View(), asset.pathAliases.View()};
}

// override 집합 하나의 해시 입력을 hasher에 더한다(15.3절 — contentRevision v2가 variant
// overrides·중첩 overrides에 쓴다): PrefabOverrideSet 칸 선언 순서, 배열은 수(u32 LE) + 원소, byte
// 배열은 길이(u64 LE) + byte, Guid는 GuidBytes, 정수는 LE, bool·enum은 1 byte, Name은 원문 길이(u64
// LE) + UTF-8(None은 길이 0), Soft 값은 AssetId 16 byte + 경로 길이(u64 LE) + byte, Transform은 10
// double(회전 xyzw·이동 xyz·scale xyz)의 비트(u64 LE — -0.0은 0.0으로). names는 Name 원문을 읽는
// pool이다(집합의 Name이 발급된 pool). 어느 스레드에서나 부른다(names는 스레드 안전).
//
// 오류: Name을 names에서 읽을 수 없음(NamePool::Acquire 오류 그대로 — hasher는 일부를 받은 상태라
// 버린다).
//
// 사용 예:
//   ContentHasher hasher;
//   if (auto hashed = HashPrefabOverrideSet(hasher, names, set); !hashed) { return hashed; }
ROCKS_PREFAB_API Result<void> HashPrefabOverrideSet(ContentHasher& hasher, NamePool& names,
                                                    const PrefabOverrideSet& set) noexcept;

// contentRevision이다: 해시(도메인 길이(u32 LE) + byte, body 길이(u64 LE) + byte, 노드 수(u32 LE),
// 노드마다 NodeGuid 16 byte·kind 1 byte·SubobjectGuid 16 byte, base AssetId 16 byte(없으면 0),
// overrides 해시 입력, nested 수(u32 LE)와 원소마다 (instanceGuid 16·prefab AssetId 16·
// baseRevision 32·transform 비트 80·overrides 해시 입력), crossReferences 수(u32 LE)와 원소마다
// (referrer u32, 단계 수 u32 + 단계마다 field 16·index u32·indexed 1, 대상 경로 수 u32 + Guid들,
// 대상 NodeGuid 16), 별칭이 있으면 표지 1 byte(1)·별칭 수(u32 LE)와 원소마다 (from 경로 수 u32 +
// Guid들, from NodeGuid 16, to 16) — Guid는 GuidBytes, 해시 입력 규칙은 HashPrefabOverrideSet,
// 별칭이 없으면 별칭 칸이 없다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절). 틀 칸 뒤에 접두
// 별칭이 있으면 표지 1 byte(3)·별칭 수(u32 LE)와 원소마다 (from 경로 수 u32 + Guid들, to 16)를
// 더한다(없으면 칸이 없다 — 24-Pf7e3OneLevel 16.33.12절). 같은 입력은 같은
// 값이다. 어느 스레드에서나 부른다. 저장되는 contentRevision은 저장 byte가 아니라 정규화한
// 본문(자기 참조를 PrefabSelfReference로 바꾼 byte)의 해시다 — 정규화는
// ComputePrefabNormalizedRevision(Prefab/PrefabBody.h)이 한다(자기 참조 정규화는 본문만 —
// base·중첩이 자기 자신이면 순환이라 저장되지 않는다).
//
// 사용 예:
//   auto revision = ComputePrefabContentRevision(names, encoded.bytes.View(),
//                                                encoded.nodeInfo.View(),
//                                                MakePrefabCompositionView(asset));
//
// 오류: HashPrefabOverrideSet의 오류.
ROCKS_PREFAB_API Result<ContentHash>
ComputePrefabContentRevision(NamePool& names, Span<const uint8> body,
                             Span<const PrefabNodeInfo> nodeInfo,
                             const PrefabCompositionView& composition) noexcept;

// variant·중첩 없는 prefab의 contentRevision이다(빈 PrefabCompositionView를 넘긴 위 함수와 같은
// 값 — Name이 없어 실패하지 않는다). 어느 스레드에서나 부른다.
//
// 사용 예:
//   value.contentRevision = ComputePrefabContentRevision(encoded.bytes.View(),
//                                                        encoded.nodeInfo.View());
ROCKS_PREFAB_API ContentHash
ComputePrefabContentRevision(Span<const uint8> body, Span<const PrefabNodeInfo> nodeInfo) noexcept;

// resolvedRevision 해시 도메인이다.
inline constexpr char PrefabResolvedRevisionDomain[] = "Rocks.Prefab.Resolved.v1";

// resolvedRevision이 담는 저장 입력이다(PrefabAsset의 bulk 밖 칸 — 적중 길이 본문을 읽지 않는다).
// baseKey·referencedKeys는 기준·참조 prefab의 해석 키다(Docs/Design/Prefab 15.5절 — 걷기가 후위로
// 센다).
struct PrefabResolveKeyInput {
    ContentHash contentRevision{};
    uint32 objectCount = 0;
    Span<const WorldBodyType> bodyTypes;
    Span<const WorldBodySubobject> bodySubobjects;
    // 기준 prefab의 해석 키다(null = 기준 없음).
    const ContentHash* baseKey = nullptr;
    // 참조 prefab의 해석 키다(nested 순 → overrides.added NestedInstance 순 →
    // nested[i].overrides.added NestedInstance(i 순, 그 안 순)).
    Span<const ContentHash> referencedKeys{};
    // override 집합이 더한 Object 노드의 타입이다(AppendPrefabAddedTypes — TypeId 순, 중복 없음).
    Span<const TypeId> addedTypes{};
};

// overrides.added와 nested[i].overrides.added의 Object 노드 타입을 out에 더하고 out을 TypeId 순·
// 중복 없이 맞춘다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 6 — 그 prefab 본문 표에는
// 없지만 펼친 본문 표에 드는 타입이다). 선언 subobject·중첩 인스턴스 추가 노드는 보지 않는다(소유
// 클래스 지문·참조 키가 덮는다). 어느 스레드에서나 부른다.
//
// 사용 예(걷기 머리 — 키 입력):
//   if (auto added = AppendPrefabAddedTypes(asset.overrides, asset.nested.View(), head.addedTypes);
//       !added) { return added; }
//
// 오류: 할당 실패.
ROCKS_PREFAB_API Result<void> AppendPrefabAddedTypes(const PrefabOverrideSet& overrides,
                                                     Span<const PrefabPlacement> nested,
                                                     Array<TypeId>& out) noexcept;

// 해석 키 resolvedRevision이다(11.5절·15.5절): 해시(도메인 길이(u32 LE) + byte, 구성 byte(Editor 0·
// Cooked 1), contentRevision 32 byte, 기준 자리(없으면 0 1 byte, 있으면 1 1 byte + 기준 키 32
// byte), 참조 prefab 수 u32 LE + 참조 키 32 byte씩,
// objectCount u32 LE, 본문 타입 수 u32 LE, bodyTypes 순서대로 타입마다 TypeId 16 byte(GuidBytes)·
// 저장 스키마 버전 u32 LE·저장 클래스 기본값 지문 32 byte·현재 스키마 버전 u32 LE·현재 클래스
// 기본값 지문 32 byte·현재 선언 subobject 기본값 지문 수 u32 LE + 지문들·EditorOnly 타입 표지 1
// byte (Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 6), subobject 행 수 u32 LE, bodySubobjects
// 순서대로 행마다 소유 TypeId 16 byte·SubobjectGuid 16 byte·저장 기본값 지문 32 byte, 추가 노드
// 타입 수 u32 LE, addedTypes 순서대로 타입마다 TypeId 16 byte·현재 스키마 버전 u32 LE·현재 클래스
// 기본값 지문 32 byte·현재 선언 subobject 기본값 지문 수 u32 LE + 지문들·EditorOnly 타입 표지 1
// byte). 해석 결과를 정하는 입력(본문·노드 정보는 contentRevision으로, 표 판정 입력은 저장 표와
// 지금 등록으로)을 모두 담으므로 같은 키는 같은 해석 결과다 — 다시 저장해 표만 바뀌어도 키가
// 바뀐다. 지금 등록 지문은 WorldTypeFingerprints라 코드 기본값이 바뀌면 키가 바뀐다. 본문 byte를
// 읽지 않는다(캐시 조회가 이 키로 하므로 적중하면 본문을 복사하지 않는다). 표 판정
// (CheckWorldBodyTables)은 하지 않는다 — 해석(ResolvePrefabArchetype)이 한다. 단 subobject 행의
// 소유 타입이 bodyTypes에 없으면 등록됐는지 여기서 본다(미등록은 키 전 실패). 어느 스레드에서나
// 부른다(types는 스레드 안전).
//
// 기준·참조 키가 바뀌면 키가 바뀌므로 안쪽 prefab을 다시 저장하면 바깥 키도 바뀐다.
//
// 사용 예(조회 길 — GetPrefabArchetype):
//   auto key = ComputePrefabResolvedRevision(allocator, types, configuration,
//                                            MakePrefabResolveKeyInput(asset));
//   if (!key) { return key.Error(); }   // 키 전 실패 — 캐시가 기억하지 않는다
//
// 오류: bodyTypes 타입·subobject 소유 타입·추가 노드 타입이 등록되지 않음 NotFound(TypeRegistry
// Acquire 오류 그대로), 기본값 레코드 실패(그 진단 오류), 할당 실패.
ROCKS_PREFAB_API Result<ContentHash>
ComputePrefabResolvedRevision(Allocator& allocator, TypeRegistry& types,
                              ClassDefaultsConfiguration configuration,
                              const PrefabResolveKeyInput& input) noexcept;

// 쿠킹 원형 키 cookedRevision 해시 도메인이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 6).
inline constexpr char PrefabCookedRevisionDomain[] = "Rocks.Prefab.Cooked.v1";

// 쿠킹 평탄화 규칙 판이다(EditorOnly 빼기·약한 참조 끊기 같은 쿠커 규칙이 바뀌면 올린다 — 쿠킹
// 원형 키와 쿠커 파생 키에 든다). 2: 부분 그래프 쿠킹 형식(Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E6·E7). 3: 플랫폼별 값을 대상 프로파일의 값으로 쓴다
// (Docs/Design/VirtualTexture 5.4절).
inline constexpr uint32 PrefabCookFlattenVersion = 3;

// 쿠킹 원형 키다(16.37.2절 C5 6): 해시(도메인 길이(u32 LE) + byte, flattenVersion u32 LE, Cooked
// 구성 걷기 키 walked 32 byte). walked는 ComputePrefabCookedRevision이 센 뿌리 키다. 0 해시가 되지
// 않는다(해시 결과 — 0은 편집 패키지 표지라 우연한 충돌은 무시한다).
ROCKS_PREFAB_API ContentHash MakePrefabCookedRevision(const ContentHash& walked,
                                                      uint32 flattenVersion) noexcept;

// asset의 키 입력이다(asset이 살아 있는 동안 쓴다 — 기준·참조 키는 비어 있다: 기준·중첩 없는
// prefab의 키, 아니면 호출자가 채운다).
inline PrefabResolveKeyInput MakePrefabResolveKeyInput(const PrefabAsset& asset) noexcept {
    return PrefabResolveKeyInput{asset.contentRevision, asset.objectCount, asset.bodyTypes.View(),
                                 asset.bodySubobjects.View()};
}

} // namespace rocks
