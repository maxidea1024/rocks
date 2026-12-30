#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EngineAudio/ControlMixProfile.h>
#include <EngineAudio/ControlMixProfileStage.h>
#include <Object/AssetId.h>

// 컨트롤 믹스 프로필의 저장소다(Docs/Design/AudioSystem 3.65.3절). 설정 문맥의 사용자 층
// (ControlMixProfileSettings)을 읽고 쓴다. 게임은 보통 AudioEngineSubsystem의
// SaveControlMixProfile· LoadControlMixProfile을 쓰고, 이 함수들은 재생 엔진 없이 프로필을 다루는
// 도구와 편집기가 쓴다.
//
// 스레드: 설정 문맥의 소유 스레드(게임 스레드)만 쓴다. 설정 문맥의 Sync 안에서 부르면 쓰기는
// Busy다(콘솔 명령 등 — 저장은 Sync를 부른다).
namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

namespace platform {
class FileSystem;
} // namespace platform

// 저장하는 프로필 수의 상한이다(모든 믹스 합).
inline constexpr uint32 MaxControlMixProfiles = 256;
// 프로필 번호의 상한이다(UE ProfileIndex는 편집기에서 0 이상이고 상한이 없다).
inline constexpr uint32 MaxControlMixProfileIndex = 255;

// 프로필 설정을 등록한다. 모듈 RegisterSettings가 부르고, 호스트 없이 설정 문맥을 만드는 시험도
// 부른다. 두 번 불러도 된다. 오류는 ConfigContext::RegisterSettings와 같다(문맥의 타입 등록부에
// EngineAudio 타입이 있어야 한다).
ROCKS_ENGINEAUDIO_API Result<void>
RegisterControlMixProfileSettings(config::ConfigContext& context) noexcept;

// 프로필을 저장할 수 있는 실행인지다. 오류: 설정이 등록되지 않았거나 사용자 폴더가 없음(봉인 모드
// 포함) Unsupported, 그 밖은 UserConfigDirectory와 같다.
ROCKS_ENGINEAUDIO_API Result<void>
CheckControlMixProfileStorage(config::ConfigContext& context) noexcept;

// 저장한 프로필이다(없으면 null). 포인터는 다음 Sync까지 유효하다.
ROCKS_ENGINEAUDIO_API const ControlMixProfile*
FindControlMixProfile(const config::ConfigContext& context, AssetId mix, uint32 index) noexcept;

// 프로필 하나를 바꾸거나 더하고 사용자 파일을 저장한다. SaveUserConfig를 쓰므로 아직 저장하지 않은
// 다른 사용자 설정도 함께 저장된다. 저장에 실패하면 메모리의 프로필도 앞의 값으로 되돌린다.
//
// 사용 예(편집기):
//   if (auto saved = StoreControlMixProfile(config, platform::PhysicalFileSystem(), mixId, 0,
//                                           stages.View()); !saved) { ... }
//
// 오류: null 믹스·범위 밖 번호 InvalidArgument, 프로필 상한 CapacityExceeded,
// CheckControlMixProfileStorage의 오류, Sync 안 Busy, 저장의 오류(SaveUserConfig).
ROCKS_ENGINEAUDIO_API Result<void>
StoreControlMixProfile(config::ConfigContext& context, platform::FileSystem& files, AssetId mix,
                       uint32 index, Span<const ControlMixProfileStage> stages) noexcept;

// 프로필 하나를 지우고 사용자 파일을 저장한다. 오류: 없으면 NotFound, 그 밖은
// StoreControlMixProfile과 같다.
ROCKS_ENGINEAUDIO_API Result<void> EraseControlMixProfile(config::ConfigContext& context,
                                                          platform::FileSystem& files, AssetId mix,
                                                          uint32 index) noexcept;

} // namespace rocks
