#pragma once

#include <Base/Types.h>
#include <Config/CVar.h>

// 굽는 중의 미리보기가 읽는 CVar다(Docs/Design/Ignis 14.20.6절). 정의와 등록은
// WorldIntegrationSettings.cpp이고, 에디터 데이터 빌드에만 있다.
namespace rocks::lightmap_preview_settings {

inline constexpr int32 DefaultMaximumMebibytes = 1024;
inline constexpr int32 DefaultUploadKibibytes = 4096;

extern CVar<int32> MaximumMebibytesVar;
extern CVar<int32> UploadKibibytesVar;

// 한 프레임에 텍스처로 올릴 byte의 상한이다. 게임 스레드에서 부른다.
uint64 UploadBytes() noexcept;

} // namespace rocks::lightmap_preview_settings
