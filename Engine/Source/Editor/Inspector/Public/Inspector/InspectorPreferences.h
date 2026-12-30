#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorUserSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// Inspector 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/RocksStrata 31장 STD137·세부 12 — UE
// FComponentTransformDetails가 GConfig에서 읽고 누를 때 바로 쓰는 것과 같다). Inspector 모듈이
// 하나를 쥐고 보기·원본은 InspectorViewArgs::preferences로 받는다.
//
// config 문맥이 붙으면(Attach) 값은 문맥의 InspectorUserSettings이고 바꾸면 사용자 층에 쓰고
// 저장한다. 붙지 않았으면 자기 값만 쓴다(시험·단독 갤러리 — 저장하지 않는 것이 계약이다). 붙이기는
// 패널 수명이다: 패널 내용을 만들 때 Attach, 부술 때 Release이고 참조 수가 0이 되면 마지막 값을
// 자기 값으로 옮기고 뗀다(셸의 config 문맥은 모듈보다 먼저 사라진다). 소유 스레드(편집기 UI 스레드)
// 전용이다.
//
// 사용 예:
//   InspectorPreferences preferences;
//   if (context.settings != nullptr) {
//       attached = preferences.Attach(*context.settings, platform::PhysicalFileSystem()).IsOk();
//   }
//   (void)view->Initialize({.editors = &editors, .preferences = &preferences});
//   ...
//   if (attached) {
//       preferences.Release();
//   }
class ROCKS_INSPECTOR_API InspectorPreferences {
public:
    InspectorPreferences() noexcept = default;

    // 붙은 채로 부서지면 계약 위반이다(Fatal — 모든 Attach는 Release와 짝이다).
    ~InspectorPreferences() noexcept;

    InspectorPreferences(const InspectorPreferences&) = delete;
    InspectorPreferences& operator=(const InspectorPreferences&) = delete;

    // 지금 값이다. 붙었으면 config의 값(다음 Sync까지 그대로 — 바뀐 값은 칸의 다음 다시 보이기가
    // 따른다), 아니면 자기 값이다. 참조는 다음 Set·Attach·Release까지 쓴다.
    const InspectorUserSettings& Values() const noexcept;

    // 배율 잠금을 바꾼다. 붙었으면 사용자 층 입력 `{"Inspector":{"preserveScaleRatio":<값>}}`을
    // 넣고 Sync한 뒤 사용자 파일을 저장한다. 오류(Error를 남긴다): 층 입력 거부·Sync 실패(값은
    // 그대로), 저장 실패(Sync한 메모리 값은 남는다 — 다음 저장이 다시 쓴다).
    Result<void> SetPreserveScaleRatio(bool preserve) noexcept;

    // 컴포넌트 트리 높이의 몫을 바꾼다(47장 47.4.1절 6 — 끌기가 끝날 때 한 번 부른다). 저장과
    // 오류는 SetPreserveScaleRatio와 같다. 유한수가 아니면 InvalidArgument다.
    Result<void> SetComponentTreeRatio(float ratio) noexcept;

    // config 문맥을 붙인다(참조 수를 센다). config·files는 마지막 Release까지 산다. 오류: 이미 다른
    // 문맥이 붙었으면 InvalidArgument(Error), 문맥에 InspectorUserSettings가 등록되지 않았으면
    // NotFound(Warning) — 둘 다 참조 수를 늘리지 않는다(Release를 부르지 않는다).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;

    // Attach 하나를 놓는다. 참조 수가 0이 되면 config 값을 자기 값으로 옮기고 뗀다. 붙지 않았는데
    // 부르면 계약 위반이다(Fatal).
    void Release() noexcept;

    bool IsAttached() const noexcept {
        return config_ != nullptr;
    }

private:
    // 사용자 층 입력 text를 넣고 Sync한 뒤 저장한다(붙었을 때만 부른다).
    Result<void> WriteUserLayer(StringView text) noexcept;

    // 붙지 않았을 때의 값이다(뗄 때 config의 마지막 값을 받는다).
    InspectorUserSettings own_{};
    config::ConfigContext* config_ = nullptr;
    platform::FileSystem* files_ = nullptr;
    // config 값이다(붙은 동안 — 문맥 수명 동안 같은 주소, 내용은 Sync가 바꾼다).
    const InspectorUserSettings* attached_ = nullptr;
    uint32 attachCount_ = 0;
    // 사용자 층 폴더가 없어 저장하지 못함을 알렸는지다(한 번만 Info).
    bool unsavedNoted_ = false;
};

} // namespace rocks::editor
