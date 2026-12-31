#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAsset.h>
#include <World/LevelExpandedReference.h>
#include <World/LevelSaveConfig.h>
#include <WorldBody/WorldBody.h>

// 레벨 본문(graph v2 byte)의 레벨 전용 부분이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md
// 3.1절). 표·해석 단계·codec·지문은 공용 WorldBody 모듈에 있고(Docs/Design/Prefab 11.2절), 여기는
// 레벨 graph 한도, Level 인코딩(Actor 수·다른 Level SoftEntityId 수집), 레벨 한도를 채우는 해석
// 함수(root = 노드 0)를 둔다. 편집기 저장·열기, 쿠커, 게임 로더가 같은 함수를 쓴다.
//
// 사용 예(게임 로더 — 3.3절):
//   WorldBodyTables tables{asset.bodyTypes.View(), asset.bodySubobjects.View()};
//   auto stage = BeginLevelBody(allocator, world.Objects(), types, access, bytes, tables, {});
//   if (!stage) { return stage.Error(); }
//   if (auto valid = ValidateWorldBody(*stage.Value()); !valid) { return valid; }  // worker
//   auto level = CommitLevelBody(*stage.Value(), transaction, {});                 // Game
namespace rocks {

// 레벨 본문 graph 한도다(2.6절 LevelGraphLimits — 패키지 export 상한 4096을 받지 않는다. LP2
// 측정으로 확정한다). MaxLevelBodyBytes는 본문 codec의 푼 크기 상한이기도 하다.
inline constexpr uint32 MaxLevelObjects = 1u << 20;
inline constexpr uint32 MaxLevelTotalFields = 1u << 24;
inline constexpr uint32 MaxLevelTotalElements = 1u << 26;
inline constexpr usize MaxLevelBodyBytes = usize{1} << 30;
inline constexpr usize MaxLevelValueBytes = usize{256} * 1024 * 1024;

// 레벨 본문의 graph 한도다. 외부 참조는 0이다(본문은 에셋 객체를 강한 참조로 가리키지 않는다 —
// 2.3절). 작업량은 graph 기본 식 8 × (필드 + 원소 + byte)다.
ROCKS_LEVELASSETS_API ObjectGraphLimits MakeLevelGraphLimits() noexcept;

// 레벨 한도(MakeLevelGraphLimits)로 DescribeWorldBody를 부른다 — 본문 byte에서 타입 표·노드 수를
// 만든다(쿠커·편집기 저장의 표 채우기). 오류는 DescribeWorldBody와 같다.
//
// 사용 예:
//   WorldBodyDescription description(allocator);
//   auto done = DescribeLevelBody(allocator, registry, types, access, bytes,
//                                 ClassDefaultsConfiguration::Editor, description);
ROCKS_LEVELASSETS_API Result<void>
DescribeLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                  const ObjectAccessContext& access, Span<const uint8> bytes,
                  ClassDefaultsConfiguration configuration, WorldBodyDescription& out) noexcept;

// EncodeLevelBody의 결과다.
struct LevelBodyEncodeResult {
    explicit LevelBodyEncodeResult(Allocator& allocator) noexcept
        : bytes(allocator), description(allocator), softUses(allocator), classUses(allocator),
          crossLevelEntities(allocator), nodes(allocator) {
    }

    // graph v2 본문(2.3절 — NodeTable, 노드 1 = Level).
    Array<uint8> bytes;
    // 본문 byte에서 만든 타입 표·노드 수(DescribeLevelBody와 같다).
    WorldBodyDescription description;
    // 본문 Soft 값과 쓰임 표지((asset, 경로) byte 순 정렬, 같은 값은 하나 — 2.4절).
    Array<WorldBodySoftUse> softUses;
    // 본문 ClassRef 값이 고른 클래스다(WorldBodyEncodeResult::classUses).
    Array<TypeId> classUses;
    // 다른 Level을 가리키는 SoftEntityId 값의 entity다(이 본문 Actor의 entityGuid가 아닌 null 아닌
    // 값 — 정렬, 중복 없음 — 4.4절 entityLevels의 입력).
    Array<Guid> crossLevelEntities;
    // Level actors의 Actor 수다.
    uint32 actorCount = 0;
    // 본문에 쓴 노드의 handle이다(WorldBodyEncodeResult::nodes — local ID − 1 위치, 첫 노드가
    // Level). 인코딩한 Registry의 handle이다.
    Array<ObjectHandle> nodes;
};

// level(World registry 또는 쿠커 임시 Registry의 Level)을 config 구성으로 인코딩한다(3.1절). 노드는
// level 하나에서 graph Include 발견이다(6.2절 — 너비 우선·필드 순·Outer 조상 먼저, Transient 필드는
// 따라가지 않는다). 호출자가 먼저 레벨 저장 검증(6.4절)을 하고, Cooked는 Strip한 임시 Registry의
// Level만 넘긴다(EditorOnly 클래스 객체가 남아 있으면 graph Exclude가 그 객체를 빼고 참조를 null로
// 쓴다). rewrite는 인코딩이 쓰는 Soft 값의 AssetId 바꾸기다(복제 — 원본 레벨 자신을 가리키는 값을
// 사본 id로, 4.2절). 소유 스레드 전용이다. 같은 값이면 같은 byte다.
//
// 펼친 노드 참조 행(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절): references가 있으면(편집
// World 저장 — 저장 검증 ValidateLevelForSave(EditorSave, …, references)가 만든 행) 인코딩 동안
// Level 필드 expandedReferences와 맞바꿔 저장하고 끝나면(실패 포함) 되돌린다 — Level에 남은 행은
// 쓰지 않는다. null이면 Level에 남은 행을 그대로 저장한다(로드 뒤 펼치지 않은 임시 Registry —
// 쿠커·복제 hook). 펼친 노드를 가리키던 weak 자리는 본문에 0으로 쓴다(행이 그 자리를 맡는다). 같은
// Level 판정(SoftEntityId 값이 crossLevelEntities에 들어가지 않는 값)에는 actors와 spawnedActors의
// entityGuid, 저장하는 행의 대상 entity가 든다.
//
// 옮긴 Level(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42절 T5): level이 World에 편입된
// Level이고 World::GetLevelTransform이 항등이 아니면 인코딩 동안 Scene Component의 상대 Transform을
// 레벨 좌표로 바꿔 쓰고 끝나면(실패 포함) 되돌린다(LevelTransformSaveSwap).
//
// 플랫폼별 값(Docs/Design/VirtualTexture 5.4절): 쿠킹은 profileId(대상 프로파일 id)를 준다. 그러면
// PerPlatformFloat 같은 값을 그 프로파일의 값으로 쓴다. 비면(편집 저장·Tryout) 그대로 쓴다. Editor
// 구성에 주면 InvalidArgument다.
//
// packStructArrays: WorldBodyEncodeOptions::packStructArrays다. 저장된 본문을 제자리에서 고칠 때만
// 끈다(문구 재발급 — 원본과 같은 형식으로 써야 바뀐 값이 있는지를 byte로 알 수 있다).
//
// 오류: graph 저장의 오류(외부 참조 — 본문 밖 강한 참조 InvalidArgument, 한도 CapacityExceeded,
// Required InvalidArgument), DescribeLevelBody의 오류, level이 Level이 아님 TypeMismatch, 편입한
// Level에 spawnedActors가 있는데 references가 null InvalidArgument(계약 위반 — 펼친 노드 weak가 행
// 없이 사라진다), 맞바꾸기의 객체 접근 오류(옮긴 Level의 Transform 맞바꾸기 포함), 할당 실패.
ROCKS_LEVELASSETS_API Result<void>
EncodeLevelBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                const ObjectAccessContext& access, ObjectHandle level, LevelSaveConfig config,
                LevelBodyEncodeResult& out, WorldBodyRewrite rewrite = {},
                Array<LevelExpandedReference>* references = nullptr, StringView profileId = {},
                bool packStructArrays = true) noexcept;

// 레벨 한도(MakeLevelGraphLimits)와 로그 이름으로 BeginWorldBody를 부른다(options.limits·label은
// 덮어쓴다). 오류는 BeginWorldBody와 같다.
ROCKS_LEVELASSETS_API Result<UniquePtr<WorldBodyStage>>
BeginLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
               const ObjectAccessContext& access, Span<const uint8> bytes,
               const WorldBodyTables& tables, const WorldBodyLoadOptions& options) noexcept;

// 노드 0(Level)을 root로 CommitWorldBody를 부르고 그 RootRef를 돌려준다. 오류는 CommitWorldBody와
// 같다.
ROCKS_LEVELASSETS_API Result<RootRef<Object>>
CommitLevelBody(WorldBodyStage& stage, ConstructionContext& transaction,
                const WorldBodyPrepare& prepare) noexcept;

} // namespace rocks
