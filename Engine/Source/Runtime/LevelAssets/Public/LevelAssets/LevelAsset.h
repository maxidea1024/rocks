#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/String.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>
#include <StaticLighting/LevelLightingData.h>
#include <WorldBody/WorldBodyTypes.h>

// 레벨 패키지의 대표 에셋이다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.1·2.2절, UE UWorld
// 맵 에셋 대응). Level·Actor·Component는 패키지 export가 아니라 body(graph v2 byte — bulk entry)의
// 값이고, 로드는 World registry로 바로 한다(LP-D1). 모든 필드는 ReadOnly다(저장 단계만 쓴다).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

class LevelAsset;

// 다른 Level을 가리키는 SoftEntityId 값 하나의 대상 레벨이다(4.4절 — entity 정렬, 정체성 아님).
ROCKS_STRUCT()
struct LevelEntityLevel {
    ROCKS_GENERATED_BODY()

    explicit LevelEntityLevel(Allocator& allocator) noexcept : level(allocator) {
    }

    // 본문 SoftEntityId 값의 entity(다른 Level 값 — Entity ID)다.
    ROCKS_PROPERTY() Guid entity;
    // 그 대상이 속한 레벨이다(Soft 의존 — 쿠킹은 cookSoftReferences 규칙으로 따라간다).
    ROCKS_PROPERTY() SoftObjectRef<LevelAsset> level;
};

// 본문 노드가 낸 색인 태그 하나다(Docs/Design/Terrain 3.10.4절 TN4d — (key, value, asset id)
// 순·중복 없음). 값은 글(value)이거나 에셋(asset)이다. 파생 에셋
// 태그(Docs/Design/AssetSystem 23.2절)만 둘을 함께 쓴다: asset은 원본, value는 레시피의 값이다.
ROCKS_STRUCT()
struct LevelNodeTag {
    ROCKS_GENERATED_BODY()

    explicit LevelNodeTag(Allocator& allocator) noexcept
        : key(allocator), value(allocator), asset(allocator) {
    }

    ROCKS_PROPERTY() String key;
    // 글 값이다(asset이 있으면 파생 에셋 태그가 아닌 한 비어 있다).
    ROCKS_PROPERTY() String value;
    // 에셋 값이다(null이면 value를 쓴다). 참조로 두어 묶음 복제가 사본 id로 바꾼다.
    ROCKS_PROPERTY() SoftObjectRef<> asset;
};

// Actor 아래 객체(Actor 자신 포함) 하나의 리플렉션 밖 데이터 행이다(Docs/Design/LevelPackage/
// 07-ComponentData.ko.md 7.2절 — (entity, subPath) byte 순·중복 없음). 에디터 패키지 행은 native
// 편집 데이터(NativeEditDataPurpose::LevelSave — 7.3절), 쿠킹 패키지 행은 쿠킹 데이터(7.4절)다.
ROCKS_STRUCT()
struct LevelComponentData {
    ROCKS_GENERATED_BODY()

    explicit LevelComponentData(Allocator& allocator) noexcept : subPath(allocator) {
    }

    // 소유 Actor의 entityGuid(이 레벨 본문 값)다.
    ROCKS_PROPERTY() Guid entity;
    // Actor 아래 객체 경로다('.'로 이은 이름 — 빈 값이면 Actor 자신, World MakeEntityRef).
    ROCKS_PROPERTY() String subPath;
    // 저장 때 그 노드의 TypeId다(열기·쿠킹이 대조한다).
    ROCKS_PROPERTY() Guid type;
    // 행 byte다(0 byte면 빈 ref).
    ROCKS_PROPERTY() BulkDataRef data;
    // data byte의 codec과 푼 byte 수다(None이면 0 — DecodeWorldBodyBytes).
    ROCKS_PROPERTY() WorldBodyCodec codec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 rawBytes = 0;
    // 푼 byte의 BLAKE3다(저장 재사용·쿠킹 키 입력 — 열기·로드는 다시 대조하지 않는다).
    ROCKS_PROPERTY() ContentHash hash;
};

// 레벨 패키지의 대표 에셋이다. 사용 예(로더 — 3.3절):
//   auto asset = manager.RequestAsset(...);           // assetReferences(Hard)가 먼저 상주한다
//   auto stage = BeginLevelBody(..., bytes, WorldBodyTables{asset->bodyTypes.View(), ...}, ...);
ROCKS_CLASS()
class ROCKS_LEVELASSETS_API LevelAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelAsset(Allocator& allocator) noexcept
        : bodyTypes(allocator), bodySubobjects(allocator), assetReferences(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorAssetReferences(allocator), placementTypes(allocator), nodeTags(allocator),
#endif
          softReferences(allocator), entityLevels(allocator), componentData(allocator),
          lightingData(allocator) {
    }

    // 레벨 본문 — graph v2 byte(2.3절). 에디터 패키지는 패키지 안 bulk(Zstd), 쿠킹 패키지는
    // sidecar(서버 프로필은 패키지 안 — 3.4절).
    ROCKS_PROPERTY(ReadOnly) BulkDataRef body;
    // body byte의 codec과 푼 byte 수다(None이면 0 — 2.6절, DecodeWorldBodyBytes).
    ROCKS_PROPERTY(ReadOnly) WorldBodyCodec bodyCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY(ReadOnly) uint64 bodyRawBytes = 0;
    // 본문 노드 타입 지문 표(2.5절 — TypeId 정렬).
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodyType> bodyTypes;
    // 본문 선언 subobject 노드의 subobject 기본값 지문 표(2.5절 — (owner, subobject) 정렬).
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodySubobject> bodySubobjects;
    // 본문 Soft 값 가운데 함께 읽을 대상과 본문 Sparks 클래스의 스크립트 에셋(2.4절) — 패키지
    // import라 Hard 의존이다.
    ROCKS_PROPERTY(ReadOnly) ObjectRefArray<Object> assetReferences;
#if ROCKS_WITH_EDITOR_DATA
    // EditorOnly 쓰임만 있는 대상(2.4절) — EditorOnly 의존(쿠킹 폐포에 들어가지 않는다).
    ROCKS_PROPERTY(ReadOnly, EditorOnly) ObjectRefArray<Object> editorAssetReferences;
    // 배치 기록 원소가 펼칠 때 더하는 노드 타입이다(TypeId 순·중복 없음 — 저장이 배치 원소 타입
    // hook으로 채운다, Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B5). 색인 태그
    // Level.BodyType이 bodyTypes에 없는 것을 함께 내 레벨 쿠킹 키가 그 타입 기본값을 본다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) Array<Guid> placementTypes;
    // 본문 노드가 낸 색인 태그다(저장이 노드 타입의 태그 hook으로 채운다 — LevelNodeTags.h). 레벨
    // 태그 hook이 그대로 낸다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) Array<LevelNodeTag> nodeTags;
#endif
    // 함께 읽지 않는 대상(다른 레벨, LazyLoad 필드 값 — 2.4절) — Soft 의존이다.
    ROCKS_PROPERTY(ReadOnly) Array<SoftObjectRef<>> softReferences;
    // 다른 Level을 가리키는 SoftEntityId 값의 대상 레벨 표(4.4절 — entity 정렬).
    ROCKS_PROPERTY(ReadOnly) Array<LevelEntityLevel> entityLevels;
    // 본문 노드 수다(NodeTable과 다르면 CorruptPackage).
    ROCKS_PROPERTY(ReadOnly) uint32 objectCount = 0;
    // Level actors의 Actor 수다(본문과 다르면 CorruptPackage).
    ROCKS_PROPERTY(ReadOnly) uint32 actorCount = 0;
    // 레벨 navigation 데이터(Navigation 형식 byte — LevelAssets는 해석하지 않는다,
    // Navigation 5.6절). 배치·codec은 body와 같은 규칙이다. 비면 저장한 데이터가 없다.
    ROCKS_PROPERTY(ReadOnly) BulkDataRef navigationData;
    // navigationData byte의 codec과 푼 byte 수다(None이면 0 — DecodeWorldBodyBytes).
    ROCKS_PROPERTY(ReadOnly) WorldBodyCodec navigationCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY(ReadOnly) uint64 navigationRawBytes = 0;
    // Actor·Component마다의 리플렉션 밖 데이터 표다(07-ComponentData.ko.md 7.2절 — (entity,
    // subPath) 순). 배치·codec은 body와 같은 규칙이다.
    ROCKS_PROPERTY(ReadOnly) Array<LevelComponentData> componentData;
    // 레벨 조명 자료다(Docs/Design/Ignis 14.6.7절 IGD25 — UE ULevel::MapBuildData). Soft라 자료가
    // 없거나 손상돼도 레벨 적재는 실패하지 않는다(미구움으로 그린다). 쿠킹은 레벨 쿠킹 처리기가 이
    // 간선을 Follow로 판정해 cookSoftReferences와 무관하게 레벨과 함께 한다(태그
    // LightBake.LevelData — 14.6.9절 IG1c2).
    // 굽기 게시(IG7)만 바꾼다 — 편집 저장은 그대로 두고 복제는 비운다.
    ROCKS_PROPERTY(ReadOnly) SoftObjectRef<LevelLightingData> lightingData;
};

} // namespace rocks
