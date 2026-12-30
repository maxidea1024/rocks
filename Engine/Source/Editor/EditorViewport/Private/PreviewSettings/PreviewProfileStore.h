#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <SettingsEditor/SettingsSectionEditing.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

struct PreviewRigState;

// viewport에서 바꾼 미리보기 설정을 사용자 층에 저장한다(Docs/Design/RocksStrata 48.4절 4). 설정
// 편집 창구를 처음 쓸 때 열어 계속 쥔다. 설정 화면이 하나도 열려 있지 않아도 실행 취소 기록이
// 남아, 나중에 연 설정 화면에서 되돌릴 수 있다. EditorViewport 모듈이 하나를 갖는다. UI 스레드
// 전용이다.
//
// 사용 예:
//   store.Start(PreviewProfileStore::OpenHook::CreateLambda(...EditSection...));
//   if (auto stored = store.StoreRig(settings, scene.Rig()); !stored) { /* Warning */ }
//   store.Release();  // SettingsEditor 모듈이 내려가기 전에
class PreviewProfileStore {
public:
    // AssetPreview 절의 편집 창구를 연다.
    using OpenHook =
        Delegate<Result<UniquePtr<SettingsSectionEditing>>(config::ConfigContext& settings)>;

    explicit PreviewProfileStore(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    PreviewProfileStore(const PreviewProfileStore&) = delete;
    PreviewProfileStore& operator=(const PreviewProfileStore&) = delete;

    void Start(OpenHook&& open) noexcept;
    // 쥔 창구를 놓는다. 그 뒤의 저장은 NotReady다.
    void Release() noexcept;

    // 고른 프로필에 조명 상태를 저장한다. 달라진 값만 쓰고 실행 취소 하나다. 오류: 시작 전·Release
    // 뒤 NotReady, 창구를 열지 못한 오류, PreviewProfileEdits::SetRig의 오류, 저장한 값이 설정에
    // 나타나지 않음 IoError(파일에 쓰지 못했거나 더 강한 층이 가렸다).
    Result<void> StoreRig(config::ConfigContext& settings, const PreviewRigState& rig) noexcept;

    // index 프로필을 고른다. 실행 취소 하나이고 이미 골랐으면 기록하지 않는다. 오류: 없는 번호
    // InvalidArgument, 그 밖은 StoreRig와 같다.
    Result<void> Select(config::ConfigContext& settings, usize index) noexcept;

private:
    // settings의 창구다. 바깥에서 바뀐 값을 먼저 읽어 둔다(읽기 전의 편집은 버려진다).
    Result<SettingsSectionEditing*> Open(config::ConfigContext& settings) noexcept;

    Allocator& allocator_;
    OpenHook open_{};
    UniquePtr<SettingsSectionEditing> editing_;
    // editing_이 고치는 설정이다.
    const config::ConfigContext* settings_ = nullptr;
};

} // namespace rocks::editor
