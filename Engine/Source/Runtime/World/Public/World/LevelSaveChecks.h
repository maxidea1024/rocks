#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <World/LevelExpandedReference.h>

namespace rocks {

class TypeRegistry;

// 레벨 저장 검증을 부르는 지점이다(Docs/Design/LevelPackage/06-World.ko.md 6.4절 LP-W7). 지점마다
// 켜는 규칙이 다르다(6.4절 표).
enum class LevelCheckPoint : uint8 {
    // 편집기 저장(LevelAssets SaveLevel — 쿠킹이 막힐 것을 저장 때 먼저 알린다).
    EditorSave,
    // 쿠킹(쿠커·Strip 전 — 임시 Registry의 사본).
    Cook,
    // 쿠킹 본문 로드(LD5만 — 출시 빌드도 끄지 않는다).
    CookedLoad,
    // 스트리밍 셀 본문이다(쿠킹과 로드 — Docs/Design/WorldStreaming 3.6절). WorldSettings와 레벨
    // 스크립트는 주 본문에만 있다.
    CookedCell
};

// 저장 검증 위반 종류다. World는 AssetRuntime에 의존하지 않으므로 World enum이고, LevelAssets가
// AssetDiagnosticCode의 같은 이름 값으로 옮겨 낸다.
enum class LevelDiagnosticCode : uint16 {
    // LD6 — 다른 Level·World 밖 객체를 Object 참조(강한·weak)로 가리킨다. 펼친 프리팹 소속
    // 객체(ExpandedPrefab)의 강한 참조도 이 위반이다. ChildActorComponent가 만든 자식 Actor와 그
    // 아래 객체는 저장하지 않고 다시 만들 때마다 ID가 바뀌므로 weak 참조도 이 위반이다. 레벨
    // 스크립트 소속 객체(레벨 스크립트와 그 Outer 아래)의 SoftEntityId가 이 Level actors의 entity가
    // 아닌 값을 가리키는 것도 이 위반이다 (편집기 저장·쿠킹 — Docs/Design/LevelScript 11.8절.
    // object는 그 노드, fieldPath는 값의 경로 — 텍스트로 쓸 수 없으면 맨 위 필드 뒤 "[...]". 같은
    // 노드·같은 경로는 하나).
    CrossLevelReference,
    // LD5 — levelScript 필드가 가리키지 않는 레벨 스크립트다(그 Actor마다 하나 — object는 그 Actor,
    // fieldPath는 "actors[i]". 필드가 null인데 하나여도 이 진단이다 —
    // Docs/Design/LevelScript 11.8절).
    DuplicateLevelScript,
    // LD5 — levelScript가 이 Level의 Actor가 아니다(object는 Level, target은 필드 값, fieldPath는
    // "levelScript").
    LevelScriptNotInLevel,
    // 비EditorOnly SceneComponent의 attachParent가 EditorOnly 클래스(또는 그 아래) 객체다(쿠킹에서
    // 부모가 사라진다).
    EditorOnlyAttachment,
    // 비EditorOnly Actor의 rootComponent가 EditorOnly 클래스(또는 그 아래) 객체다(쿠킹에서 위치
    // 기준이 사라진다).
    EditorOnlyRoot,
    // 소유 배열(Level actors·Actor components) 밖의 강한 참조가 EditorOnly 클래스(또는 그 아래)
    // 객체를 가리킨다. EditorOnly 필드(쿠킹에서 쓰지 않는다)의 참조는 위반이 아니다.
    EditorOnlyStrongReference,
    // 펼친 프리팹 소속 객체(ExpandedPrefab)를 행으로 담을 수 없는 자리(Map·Set 항목 안 — 경로로
    // 다시 가리킬 수 없다, SceneComponent attachParent — 부착 구조는 편입이 만든다)의 weak 참조로
    // 가리킨다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절 — 담을 수 있는 자리는 펼친 노드 참조
    // 행으로 저장한다).
    ExpandedPrefabReference,
    // Level의 actors에 WorldSettings 형(파생 포함) Actor가 없다(Docs/Design/WorldSettings 4.2절 —
    // object는 Level, fieldPath는 "actors").
    MissingWorldSettings,
    // 둘째 이후 WorldSettings다(그 Actor마다 하나 — object는 그 Actor, fieldPath는 "actors[i]").
    // 셀 본문은 주 본문에 이미 있으므로 하나라도 이 진단이다.
    DuplicateWorldSettings,
    // 첫 WorldSettings가 actors 0번이 아니다(object는 그 Actor, fieldPath는 "actors[i]").
    WorldSettingsNotFirst,
    // LD18 — 레벨 스크립트의 Component가 PrimitiveComponent다(그 Component마다 하나 — object는 레벨
    // 스크립트, target은 그 Component, fieldPath는 "components[i]").
    LevelScriptCollider,
    // 켠 스트리밍 설정(WorldSettings::streaming)의 값이 규칙에 어긋난다(위반마다 하나 — object는 그
    // WorldSettings, fieldPath는 "streaming.additionalGrids[1].name" 꼴. 편집기 저장·쿠킹 —
    // Docs/Design/WorldStreaming 2.1절 규칙 2).
    InvalidStreamingSettings,
};

// 위반 하나다.
struct LevelDiagnostic {
    explicit LevelDiagnostic(Allocator& allocator) noexcept : fieldPath(allocator) {
    }

    LevelDiagnosticCode code = LevelDiagnosticCode::CrossLevelReference;
    // 위반한 객체(필드 주인)다.
    ObjectHandle object;
    // 참조 대상이다(없으면 null).
    ObjectHandle target;
    // 필드 경로다(FormatPropertyPath 꼴 — "components[2]". 텍스트로 쓸 수 없는 Map·Set 항목
    // 경로는 맨 위 필드 이름 뒤에 "[...]"를 붙인다 — 인코더는 항목을 key가 아닌 Index로 적는다).
    String fieldPath;
};

// level을 point 구성으로 검사해 모든 위반을 out 끝에 담는다(Docs/Design/LevelPackage/
// 06-World.ko.md 6.4절). 위반이 있으면 InvalidArgument다(out에 이유). 편입한 Level(World
// registry)과 편입하지 않은 Level(쿠커 임시 Registry) 모두에 쓴다. 소유 스레드에서 부르고
// Registry를 바꾸지 않는다.
//
// 참조는 graph 인코더의 외부 참조 hook으로 본다: 소속 객체(Level·actors·그 아래 — 저장 불가 클래스
// 부분 트리 제외)를 노드로 SaveObjectGraphSet(Admit)을 돌려 집합 밖 참조를 모으고(byte는 버린다)
// 소속 판정(LevelMembershipMap)으로 가른다. 그래서 저장 인코더와 같은 필드 규칙(Transient·구성별
// EditorOnly 필드 제외)으로 훑는다.
// - EditorSave: 편집 구성으로 LD6을, 쿠킹 구성(EditorOnly 부분 트리·EditorOnly 필드 제외)으로
//   EditorOnly 규칙을 본다(두 번 훑는다). 편집 구성 훑기가 펼친 노드 참조 행도 만든다(아래).
// - Cook: 쿠킹 구성 한 번으로 LD6과 EditorOnly 규칙을 본다.
// - CookedLoad: 아래 세 지점 공통 규칙만 본다.
// - CookedCell: WorldSettings도 레벨 스크립트도 없는지만 본다(있으면 Actor마다
//   DuplicateWorldSettings·DuplicateLevelScript — 주 본문에 이미 있다).
// CookedCell이 아닌 세 지점 모두 WorldSettings 규칙(정확히 하나·actors 0번 —
// Docs/Design/WorldSettings 4.2절,
// MissingWorldSettings·DuplicateWorldSettings·WorldSettingsNotFirst)과 레벨 스크립트 LD5
// (DuplicateLevelScript·LevelScriptNotInLevel)·LD18(LevelScriptCollider)을 본다. 레벨 스크립트와 그
// Component의 SoftEntityId 값이 이 Level Actor의 entity가 아니면 편집기 저장·쿠킹의
// CrossLevelReference다(Docs/Design/LevelScript 11.8절 LS2-D1 — 지운 같은 Level Actor 값도).
// 편집기 저장·쿠킹은 켠 스트리밍 설정의 값도 본다(InvalidStreamingSettings).
//
// 펼친 노드 참조 행(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절): EditorSave이고 references가
// 있으면 references를 비우고 편집 구성 훑기가 모은 집합 밖 weak 가운데 대상이 ExpandedPrefab 소속인
// 것마다 행을 훑기 순서로 더한다(references의 allocator). 행으로 담을 수 있는 자리 — PathRead(필드
// 주인, 경로)가 같은 대상을 읽는 자리(ReadOnly 포함) — 만 행이 되고 위반이 아니다. 담을 수 없는
// 자리(Map·Set 항목 안, SceneComponent attachParent — 부착 구조는 편입이 attachParent로 만들어
// 편입 뒤 값만 되살리면 어긋난다)는 ExpandedPrefabReference 위반이다. 행의 대상은 대상에서 Outer를
// 올라간 펼친 Actor의 지역 entityGuid와 지나온 이름 사슬(World::MakeEntityRef(대상, 같은 Level)과
// 같은 값)이고, editorOnly는 경로의 유효 플래그에 EditorOnly가 있거나 대상에서 Actor까지(둘 다
// 포함) EditorOnly 클래스가 있을 때다. 위반이 있으면 references 내용은 정해지지 않는다.
// Cook·CookedLoad는 references를 건드리지 않는다.
//
// 오류: 위반 InvalidArgument, level이 Level이 아니면 TypeMismatch, 객체 접근 오류(StaleHandle·
// Destroyed·WrongThread)는 그 오류, 인코더 한도(CapacityExceeded)·행 수가
// MaxLevelExpandedReferences 초과(CapacityExceeded)·할당 실패(OutOfMemory)는 그 오류.
//
// 사용 예(편집기 저장 1단계):
//   Array<LevelDiagnostic> found(allocator);
//   Array<LevelExpandedReference> rows(allocator);
//   auto checked = ValidateLevelForSave(world.Objects(), types, world.Access(), level,
//                                       LevelCheckPoint::EditorSave, found, &rows);
//   if (!checked) { /* found를 AssetDiagnosticCode로 옮겨 sink에 낸다 */ }
//   // rows를 EncodeLevelBody에 넘긴다
ROCKS_WORLD_API Result<void>
ValidateLevelForSave(ObjectRegistry& registry, TypeRegistry& types,
                     const ObjectAccessContext& access, ObjectHandle level, LevelCheckPoint point,
                     Array<LevelDiagnostic>& out,
                     Array<LevelExpandedReference>* references = nullptr) noexcept;

// Level 없이 roots(Outer 없는 객체 — prefab 본문 root)와 그 Inner 집합을 쿠킹 구성 EditorOnly
// 규칙으로 검사해 모든 위반을 out 끝에 담는다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 —
// ValidateLevelForSave(Cook)의 EditorOnly 부분과 같은 본체·같은 진단). 규칙: EditorOnlyRoot,
// EditorOnlyAttachment, EditorOnlyStrongReference(소유 배열 Actor components 밖 강한 참조).
// EditorOnly 클래스 선언 subobject는 MetaCompiler가 거부한다(RMC3002 — 소유 객체의 Cooked 클래스
// 레코드가 요구하는 subobject를 쿠킹이 뺄 수 없으므로 실행 중 판정이 없다). 집합 밖 대상(EditorOnly
// 부분 트리가 아닌 것)은 보지 않는다 — 호출자의 인코딩이 판정한다. 저장 불가 클래스와 그 아래는
// 집합에서 뺀다(Level 검증과 같다). 위반이 있으면 InvalidArgument다. 소유 스레드에서 부르고
// Registry를 바꾸지 않는다.
//
// 사용 예(prefab 쿠킹 — 임시 Registry에 Stage한 본문):
//   Array<LevelDiagnostic> found(allocator);
//   auto checked = ValidateEditorOnlyObjects(scratch, types, access, roots.View(), found);
//   if (!checked && !found.IsEmpty()) { /* 위반마다 진단 */ }
//
// 오류: 위반 InvalidArgument, 빈 root·Outer 있는 root InvalidArgument(out은 그대로), 객체 접근
// 오류(StaleHandle·Destroyed·WrongThread)는 그 오류, 인코더 한도 CapacityExceeded, 할당 실패.
ROCKS_WORLD_API Result<void> ValidateEditorOnlyObjects(ObjectRegistry& registry,
                                                       TypeRegistry& types,
                                                       const ObjectAccessContext& access,
                                                       Span<const ObjectHandle> roots,
                                                       Array<LevelDiagnostic>& out) noexcept;

// 진단 종류의 영어 이름이다(로그·시험).
ROCKS_WORLD_API StringView LevelDiagnosticCodeName(LevelDiagnosticCode code) noexcept;

} // namespace rocks
