#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/Streaming/StreamingSourcePriority.h>
#include <World/Streaming/StreamingSourceShape.h>
#include <World/Streaming/StreamingSourceTargetBehavior.h>
#include <World/Streaming/StreamingSourceTargetState.h>

namespace rocks {

// 소유 Actor 둘레의 셀을 읽게 하는 스트리밍 소스다(UE UWorldPartitionStreamingSourceComponent —
// Docs/Design/WorldStreaming 2.6.4절). 플레이어가 없는 자리의 셀이 필요할 때 Actor에 붙인다. 자리와
// 방향은 소유 Actor의 뿌리 SceneComponent를 따르고, 뿌리가 없으면 원점이다.
//
// 게임 World(Game·Tryout)에 등록되어 있는 동안 소스를 낸다. Component의 활성(SetEnabled)은 보지
// 않는다. 끄려면 SetStreamingSourceEnabled(false)를 부른다. 바꾼 값은 다음 판정부터 쓰인다. 주
// Level이 스트리밍 레벨이 아니면 아무 일도 하지 않는다.
//
// 레벨에 놓을 때는 소유 Actor의 spatiallyLoaded를 끈다. 켜져 있으면 Actor가 셀에 들어가, 다른
// 소스가 그 셀을 읽기 전에는 이 소스도 없다.
//
// 사용 예(순간 이동할 자리를 미리 읽어만 두기):
//   auto source = world.AddComponent<StreamingSourceComponent>(portal);
//   if (source) {
//       (void)world.With<StreamingSourceComponent>(source.Value(), [](auto& value) noexcept {
//           value.SetTargetState(StreamingSourceTargetState::Loaded);
//           value.SetPriority(StreamingSourcePriority::High);
//       });
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLDSTREAMING_API StreamingSourceComponent : public Component,
                                                          public IStreamingSourceProvider {
    ROCKS_GENERATED_BODY()

public:
    explicit StreamingSourceComponent(Allocator& allocator) noexcept;

    bool IsStreamingSourceEnabled() const noexcept {
        return streamingSourceEnabled_;
    }

    // 소스를 켜고 끈다(UE EnableStreamingSource·DisableStreamingSource). 끄면 다른 소스가 고르지
    // 않는 셀은 내려간다.
    ROCKS_FUNCTION(ScriptCallable) void SetStreamingSourceEnabled(bool enabled) noexcept;

    StreamingSourceTargetState TargetState() const noexcept {
        return targetState_;
    }

    // 고른 셀을 읽어만 둘지(Loaded), World에 편입할지(Activated)다.
    ROCKS_FUNCTION(ScriptCallable) void SetTargetState(StreamingSourceTargetState state) noexcept;

    uint8 Priority() const noexcept {
        return priority_;
    }

    // 작을수록 이 소스의 셀을 먼저 읽는다(StreamingSourcePriority의 기준 값이나 사이 값).
    ROCKS_FUNCTION(ScriptCallable) void SetPriority(uint8 priority) noexcept;

    StreamingSourceTargetBehavior TargetBehavior() const noexcept {
        return targetBehavior_;
    }

    // TargetGrids가 고를 격자인지 뺄 격자인지다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetTargetBehavior(StreamingSourceTargetBehavior behavior) noexcept;

    // 값이 바뀌면 무효다.
    Span<const Name> TargetGrids() const noexcept {
        return targetGrids_.View();
    }

    // 격자 이름 목록을 바꾼다. 이름을 비운 주 격자는 DefaultStreamingGridName으로 고른다. None은
    // 어느 격자와도 맞지 않는다. 오류: World 안에서 그 World의 이름 pool이 발급하지 않은 이름, 할당
    // 실패(값은 그대로), 통지의 오류.
    Result<void> SetTargetGrids(Span<const Name> grids) noexcept;

    // 값이 바뀌면 무효다.
    Span<const StreamingSourceShape> Shapes() const noexcept {
        return shapes_.View();
    }

    // 셀을 고르는 범위를 바꾼다. 비우면 격자 로드 범위 구 하나다. 반지름이나 각이 0 이하인 범위는
    // 아무것도 고르지 않는다. 오류: 비유한 수(InvalidArgument), 할당 실패(값은 그대로), 통지의
    // 오류.
    //
    // 사용 예(격자 범위의 절반만):
    //   StreamingSourceShape near;
    //   near.loadingRangeScale = 0.5f;
    //   (void)source.SetShapes(Span<const StreamingSourceShape>(&near, 1));
    Result<void> SetShapes(Span<const StreamingSourceShape> shapes) noexcept;

    // 이 소스가 고르는 셀이 모두 targetState에 이르렀는지다(UE IsStreamingCompleted). 지금 자리와
    // 값으로 묻고, 셀을 읽기 시작하지는 않는다. 위치와 무관한 셀은 층 상태만큼 늘 본다. 소스가
    // 꺼졌거나, World에 없거나, 맵이 스트리밍 레벨이 아니면 참이다. 읽지 못한 셀이 있으면 계속
    // 거짓이다. 오류: 자리가 비유한 값이면 InvalidArgument, 할당 실패.
    //
    // 사용 예(목적지에 둔 소스가 다 읽으면 옮기기):
    //   auto ready = source.IsStreamingCompleted();
    //   if (ready && ready.Value()) { ... }
    ROCKS_FUNCTION(ScriptCallable) Result<bool> IsStreamingCompleted() const noexcept;

    // 소유 Actor의 지금 자리로 소스 하나를 더한다. 꺼져 있거나 World 밖이면 더하지 않는다. 오류:
    // 할당 실패.
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override;

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return Handle();
    }

#if ROCKS_WITH_EDITOR_DATA
    // 격자의 로드 범위를 쓰는 모양을 그릴 때의 반지름(cm)이다.
    int32 DefaultVisualizerLoadingRange() const noexcept {
        return defaultVisualizerLoadingRange_;
    }

    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }

    // 셀을 고르는 범위를 흰 선으로 넣는다(UE DrawVisualization). 꺼진 소스도 넣는다. World 밖이거나
    // 자리가 비유한 값이면 넣지 않는다.
    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;
#endif

protected:
    // 게임 World에서만 소스 제공자로 등록한다. 오류: 할당 실패.
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

private:
    // 소스의 자리다: 소유 Actor의 위치와, 뿌리 Component의 월드 회전(없으면 항등)이다.
    Result<void> ReadPlacement(Vec3d& location, Quatd& rotation) const noexcept;

    // 모든 값은 소스를 모을 때 읽는다. setter가 따로 할 일이 없다.
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "streamingSourceEnabled", ScriptReadOnly, Edit,
                   Category = "World Streaming",
                   Help = "Whether this component loads streaming cells around its actor.")
    bool streamingSourceEnabled_ = true;
    ROCKS_SETTER(AssignStreamingSourceEnabled, streamingSourceEnabled_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "targetState", ScriptReadOnly, Edit,
                   Category = "World Streaming",
                   Help = "Whether the cells are only loaded or also added to the world.")
    StreamingSourceTargetState targetState_ = StreamingSourceTargetState::Activated;
    ROCKS_SETTER(AssignTargetState, targetState_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "priority", ScriptReadOnly, Edit,
                   Category = "World Streaming",
                   Help = "Cells of sources with a lower value are loaded first.")
    uint8 priority_ = StreamingSourcePriority::Normal;
    ROCKS_SETTER(AssignPriority, priority_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "targetBehavior", ScriptReadOnly, Edit,
                   Category = "World Streaming",
                   Help = "Whether the target grids are the only grids used or the grids left out.")
    StreamingSourceTargetBehavior targetBehavior_ = StreamingSourceTargetBehavior::Include;
    ROCKS_SETTER(AssignTargetBehavior, targetBehavior_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "targetGrids", Edit, Category = "World Streaming",
                   Help = "Names of the streaming grids the target behavior applies to.")
    Array<Name> targetGrids_;
    ROCKS_SETTER(AssignTargetGrids, targetGrids_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "shapes", Edit, Category = "World Streaming",
                   Help = "Areas that pick cells. When empty, the loading range of each grid is "
                          "used.")
    Array<StreamingSourceShape> shapes_;
    ROCKS_SETTER(AssignShapes, shapes_)
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "defaultVisualizerLoadingRange", Category = "Debug",
                   Units = "Centimeters", Min = 1,
                   Help = "Radius drawn in the editor for areas that use the loading range of the "
                          "grid. It does not change which cells are loaded.")
    int32 defaultVisualizerLoadingRange_ = 10'000;
    ROCKS_SETTER(AssignDefaultVisualizerLoadingRange, defaultVisualizerLoadingRange_)
#endif
};

} // namespace rocks
