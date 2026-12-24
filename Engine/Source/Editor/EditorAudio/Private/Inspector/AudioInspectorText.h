#pragma once

#include "AudioInspectorColumn.h"
#include "AudioInspectorModel.h"

#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

// Audio Inspector 테이블의 글자다(Docs/Design/AudioSystem 3.61.5절).
namespace rocks::editor {

// 상태의 이름이다. 끝난 줄은 Ended, 일시정지한 줄은 Paused다.
TextLiteral AudioInspectorStateText(const AudioInspectorRow& row) noexcept;
TextLiteral PlaybackActivityText(PlaybackActivity activity) noexcept;
TextLiteral AudioInspectorEndedText() noexcept;
// 끝난 까닭이다. None은 월드가 끝나 까닭 없이 사라진 재생이다.
TextLiteral PlaybackEndReasonText(PlaybackEndReason reason) noexcept;
TextLiteral AudioInspectorEventText(AudioInspectorEventKind kind) noexcept;

// 열의 제목과 도움말이다.
TextLiteral AudioInspectorColumnText(AudioInspectorColumn column) noexcept;
TextLiteral AudioInspectorColumnToolTip(AudioInspectorColumn column) noexcept;
// 저장에 쓰는 열 이름이다(언어와 상관없다).
StringView AudioInspectorColumnId(AudioInspectorColumn column) noexcept;

// 칸에 보일 자리까지 반올림한 값이다. 같으면 칸을 다시 쓰지 않아도 된다. 뜻이 없는 칸(자리 없는
// 소리의 거리 등)과 글자 칸은 빈 값이다. decibels는 크기 열을 dB로 보일지다.
Optional<int64> AudioInspectorCellValue(const AudioInspectorRow& row, AudioInspectorColumn column,
                                        bool decibels) noexcept;
// AudioInspectorCellValue의 값을 글자로 만든다.
Text AudioInspectorCellText(AudioInspectorColumn column, int64 value, bool decibels) noexcept;

// 크기(선형) 하나를 dB나 선형으로 적은 값과 그 글자다. dB인지도 값에 들어 있다. 크기 차례와 값의
// 차례가 같다.
int64 AudioInspectorLevelStamp(float level, bool decibels) noexcept;
Text AudioInspectorLevelText(int64 stamp) noexcept;
// dB로 적을 때 "-inf dB"보다 큰지다.
bool IsAudioInspectorLevelAudible(float level) noexcept;

// 단위가 붙은 글자다. tenths는 0.1 dB 단위다.
Text AudioInspectorDecibelsText(int64 tenths) noexcept;
Text AudioInspectorHertzText(int64 hertz) noexcept;

// 소수 셋째 자리까지 적은 수와 그 글자다.
int64 AudioInspectorNumberStamp(float number) noexcept;
Text AudioInspectorNumberText(int64 stamp) noexcept;

} // namespace rocks::editor
