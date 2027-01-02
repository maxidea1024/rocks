#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 그리는 화면이다(ScreenCanvasComponent::ReceiveDrawScreen).
//
// 사용 예(Sparks — 이 컴포넌트를 가진 Pawn의 플레이어에게만 그린다):
//   if (info.PlayerPawn != Owner) { return; }
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenDrawInfo {
    ROCKS_GENERATED_BODY()

    // 이 플레이어 화면의 픽셀 크기다. 분할 화면이면 자기 몫이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec2 size {};
    // UI 1 단위의 픽셀 수다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float dpiScale = 1.0f;
    // 화면에 있는 플레이어의 번호다. 앞의 플레이어가 빠지면 당겨진다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) int32 playerIndex = 0;
    // 카메라의 월드 위치(cm)다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec3d viewLocation {};
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<PlayerController> controller;
    // 그 플레이어가 조종하는 Pawn이다. 없으면 null이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<Pawn> playerPawn;
};

} // namespace rocks
