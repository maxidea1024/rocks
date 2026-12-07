#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/ClassDefaults.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabAsset.h>

// 프리팹 revision 해시다(Docs/Design/Prefab 11.4절 contentRevision, 11.5절 resolvedRevision 형식).
namespace rocks {

// contentRevision 해시 도메인이다.
inline constexpr char PrefabContentRevisionDomain[] = "Rocks.Prefab.Content.v1";

// body와 nodeInfo의 contentRevision이다: 해시(도메인 길이(u32 LE) + byte, body 길이(u64 LE) +
// byte, 노드 수(u32 LE), 노드마다 NodeGuid 16 byte·kind 1 byte·SubobjectGuid 16 byte — Guid는
// GuidBytes). 같은 입력은 같은 값이다. 어느 스레드에서나 부른다. 저장되는 contentRevision은 저장
// byte가 아니라 정규화한 본문(자기 참조를 PrefabSelfReference로 바꾼 byte)의 해시다 — 정규화는
// ComputePrefabNormalizedRevision(Prefab/PrefabBody.h)이 하고 이 함수를 부른다.
//
// 사용 예:
//   value.contentRevision = ComputePrefabContentRevision(encoded.bytes.View(),
//                                                        encoded.nodeInfo.View());
ROCKS_PREFAB_API ContentHash
ComputePrefabContentRevision(Span<const uint8> body, Span<const PrefabNodeInfo> nodeInfo) noexcept;

// resolvedRevision 해시 도메인이다.
inline constexpr char PrefabResolvedRevisionDomain[] = "Rocks.Prefab.Resolved.v1";

// resolvedRevision이 담는 저장 입력이다(PrefabAsset의 bulk 밖 칸 — 적중 길이 본문을 읽지 않는다).
struct PrefabResolveKeyInput {
    ContentHash contentRevision{};
    uint32 objectCount = 0;
    Span<const WorldBodyType> bodyTypes;
    Span<const WorldBodySubobject> bodySubobjects;
};

// 해석 키 resolvedRevision이다(11.5절): 해시(도메인 길이(u32 LE) + byte, 구성 byte(Editor 0·
// Cooked 1), contentRevision 32 byte, 기준 자리 1 byte(PF2는 0), 중첩 수 u32 LE(PF2는 0),
// objectCount u32 LE, 본문 타입 수 u32 LE, bodyTypes 순서대로 타입마다 TypeId 16 byte(GuidBytes)·
// 저장 스키마 버전 u32 LE·저장 클래스 기본값 지문 32 byte·현재 스키마 버전 u32 LE·현재 클래스
// 기본값 지문 32 byte·현재 선언 subobject 기본값 지문 수 u32 LE + 지문들, subobject 행 수 u32 LE,
// bodySubobjects 순서대로 행마다 소유 TypeId 16 byte·SubobjectGuid 16 byte·저장 기본값 지문 32
// byte). 해석 결과를 정하는 입력(본문·노드 정보는 contentRevision으로, 표 판정 입력은 저장 표와
// 지금 등록으로)을 모두 담으므로 같은 키는 같은 해석 결과다 — 다시 저장해 표만 바뀌어도 키가
// 바뀐다. 지금 등록 지문은 WorldTypeFingerprints라 코드 기본값이 바뀌면 키가 바뀐다. 본문 byte를
// 읽지 않는다(캐시 조회가 이 키로 하므로 적중하면 본문을 복사하지 않는다). 표 판정
// (CheckWorldBodyTables)은 하지 않는다 — 해석(ResolvePrefabArchetype)이 한다. 단 subobject 행의
// 소유 타입이 bodyTypes에 없으면 등록됐는지 여기서 본다(미등록은 키 전 실패). 어느 스레드에서나
// 부른다(types는 스레드 안전).
//
// 사용 예(조회 길 — GetPrefabArchetype):
//   auto key = ComputePrefabResolvedRevision(allocator, types, configuration,
//                                            MakePrefabResolveKeyInput(asset));
//   if (!key) { return key.Error(); }   // 키 전 실패 — 캐시가 기억하지 않는다
//
// 오류: bodyTypes 타입·subobject 소유 타입이 등록되지 않음 NotFound(TypeRegistry Acquire 오류
// 그대로), 기본값 레코드 실패(그 진단 오류), 할당 실패.
ROCKS_PREFAB_API Result<ContentHash>
ComputePrefabResolvedRevision(Allocator& allocator, TypeRegistry& types,
                              ClassDefaultsConfiguration configuration,
                              const PrefabResolveKeyInput& input) noexcept;

// asset의 키 입력이다(asset이 살아 있는 동안 쓴다).
inline PrefabResolveKeyInput MakePrefabResolveKeyInput(const PrefabAsset& asset) noexcept {
    return PrefabResolveKeyInput{asset.contentRevision, asset.objectCount, asset.bodyTypes.View(),
                                 asset.bodySubobjects.View()};
}

} // namespace rocks
