#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Streaming/StreamingSourcePriority.h>
#include <World/Streaming/StreamingSourceShape.h>
#include <World/Streaming/StreamingSourceTargetBehavior.h>
#include <World/Streaming/StreamingSourceTargetState.h>

namespace rocks {

// 스트리밍 셀을 고르는 소스 하나의 이번 프레임 값이다(UE FWorldPartitionStreamingSource —
// Docs/Design/WorldStreaming 2.6.1절). 보통 플레이어의 눈 위치이고, IStreamingSourceProvider가
// 낸다.
//
// 사용 예(순간 이동할 자리를 미리 읽기):
//   StreamingSource target(allocator);
//   target.location = destination;
//   target.targetState = StreamingSourceTargetState::Loaded;
ROCKS_STRUCT()
struct StreamingSource {
    ROCKS_GENERATED_BODY()

    explicit StreamingSource(Allocator& allocator) noexcept
        : targetGrids(allocator), shapes(allocator) {
    }

    // 진단에 쓰는 이름이다. 비어도 된다(진단은 owner도 적는다).
    ROCKS_PROPERTY(Edit, Category = "World Streaming") Name name;
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Units = "Centimeters") Vec3d location {};
    // 부채꼴 모양의 방향과 셀 정렬에 쓴다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming") Quatd rotation = Quatd::Identity();
    ROCKS_PROPERTY(Edit, Category = "World Streaming")
    StreamingSourceTargetState targetState = StreamingSourceTargetState::Activated;
    // 참이면 셀이 늦을 때 이 소스 때문에 게임이 기다릴 수 있다(격자도 blockOnSlowStreaming이어야
    // 한다).
    ROCKS_PROPERTY(Edit, Category = "World Streaming") bool blockOnSlowLoading = false;
    // 작을수록 이 소스가 고른 셀을 먼저 읽는다(StreamingSourcePriority).
    ROCKS_PROPERTY(Edit, Category = "World Streaming")
    uint8 priority = StreamingSourcePriority::Normal;
    // 셀 정렬에 쓰는 속도(cm/s)다. 0이 아니면 움직이는 쪽 셀을 먼저 읽는다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming") Vec3d velocity {};
    ROCKS_PROPERTY(Edit, Category = "World Streaming")
    StreamingSourceTargetBehavior targetBehavior = StreamingSourceTargetBehavior::Include;
    // targetBehavior가 고르거나 빼는 격자 이름이다(이름 없는 주 격자는 DefaultStreamingGridName).
    ROCKS_PROPERTY(Edit, Category = "World Streaming") Array<Name> targetGrids;
    // 비면 격자 로드 범위 구 하나다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming") Array<StreamingSourceShape> shapes;
    // 참이면 3D 격자에서도 높이를 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming") bool force2D = false;
    // 이 소스를 낸 제공자의 주인이다. World가 모을 때 채운다.
    ROCKS_NATIVE() ObjectHandle owner;
};

} // namespace rocks
