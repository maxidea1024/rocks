#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <LevelAssets/LevelComponentData.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssets/LevelNodeTag.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssets/StreamingCellTable.h>
#include <LevelAssets/WorldLayerType.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>
#include <StaticLighting/LevelLightingData.h>
#include <World/Streaming/StreamingGrid.h>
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
          streamingDescriptors(allocator), embeddedLevels(allocator), standaloneLevels(allocator),
#endif
          softReferences(allocator), entityLevels(allocator), componentData(allocator),
          lightingData(allocator), streamingCells(allocator), streamingLayerTypes(allocator),
          hlodStreamingGrids(allocator), lightingTextures(allocator), lightingBulk(allocator),
          hlodData(allocator) {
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
    // import라 Hard 의존이다. 상한은 object import 상한(PackageMaxObjectImports)과 같다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 131072) ObjectRefArray<Object> assetReferences;
#if ROCKS_WITH_EDITOR_DATA
    // EditorOnly 쓰임만 있는 대상(2.4절) — EditorOnly 의존(쿠킹 폐포에 들어가지 않는다).
    ROCKS_PROPERTY(ReadOnly, EditorOnly) ObjectRefArray<Object> editorAssetReferences;
    // 본문 노드 밖에서 생기는 타입이다: 배치 기록 원소가 펼칠 때 더하는 노드 타입(저장이 배치 원소
    // 타입 hook으로 채운다, Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B5)과 본문·배치의
    // ClassRef 값이 고른 클래스(Docs/Design/SparksRelease.ko.md 4.1.1절). TypeId 순·중복 없음이다.
    // 색인 태그 Level.BodyType이 bodyTypes에 없는 것을 함께 내 레벨 쿠킹 키가 그 타입 기본값을
    // 본다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) Array<Guid> placementTypes;
    // 본문 노드가 낸 색인 태그다(저장이 노드 타입의 태그 hook으로 채운다 — LevelNodeTags.h). 레벨
    // 태그 hook이 그대로 낸다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) Array<LevelNodeTag> nodeTags;
    // 저장 Actor·배치마다의 스트리밍 기술자다(Docs/Design/WorldStreaming 2.5절 —
    // StreamingDescriptorLess 순·중복 없음). 스트리밍을 켜지 않은 레벨도 적는다(다른 스트리밍
    // 레벨의 셀에 구워질 수 있다 — 3.8절). 쿠킹 패키지에는 없다. 상한은 Level::actors와 같다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly, MaxElements = 1048576)
    Array<StreamingActorDescriptor> streamingDescriptors;
    // runtimeBehavior가 Embedded인 레벨 인스턴스마다 한 행이다(entity 순·중복 없음 —
    // Docs/Design/WorldStreaming 3.8절 7). 저장이 채운다. 쿠킹은 행의 Transform에 안쪽 레벨을 굽고,
    // 행의 레벨은 색인 태그 Level.EmbeddedLevel이 되어 레벨 쿠킹의 대상과 키를 정한다. 배치가 펼친
    // 레벨 인스턴스는 굽지 않으므로 들지 않는다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly, MaxElements = 1048576)
    Array<LevelInstanceRow> embeddedLevels;
    // 실행 때 자기 레벨을 따로 읽는 레벨 인스턴스마다 한 행이다(Docs/Design/WorldStreaming 3.10절).
    // runtimeBehavior가 Standalone인 Actor와, 배치가 펼친 레벨 인스턴스(entity = 배치의
    // 인스턴스 Guid라 여러 행일 수 있다)가 든다. 저장이 채운다. 쿠킹은 그 레벨을 대상에
    // 넣고(색인 태그 Level.StandaloneLevel), 스트리밍 레벨이면 인스턴스 행의 상자를 안쪽
    // 레벨의 크기로 바꾼다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly, MaxElements = 1048576)
    Array<LevelInstanceRow> standaloneLevels;
    // navigationData가 이 레벨보다 낡았는지다(Docs/Design/Navigation 15.6절). 덜 지었거나 지을 수
    // 없던 때의 저장이 적는다. 편집기가 열 때 다시 짓기를 권하고, 쿠킹은 Warning을 낸다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) bool navigationOutdated = false;
#endif
    // 스트리밍 레벨인지다(본문 WorldSettings::streaming.enabled를 저장이 옮겨 적는다 —
    // Docs/Design/WorldStreaming 2.1절 규칙 1). 로더가 본문을 해석하기 전에 본다: 스트리밍 레벨은
    // 주 Level로만 읽는다.
    ROCKS_PROPERTY(ReadOnly) bool streaming = false;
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
    // subPath) 순). 배치·codec은 body와 같은 규칙이다. 상한은 MaxLevelObjects다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 1048576) Array<LevelComponentData> componentData;
    // 레벨 조명 자료다(Docs/Design/Ignis 14.6.7절 IGD25 — UE ULevel::MapBuildData). Soft라 자료가
    // 없거나 손상돼도 레벨 적재는 실패하지 않는다(미구움으로 그린다). 쿠킹은 레벨 쿠킹 처리기가 이
    // 간선을 Follow로 판정해 cookSoftReferences와 무관하게 레벨과 함께 한다(태그
    // LightBake.LevelData — 14.6.9절 IG1c2).
    // 굽기 게시(IG7)만 바꾼다 — 편집 저장은 그대로 두고 복제는 비운다. 스트리밍 레벨의 쿠킹
    // 패키지에서는 비어 있다: 자료를 아래 lightingPart와 셀의 lightingPart로 나눠 싣는다.
    ROCKS_PROPERTY(ReadOnly) SoftObjectRef<LevelLightingData> lightingData;
    // 스트리밍 레벨의 셀 표다(Docs/Design/WorldStreaming 3.6절 — (격자, 공간 셀 먼저, 단계, 칸, 층)
    // 순). 쿠킹 패키지에만 있다. 셀이 있으면 위 본문 필드와 componentData는 늘 읽는 Actor의 것이다.
    // 공간 자료(navigation 묶음, 볼륨 벽돌)만 든 셀도 있다. 셀 하나는 ReadStreamingCell로 꺼낸다.
    ROCKS_PROPERTY(ReadOnly) StreamingCellTable streamingCells;
    // WorldStreamingSettings::layers와 같은 순서의 층 종류다. 스트리밍 레벨의 쿠킹 패키지에만 있다.
    // 런타임은 층 에셋을 읽지 않으므로 쿠킹이 옮겨 적는다.
    ROCKS_PROPERTY(ReadOnly) Array<WorldLayerType> streamingLayerTypes;
    // HLOD 셀의 격자다(Docs/Design/Hlod 5.3절). StreamingCellRecord::grid가
    // WorldStreamingSettings::GridCount() + i면 이 표의 i다. 굽던 때의 값이고, HLOD 셀이 있는
    // 클라이언트 쿠킹 패키지에만 있다.
    ROCKS_PROPERTY(ReadOnly) Array<StreamingGrid> hlodStreamingGrids;
    // 늘 읽는 Actor의 구운 조명과 레벨 전체의 광원·거친 볼륨이다(LightingPart byte —
    // Docs/Design/Ignis 14.17.4절). 고운 벽돌은 StreamingCellRecord::lightingVolume에 있다.
    // 스트리밍 레벨의 쿠킹 패키지에만 있다. 뜻은 StreamingCellRecord의 같은 이름 칸과 같다.
    ROCKS_PROPERTY(ReadOnly) BulkDataRef lightingPart;
    ROCKS_PROPERTY(ReadOnly) WorldBodyCodec lightingCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY(ReadOnly) uint64 lightingRawBytes = 0;
    ROCKS_PROPERTY(ReadOnly) Array<SoftObjectRef<>> lightingTextures;
    // lightingPart의 깊이 맵과 볼륨 층이 번호로 가리키는 bulk다(ReadLightingPart의 bulk). 레벨과
    // 함께 읽지 않고 쓸 때 읽는다.
    ROCKS_PROPERTY(ReadOnly) Array<BulkDataRef> lightingBulk;
    // HLOD 굽기 결과다(Docs/Design/Hlod 2.4절). id는 LevelHlodDataId(이 레벨)다. HLOD 굽기만
    // 바꾼다. 편집 저장은 그대로 두고 복제는 비운다. 쿠킹 패키지에서는 늘 비어 있다. 쿠킹이 자료를
    // 읽어 셀로 나눠 싣는다. 에셋 색인에는 태그 Hlod.LevelData로 적는다.
    ROCKS_PROPERTY(ReadOnly) SoftObjectRef<LevelHlodData> hlodData;
};

} // namespace rocks
