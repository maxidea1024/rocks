#pragma once

#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelEditor/LevelViewportUserSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 레벨 viewport 사용자 층 입력의 태그다(ReplaceLayerText — 37.12절 7).
inline constexpr StringView LevelViewportPreferencesTag = "levelviewport";
// 첫 판 레벨 viewport의 키다(UE `LevelViewport0` — 배치 분할이 생기면 viewport마다 다르다).
inline constexpr StringView LevelViewportDefaultKey = "LevelViewport0";

// 레벨 viewport 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/RocksStrata 37.12절 7 — STD203,
// PlacementPreferences와 같은 꼴, UE SLevelViewport가 PerInstanceSettings를
// EditorPerProjectUserSettings에 쓰는 것과 같다). LevelEditor 모듈이 하나를 쥐고 레벨 viewport
// 패널이 쓴다.
//
// config 문맥이 붙으면(Attach) 값은 문맥의 LevelViewportUserSettings이고 바꾸면 사용자 층에 쓰고
// 저장한다. 붙지 않았으면 자기 값만 쓴다(시험 — 저장하지 않는 것이 계약이다). 붙이기는 참조 수를
// 센다: 마지막 Release가 config 값을 자기 값으로 옮기고 뗀다. 소유 스레드(편집기 UI 스레드)
// 전용이다.
//
// 사용 예:
//   LevelViewportPreferences preferences(allocator);
//   if (context.settings != nullptr) {
//       attached = preferences.Attach(*context.settings, platform::PhysicalFileSystem()).IsOk();
//   }
//   LevelViewportInstanceSettings value =
//       preferences.Viewport(LevelViewportDefaultKey).ValueOr(LevelViewportInstanceSettings());
//   value.realtime = false;
//   (void)preferences.SetViewport(LevelViewportDefaultKey, value);
//   ...
//   if (attached) {
//       preferences.Release();
//   }
class LevelViewportPreferences final {
public:
    explicit LevelViewportPreferences(Allocator& allocator) noexcept;

    // 붙은 채로 부서지면 계약 위반이다(Fatal — 모든 Attach는 Release와 짝이다).
    ~LevelViewportPreferences() noexcept;

    LevelViewportPreferences(const LevelViewportPreferences&) = delete;
    LevelViewportPreferences& operator=(const LevelViewportPreferences&) = delete;

    // 지금 값이다(붙었으면 config의 값, 아니면 자기 값). 참조는 다음 SetViewport·Attach·Release까지
    // 쓴다.
    const LevelViewportUserSettings& Values() const noexcept;

    // key viewport의 저장값이다(없으면 비어 있다 — 패널이 기본을 정한다).
    Optional<LevelViewportInstanceSettings> Viewport(StringView key) const noexcept;

    // key viewport의 값 전부를 바꾼다(UE SaveConfig처럼 viewport 상태를 통째로 쓴다). 붙었으면
    // 사용자 층 입력
    // `{"LevelViewport":{"viewports":{"<key>":{"realtime":...}, ...}}}`(지금 viewport 값 전부 —
    // 입력은 태그로 바뀌어 쌓이지 않는다)을 전용 태그(LevelViewportPreferencesTag)로 바꿔 넣고
    // Sync한 뒤 사용자 파일을 저장한다. 사용자 층 폴더가 없으면(봉인·프로젝트 없음) 메모리 값만
    // 두고 Info 한 번이다. 오류(Error를 남긴다): 빈 key는 InvalidArgument, 입력 글 만들기·층 입력
    // 거부·Sync 실패(값은 그대로), 저장 실패(Sync한 메모리 값은 남는다), 할당 실패.
    Result<void> SetViewport(StringView key, const LevelViewportInstanceSettings& value) noexcept;

    // config 문맥을 붙인다(참조 수를 센다). config·files는 마지막 Release까지 산다. 오류: 이미 다른
    // 문맥이 붙었으면 InvalidArgument(Error), 문맥에 LevelViewportUserSettings가 등록되지 않았으면
    // NotFound(Warning) — 둘 다 참조 수를 늘리지 않는다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;

    // Attach 하나를 놓는다. 참조 수가 0이 되면 config 값을 자기 값으로 옮기고 뗀다(옮기다 할당이
    // 실패하면 자기 값은 비고 Warning이다). 붙지 않았는데 부르면 계약 위반이다(Fatal).
    void Release() noexcept;

    bool IsAttached() const noexcept {
        return config_ != nullptr;
    }

private:
    Allocator& allocator_;
    // 붙지 않았을 때의 값이다(뗄 때 config의 마지막 값을 받는다).
    LevelViewportUserSettings own_;
    config::ConfigContext* config_ = nullptr;
    platform::FileSystem* files_ = nullptr;
    // config 값이다(붙은 동안 — 문맥 수명 동안 같은 주소, 내용은 Sync가 바꾼다).
    const LevelViewportUserSettings* attached_ = nullptr;
    uint32 attachCount_ = 0;
    // 사용자 층 폴더가 없어 저장하지 못함을 알렸는지다(한 번만 Info).
    bool unsavedNoted_ = false;
};

} // namespace rocks::editor
