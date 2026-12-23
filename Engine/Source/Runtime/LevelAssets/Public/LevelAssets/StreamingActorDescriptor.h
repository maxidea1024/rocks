#pragma once

#include <Object/AssetId.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <LevelAssets/StreamingDescriptorKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// 레벨 저장이 저장 Actor·배치마다 적는 스트리밍 정보다(UE FWorldPartitionActorDesc —
// Docs/Design/WorldStreaming 2.5절). 쿠킹은 등록된 Component가 없어 bounds를 계산할 수 없으므로
// 편집 World가 있는 저장이 적어 둔다. LevelAsset::streamingDescriptors(EditorOnly)의 원소이고
// (kind, entity (high, low)) 순·중복 없음이다.
ROCKS_STRUCT()
struct StreamingActorDescriptor {
    ROCKS_GENERATED_BODY()

    explicit StreamingActorDescriptor(Allocator& allocator) noexcept
        : runtimeGrid(allocator), worldLayers(allocator), references(allocator) {
    }

    ROCKS_PROPERTY() StreamingDescriptorKind kind = StreamingDescriptorKind::Actor;
    // Actor 행은 저장 entityGuid(레벨 지역 값), Placement 행은 배치 instanceGuid다.
    ROCKS_PROPERTY() Guid entity;
    // Actor 클래스다(Placement 행은 배치 원소 타입).
    ROCKS_PROPERTY() Guid type;
    // 레벨 좌표 bounds 상자(cm)의 두 모서리다(Placement 행은 펼친 Actor의 합).
    ROCKS_PROPERTY() Vec3d boundsMin {};
    ROCKS_PROPERTY() Vec3d boundsMax {};
    // 격자 이름이다(빈 문자열이면 주 격자). 저장하는 쪽과 읽는 쪽의 NamePool이 다를 수 있어 Name이
    // 아니라 문자열이다.
    ROCKS_PROPERTY() String runtimeGrid;
    // 가까울 때만 읽는지다(Actor 값과 CanBeSpatiallyLoaded의 AND — Placement 행은 모두의 AND).
    ROCKS_PROPERTY() bool spatiallyLoaded = true;
    // 월드 층 에셋 id다((high, low) 순·중복 없음).
    ROCKS_PROPERTY() Array<AssetId> worldLayers;
    // 강한·weak 참조로 가리키는 같은 Level 다른 행의 entity다((high, low) 순·중복 없음). 함께
    // 읽어야 하는 Actor를 묶는 데 쓴다.
    ROCKS_PROPERTY() Array<Guid> references;
};

// source 행을 out 끝에 복사한다. 오류: 할당 실패(out의 더한 부분은 정해지지 않는다).
ROCKS_LEVELASSETS_API Result<void>
CopyStreamingDescriptors(Span<const StreamingActorDescriptor> source,
                         Array<StreamingActorDescriptor>& out) noexcept;

// 행 표의 순서다: kind, 그다음 entity (high, low).
ROCKS_LEVELASSETS_API bool StreamingDescriptorLess(const StreamingActorDescriptor& left,
                                                   const StreamingActorDescriptor& right) noexcept;

} // namespace rocks
