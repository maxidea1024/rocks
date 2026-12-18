#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Object/InstancedStruct.h>
#include <WorldBody/WorldBody.h>

// 레벨·Prefab 본문(WorldBody)에 저장된 에셋 문구를 모은다(Docs/Design/Localization 7.3절 "LZ5c3d2b
// 구현 규칙"). 본문 byte를 임시 Registry에 풀고 Outer 없는 노드마다 GatherAssetTexts(LZ5c3c)를
// 불러, 자리 글자 앞에 노드 글자(`Level`, Actor entity Guid, Prefab NodeGuid)를 붙인다. 편집
// World를 펼치지 않는다(text-sync가 맞출 것은 파일에 저장된 문구다).
//
// 사용 예(레벨 — 공급이 LevelAsset의 body bulk를 읽고 codec을 푼 뒤):
//   WorldBodyTextInput input;
//   input.kind = WorldBodyTextKind::Level;
//   input.types = &types;
//   input.names = names;                                   // 이름 풀(없으면 null)
//   input.bytes = decoded.View();
//   input.tables = WorldBodyTables{level.bodyTypes.View(), level.bodySubobjects.View()};
//   input.binder = FindLevelScriptRegistryBinder(hooks);   // Sparks 클래스 Actor
//   input.asset = "/Game/Maps/Town 0d6f…";
//   input.file = "C:/Project/Content/Maps/Town.rasset";
//   AssetTextGatherResult gathered;                       // 패키지 그래프 결과 뒤에 붙는다
//   if (auto done = GatherWorldBodyTexts(input, gathered); !done) { /* 그 에셋의 실패 */ }
namespace rocks {

class LevelScriptRegistryBinder;
class NamePool;
class TypeRegistry;

// 본문의 종류다(본문 한도·노드 글자·Sparks binder가 다르다).
enum class WorldBodyTextKind : uint8 {
    // LevelAsset::body — 노드 0은 Level, 그 밖의 Outer 없는 노드는 Actor다.
    Level,
    // PrefabAsset::body — Outer 없는 노드마다 nodeInfo의 NodeGuid로 가린다.
    Prefab,
};

// 본문 모으기의 입력이다. 모든 포인터·글자·view는 빌린다(호출 동안 살아 있어야 한다).
struct WorldBodyTextInput {
    WorldBodyTextKind kind = WorldBodyTextKind::Level;
    // 본문 형을 등록한 타입 등록부다(null이면 InvalidArgument).
    TypeRegistry* types = nullptr;
    // 임시 Registry의 이름 풀이다(RegistryOptions::names — null이면 풀 없는 Registry라 Name 값을
    // 가진 본문은 풀기 오류다).
    NamePool* names = nullptr;
    // 풀어 놓은 본문 byte다(레벨 본문 codec 풀기·bulk 읽기는 부르는 쪽이 한다).
    Span<const uint8> bytes{};
    // 본문 지문 표다(에셋의 bodyTypes·bodySubobjects).
    WorldBodyTables tables{};
    // Prefab만: PrefabAsset::nodeInfo의 NodeGuid를 본문 노드 순으로 둔다(수가 본문 노드 수와 다르면
    // CorruptData). 레벨이면 비어 있어야 한다(아니면 InvalidArgument).
    Span<const Guid> prefabNodes{};
    // 레벨만: Sparks 클래스 객체를 만들 수 있게 임시 Registry를 묶는 binder다(null이면 Sparks
    // 클래스 객체는 모르는 형 — 그 본문은 실패다). Prefab이면 null이어야 한다(아니면
    // InvalidArgument).
    const LevelScriptRegistryBinder* binder = nullptr;
    // 레벨만: 주면 모으기 뒤 Level(노드 0)의 배치 기록(`Level::Placements()` — PrefabPlacement
    // 등)을 이 배열을 비운 뒤 같은 차례로 깊은 복사한다(배열의 allocator로 — 임시 Registry가 닫힌
    // 뒤에도 산다). 공급이 배치의 override 집합을 모을 때 본문을 다시 풀지 않으려고 쓴다. null이면
    // 손대지 않는다. Prefab이면 null이어야 한다(아니면 InvalidArgument).
    Array<InstancedStruct<>>* levelPlacements = nullptr;
    // 모은 문구의 asset·file이다(AssetTextGatherInput과 같음 — 비면 InvalidArgument).
    StringView asset;
    StringView file;
    // Soft 키 Map 자리의 키 글자를 짓는 resolver다(AssetTextGatherInput과 같음).
    reflection_text::TextReferenceResolver* resolver = nullptr;
};

// input.bytes를 임시 Registry에 풀어(레벨은 binder로 묶은 뒤) Outer 없는 노드마다 그 노드와 그 안
// 객체의 Text 값을 모아 out 뒤에 붙인다(out의 앞 내용은 그대로 둔다 — 공급이 패키지 그래프 결과
// 뒤에 붙인다). 노드 차례는 본문 노드 순이다. 자리 글자는 `<노드 글자>/<GatherAssetTexts 자리
// 글자>`이고 노드 글자는 레벨 노드 0이 `Level`, Actor가 entity Guid 표준형, Prefab 노드가 그
// NodeGuid 표준형이다. 모르는 형을 건너뛰지 않고, 형이 바뀐 필드·지금보다 새 스키마도 실패로
// 드러낸다(편집 열기와 달리 — 그 자리의 문구를 조용히 빠뜨리지 않는다, 다시 저장하면 풀린다). 본문
// 없는 Prefab(bytes·prefabNodes·tables가 모두 빔 — variant·중첩만 담은 prefab)은 아무것도 붙이지
// 않고 성공이다. 끝나면 임시 Registry를 닫고 binder 묶음을 푼다(닫기가 실패하면 풀지 않고 Error
// 로그).
//
// 스레드: 부르는 스레드가 임시 Registry의 소유 스레드다(접근 scope를 스스로 연다). 다른 Registry의
// 접근 scope 안에서 불러도 된다.
//
// 오류: types null·asset·file 빔·종류와 맞지 않는 prefabNodes·binder·levelPlacements
// InvalidArgument, 배치 복제(TryClone — lease 복제 ShuttingDown·Overflow, 복사할 수 없는 struct
// Unsupported, 할당 실패)의 오류, Prefab 노드 수 다름·본문 byte 없이 다른 칸만 있음 CorruptData,
// 레벨 본문의 노드 0이 Level이 아니거나 그 밖의 Outer 없는 노드가 Actor가 아님 InvalidArgument,
// 노드 표 읽기(ReadGraphNodeTable — 손상 CorruptData·형식 판 Unsupported·한도 CapacityExceeded
// 등)·binder·본문 풀기(표의 미등록 형 NotFound, BeginWorldBody·ValidateWorldBody·
// CommitWorldBody)·모으기·Registry 닫기의 오류는 그 오류. 실패하면 out의 뒤쪽 내용은 정하지
// 않는다(부르는 쪽은 그 에셋을 실패로 보고 결과를 버린다).
//
// 수명: 결과 문자열은 문구 allocator(TextAllocator)가 가진다. 임시 Registry와 객체(모듈 allocator
// 위)는 돌아오기 전에 모두 사라진다. levelPlacements의 원소는 input.types의 TypeLease를 쥐므로
// 부르는 쪽이 types를 닫기 전에 비운다. 실패하면 levelPlacements의 내용은 정하지 않는다.
ROCKS_ASSETTEXTSOURCE_API Result<void> GatherWorldBodyTexts(const WorldBodyTextInput& input,
                                                            AssetTextGatherResult& out) noexcept;

} // namespace rocks
