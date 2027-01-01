#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <LevelAssets/HlodCellSource.h>
#include <LevelAssets/LevelComponentData.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <WorldBody/WorldBodyTypes.h>

namespace rocks {

// 쿠킹한 스트리밍 레벨의 셀 하나다(UE UWorldPartitionRuntimeCell — Docs/Design/WorldStreaming
// 3.6절). 셀 Actor만 담은 본문과 그 본문이 쓰는 에셋 목록을 가진다. LevelAsset::streamingCells의
// 원소이고 레벨 쿠킹만 만든다.
//
// 셀이 쓰는 에셋은 모두 Soft 참조다. 주 레벨을 읽을 때 함께 읽지 않고, 셀을 읽을 때 assets를
// 상주시킨다.
ROCKS_STRUCT()
struct StreamingCellRecord {
    ROCKS_GENERATED_BODY()

    explicit StreamingCellRecord(Allocator& allocator) noexcept
        : name(allocator), layers(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          assets(allocator), softReferences(allocator), componentData(allocator),
          lightingTextures(allocator), hlodSources(allocator) {
    }

    // 로그와 디버그 화면이 쓰는 이름이다(StreamingCellPlan::name).
    ROCKS_PROPERTY() String name;
    // 격자 번호다(WorldStreamingSettings::Grid — 0이 주 격자).
    ROCKS_PROPERTY() uint16 grid = 0;
    // 거짓이면 위치와 무관하게 층 상태로만 켜지는 셀이다.
    ROCKS_PROPERTY() bool spatial = true;
    // 격자 단계다. 공간 밖 셀은 NonSpatialHierarchyLevel이다.
    ROCKS_PROPERTY() uint8 hierarchyLevel = 0;
    // 단계 안 칸 번호다(공간 밖 셀은 0, 2D 격자의 z는 0).
    ROCKS_PROPERTY() int64 x = 0;
    ROCKS_PROPERTY() int64 y = 0;
    ROCKS_PROPERTY() int64 z = 0;
    // WorldStreamingSettings::layers 번호다(오름차순·중복 없음). 비면 층과 무관하다.
    ROCKS_PROPERTY() Array<uint16> layers;
    // 칸 상자(cm)의 두 모서리다. 공간 밖 셀은 내용 상자와 같다.
    ROCKS_PROPERTY() Vec3d cellMin {};
    ROCKS_PROPERTY() Vec3d cellMax {};
    // 든 Actor의 bounds 합(cm)이다. 스트리밍 판정은 이것을 쓴다.
    ROCKS_PROPERTY() Vec3d contentMin {};
    ROCKS_PROPERTY() Vec3d contentMax {};
    // 읽는 순서를 정하는 값이다(격자 priority + 층 priority 합 — 작을수록 먼저).
    ROCKS_PROPERTY() int32 priority = 0;
    // 격자의 같은 이름 설정이다.
    ROCKS_PROPERTY() bool blockOnSlowStreaming = false;
    ROCKS_PROPERTY() bool clientOnlyVisible = false;
    // 내려간 먼 셀을 대신 그리는 셀인지다(Docs/Design/Hlod 5.3절). 표의 뒤쪽에 모여 있다. 격자는
    // LevelAsset::hlodStreamingGrids의 것이고, 클라이언트의 쿠킹에만 있다.
    ROCKS_PROPERTY() bool hlod = false;

    // 셀 본문이다. LevelAsset의 같은 이름 필드와 뜻이 같고, Level 하나에 셀 Actor만 든다
    // (WorldSettings와 레벨 스크립트는 없다).
    ROCKS_PROPERTY() BulkDataRef body;
    ROCKS_PROPERTY() WorldBodyCodec bodyCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 bodyRawBytes = 0;
    ROCKS_PROPERTY() Array<WorldBodyType> bodyTypes;
    ROCKS_PROPERTY() Array<WorldBodySubobject> bodySubobjects;
    ROCKS_PROPERTY() uint32 objectCount = 0;
    ROCKS_PROPERTY() uint32 actorCount = 0;
    // 셀 본문과 함께 상주해야 하는 에셋이다(LevelAsset::assetReferences의 셀 몫).
    ROCKS_PROPERTY() Array<SoftObjectRef<>> assets;
    // 함께 읽지 않는 대상이다(LevelAsset::softReferences의 셀 몫).
    ROCKS_PROPERTY() Array<SoftObjectRef<>> softReferences;
    // 셀 Actor의 리플렉션 밖 데이터 행이다((entity, subPath) 순).
    ROCKS_PROPERTY(MaxElements = 1048576) Array<LevelComponentData> componentData;
    // 셀에 든 navigation tile이다(NavLevelDataKind::Cell — Docs/Design/Navigation 8.3절). 비면 셀에
    // tile이 없다. 배치와 codec은 셀 본문과 같다.
    ROCKS_PROPERTY() BulkDataRef navigationData;
    ROCKS_PROPERTY() WorldBodyCodec navigationCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 navigationRawBytes = 0;
    // 저장한 navmesh에 이 셀의 형상과 modifier가 들어 있는지다(Docs/Design/Navigation 8.7절).
    // 거짓이면 셀이 오르내릴 때마다 DynamicModifiersOnly navmesh가 닿는 tile을 다시 짓는다.
    ROCKS_PROPERTY() bool baseNavigation = true;
    // 셀 Actor와 배치의 구운 조명이다(LightingPart byte — Docs/Design/Ignis 14.17.4절). 비면 셀에
    // 구운 결과가 없다. 배치와 codec은 셀 본문과 같다.
    ROCKS_PROPERTY() BulkDataRef lightingPart;
    ROCKS_PROPERTY() WorldBodyCodec lightingCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 lightingRawBytes = 0;
    // lightingPart의 atlas가 쓰는 텍스처다(id 순·중복 없음). assets처럼 셀을 읽을 때 상주시킨다.
    // 여러 셀이 같은 텍스처를 쓸 수 있다.
    ROCKS_PROPERTY() Array<SoftObjectRef<>> lightingTextures;
    // 이 셀에 놓인 볼륨 라이트맵 벽돌의 byte다(LightingPart::packedVolume — Docs/Design/Ignis
    // 14.17.7절). 비면 벽돌이 없다. 압축하지 않은 sidecar bulk이고, 셀을 읽은 뒤에 따로 읽는다.
    ROCKS_PROPERTY() BulkDataRef lightingVolume;
    // 든 HlodActor마다의 소스 셀이다(entity 순·중복 없음). hlod가 아니면 비어 있다. 저장하는 칸은
    // 셀 표의 새 형식(WorldStreaming 3.12절)이 더한다. 그때까지는 쿠킹 단계 사이에서만 쓴다.
    ROCKS_NATIVE() Array<HlodCellSource> hlodSources;
};

} // namespace rocks
