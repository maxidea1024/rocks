#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>

// 레벨 패키지의 대표 에셋이다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.1·2.2절, UE UWorld
// 맵 에셋 대응). Level·Actor·Component는 패키지 export가 아니라 body(graph v2 byte — bulk entry)의
// 값이고, 로드는 World registry로 바로 한다(LP-D1). 모든 필드는 ReadOnly다(저장 단계만 쓴다).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

class LevelAsset;

// 본문 노드 타입 하나의 지문 행이다(2.5절 — TypeId 정렬). 패키지 Summary의 타입 버전 표·
// ClassDefaults와 같은 판정을 본문에 준다.
ROCKS_STRUCT()
struct LevelBodyType {
    ROCKS_GENERATED_BODY()

    // 노드 TypeId다.
    ROCKS_PROPERTY() Guid type;
    // 저장 당시 스키마 버전이다(노드 Record의 version과 같다).
    ROCKS_PROPERTY() uint32 schemaVersion = 0;
    // 저장 구성(에디터 패키지 = Editor, 쿠킹 = Cooked)의 클래스 기본값 레코드 지문이다(레코드
    // 없는 타입은 0).
    ROCKS_PROPERTY() ContentHash classDefaults;
};

// 본문의 선언 subobject 노드가 기준으로 쓰는 subobject 기본값 지문 행이다(2.5절 — (owner,
// subobject) 정렬). subobject 기본값은 소유 클래스 지문으로 알 수 없어 따로 둔다.
ROCKS_STRUCT()
struct LevelBodySubobject {
    ROCKS_GENERATED_BODY()

    // 소유 클래스 TypeId다.
    ROCKS_PROPERTY() Guid owner;
    // SubobjectGuid다.
    ROCKS_PROPERTY() Guid subobject;
    // 저장 구성의 subobject 기본값 레코드 지문이다(레코드가 없으면 0).
    ROCKS_PROPERTY() ContentHash defaults;
};

// 본문 bulk byte의 codec이다(2.6절 본문 codec — sidecar 항목은 압축이 없어 본문 자체를 압축한다).
ROCKS_ENUM()
enum class LevelBodyCodec : uint8 {
    // 본문 byte가 graph v2 그대로다(에디터 패키지 — 패키지 bulk가 압축, 패키지 안 쿠킹 본문).
    None = 0,
    // 본문 byte가 Zstd frame 하나다(sidecar 쿠킹 본문 — 프로필 bulkCodec이 Zstd일 때).
    Zstd = 1
};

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
//   auto stage = BeginLevelBody(..., bytes, LevelBodyTables{asset->bodyTypes.View(), ...}, ...);
ROCKS_CLASS()
class ROCKS_LEVELASSETS_API LevelAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelAsset(Allocator& allocator) noexcept
        : bodyTypes(allocator), bodySubobjects(allocator), assetReferences(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorAssetReferences(allocator),
#endif
          softReferences(allocator), entityLevels(allocator) {
    }

    // 레벨 본문 — graph v2 byte(2.3절). 에디터 패키지는 패키지 안 bulk(Zstd), 쿠킹 패키지는
    // sidecar(서버 프로필은 패키지 안 — 3.4절).
    ROCKS_PROPERTY(ReadOnly) BulkDataRef body;
    // body byte의 codec과 푼 byte 수다(None이면 0 — 2.6절, DecodeLevelBodyBytes).
    ROCKS_PROPERTY(ReadOnly) LevelBodyCodec bodyCodec = LevelBodyCodec::None;
    ROCKS_PROPERTY(ReadOnly) uint64 bodyRawBytes = 0;
    // 본문 노드 타입 지문 표(2.5절 — TypeId 정렬).
    ROCKS_PROPERTY(ReadOnly) Array<LevelBodyType> bodyTypes;
    // 본문 선언 subobject 노드의 subobject 기본값 지문 표(2.5절 — (owner, subobject) 정렬).
    ROCKS_PROPERTY(ReadOnly) Array<LevelBodySubobject> bodySubobjects;
    // 본문 Soft 값 가운데 함께 읽을 대상과 본문 Sparks 클래스의 스크립트 에셋(2.4절) — 패키지
    // import라 Hard 의존이다.
    ROCKS_PROPERTY(ReadOnly) ObjectRefArray<Object> assetReferences;
#if ROCKS_WITH_EDITOR_DATA
    // EditorOnly 쓰임만 있는 대상(2.4절) — EditorOnly 의존(쿠킹 폐포에 들어가지 않는다).
    ROCKS_PROPERTY(ReadOnly, EditorOnly) ObjectRefArray<Object> editorAssetReferences;
#endif
    // 함께 읽지 않는 대상(다른 레벨, LazyLoad 필드 값 — 2.4절) — Soft 의존이다.
    ROCKS_PROPERTY(ReadOnly) Array<SoftObjectRef<>> softReferences;
    // 다른 Level을 가리키는 SoftEntityId 값의 대상 레벨 표(4.4절 — entity 정렬).
    ROCKS_PROPERTY(ReadOnly) Array<LevelEntityLevel> entityLevels;
    // 본문 노드 수다(NodeTable과 다르면 CorruptPackage).
    ROCKS_PROPERTY(ReadOnly) uint32 objectCount = 0;
    // Level actors의 Actor 수다(본문과 다르면 CorruptPackage).
    ROCKS_PROPERTY(ReadOnly) uint32 actorCount = 0;
};

} // namespace rocks
