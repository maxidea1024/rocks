#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 지울 때까지 남는 글자의 시간이다(UE Duration −1).
inline constexpr float DebugTextPersistent = -1.0f;

// 디버그 글자 하나의 선택 값이다(Docs/Design/EngineRuntime 45.2절 — UE DrawDebugString의 뒤쪽
// 인자).
//
// 사용 예:
//   DebugTextOptions options;
//   options.baseActor = enemy.Handle();
//   options.color = Color::Red();
//   options.duration = 2.0f;
//   DrawDebugString(world, Vec3d(0.0, 0.0, 100.0), "Alert", options);
struct DebugTextOptions {
    // 있으면 자리는 이 Actor의 지금 자리에서 잰 거리다. 뒤에 Actor가 움직여도 글자는 그대로다.
    // Actor가 사라지면 글자도 빠진다.
    ObjectHandle baseActor{};
    // 네 채널이 모두 0이면 흰색으로 바꾼다(UE).
    Color color = Color::White();
    // 보일 시간(게임 시간, 초)이다. DebugTextPersistent면 지울 때까지, 0이면 한 번만 보인다.
    float duration = DebugTextPersistent;
    // 검은 그림자를 단다.
    bool drawShadow = false;
    // 글자 크기 배율이다(0보다 크다).
    float fontScale = 1.0f;
};

// 목록에 든 글자 하나다(DebugTextSubsystem::Texts).
struct DebugTextEntry {
    explicit DebugTextEntry(Allocator& allocator) noexcept : text(allocator) {
    }

    // 이 World에서 겹치지 않는 번호다. 그리는 쪽이 앞 프레임의 글자를 다시 찾는 열쇠다.
    uint64 id = 0;
    String text;
    // 월드 자리다.
    Vec3d location;
    Color color;
    float fontScale = 1.0f;
    bool drawShadow = false;
    // 보일 시간(초)이다. DebugTextPersistent면 지울 때까지다.
    float duration = DebugTextPersistent;
    // 이 글자의 묶음이다(없으면 null).
    ObjectHandle baseActor{};
    // 넣은 World 프레임(GameClock::FrameIndex)이다.
    uint64 frame = 0;
    // 시간을 재기 시작한 게임 시각(초)이다. 처음 보인 프레임의 시작이고, 아직 보이지 않았으면 넣은
    // 때다.
    double startSeconds = 0.0;
    // 한 번이라도 보였다(DebugTextSubsystem::NoteShown).
    bool shown = false;
};

} // namespace rocks
