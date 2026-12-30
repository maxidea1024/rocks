#pragma once

#include <Core/Result.h>

// 오디오 trace 채널 audio와 형 Audio.PlaybackRequested·Audio.Playback의 등록이다(Docs/Design/
// AudioSystem 3.49.2절 AU8a). EngineAudio 모듈 Startup이 실행 중인 호스트 세션에 올리므로 보통은
// 부를 일이 없다. 호스트 밖에서 만든 세션(시험·도구)에 올릴 때 쓴다.
//
// 사용 예:
//   TraceSession session;
//   session.Start(settings);
//   RegisterAudioTraceTypes(session);
//   session.SetChannelEnabled(StringView("audio"), true);
//   ...
//   UnregisterAudioTraceTypes(session);
namespace rocks {

class TraceSession;

// 채널·형을 session에 올린다(세션이 실행 중일 때). 오류: 세션의 등록 오류(이미 있음
// AlreadyExists, 실행 중 아님 등 — 실패하면 올린 것을 되돌린다).
ROCKS_ENGINEAUDIO_API Result<void> RegisterAudioTraceTypes(TraceSession& session) noexcept;

// 올린 형·채널을 내린다. 오류: 세션의 해제 오류(없음 NotFound 등).
ROCKS_ENGINEAUDIO_API Result<void> UnregisterAudioTraceTypes(TraceSession& session) noexcept;

} // namespace rocks
