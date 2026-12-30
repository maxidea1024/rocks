#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <WorldBody/WorldBodyTypes.h>

namespace rocks {

// Actor 아래 객체(Actor 자신 포함) 하나의 리플렉션 밖 데이터 행이다(Docs/Design/LevelPackage/
// 07-ComponentData.ko.md 7.2절 — (entity, subPath) byte 순·중복 없음). 에디터 패키지 행은 native
// 편집 데이터(NativeEditDataPurpose::LevelSave — 7.3절), 쿠킹 패키지 행은 쿠킹 데이터(7.4절)다.
ROCKS_STRUCT()
struct LevelComponentData {
    ROCKS_GENERATED_BODY()

    // head의 가장 많은 byte 수다.
    static constexpr usize MaxHeadBytes = 64;

    explicit LevelComponentData(Allocator& allocator) noexcept
        : subPath(allocator), head(allocator) {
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
    // 에디터 패키지 행의 푼 byte 앞 MaxHeadBytes의 사본이다(더 짧으면 전체). 많은 행 가운데 필요한
    // 것을 data를 읽지 않고 고른다. 이 값을 두기 전에 저장한 행과 쿠킹 패키지의 행은 비어 있다.
    ROCKS_PROPERTY() Array<uint8> head;
};

} // namespace rocks
