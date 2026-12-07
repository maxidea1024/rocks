#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Meta/Annotations.h>

// World 데이터를 값으로 담는 대표 에셋(LevelAsset·PrefabAsset)의 본문 표 struct다
// (Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.5·2.6절, Docs/Design/Prefab 11.2절). 본문
// 노드 타입마다 지문 행 하나, 선언 subobject 노드마다 기본값 지문 행 하나를 둔다. 판정은 패키지
// Summary의 타입 버전 표·ClassDefaults와 같다(CheckWorldBodyTables).
namespace rocks {

// 본문 노드 타입 하나의 지문 행이다(TypeId 정렬).
ROCKS_STRUCT()
struct WorldBodyType {
    ROCKS_GENERATED_BODY()

    // 노드 TypeId다.
    ROCKS_PROPERTY() Guid type;
    // 저장 당시 스키마 버전이다(노드 Record의 version과 같다).
    ROCKS_PROPERTY() uint32 schemaVersion = 0;
    // 저장 구성(에디터 패키지 = Editor, 쿠킹 = Cooked)의 클래스 기본값 레코드 지문이다(레코드
    // 없는 타입은 0).
    ROCKS_PROPERTY() ContentHash classDefaults;
};

// 본문의 선언 subobject 노드가 기준으로 쓰는 subobject 기본값 지문 행이다((owner, subobject)
// 정렬). subobject 기본값은 소유 클래스 지문으로 알 수 없어 따로 둔다.
ROCKS_STRUCT()
struct WorldBodySubobject {
    ROCKS_GENERATED_BODY()

    // 소유 클래스 TypeId다.
    ROCKS_PROPERTY() Guid owner;
    // SubobjectGuid다.
    ROCKS_PROPERTY() Guid subobject;
    // 저장 구성의 subobject 기본값 레코드 지문이다(레코드가 없으면 0).
    ROCKS_PROPERTY() ContentHash defaults;
};

// 본문 bulk byte의 codec이다(LevelPackage 2.6절 본문 codec — sidecar 항목은 압축이 없어 본문
// 자체를 압축한다).
ROCKS_ENUM()
enum class WorldBodyCodec : uint8 {
    // 본문 byte가 graph v2 그대로다(에디터 패키지 — 패키지 bulk가 압축, 패키지 안 쿠킹 본문).
    None = 0,
    // 본문 byte가 Zstd frame 하나다(sidecar 쿠킹 본문 — 프로필 bulkCodec이 Zstd일 때).
    Zstd = 1
};

} // namespace rocks
