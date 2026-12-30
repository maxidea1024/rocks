#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMaterialLog.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <EditorMaterial/MaterialPlatformStatsSettings.h>
#include <MaterialSchema/MaterialQualityLevel.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

struct MaterialPlatform;

// 머티리얼 편집기 창들이 나눠 쓰는 Platform Stats의 고른 형식과 품질이다(Docs/Design/MaterialEditor
// 14.6절 MED99). 설정 문맥이 붙지 않은 동안(시험·셸 밖)은 자기 값을 쓴다. 바뀌면 Revision이
// 달라지고 창은 프레임마다 그것을 본다.
//
// 사용 예:
//   (void)choice.Attach(*args.preview.settings, platform::PhysicalFileSystem());
//   (void)choice.Show(platform, true);
//   if (choice.IsShown(platform)) { ... }
//
// 스레드: UI 스레드 전용이다.
class MaterialPlatformChoice final {
public:
    explicit MaterialPlatformChoice(Allocator& allocator) noexcept
        : allocator_(allocator), own_(allocator), trial_(allocator) {
    }

    MaterialPlatformChoice(const MaterialPlatformChoice&) = delete;
    MaterialPlatformChoice& operator=(const MaterialPlatformChoice&) = delete;

    // 이 컴퓨터에서 컴파일할 수 없는 형식은 늘 거짓이다.
    bool IsShown(const MaterialPlatform& platform) const noexcept;
    // 이미 그러면 무동작이다. 붙었으면 사용자 층에 저장한다. 오류(로그에 남는다): 컴파일할 수 없는
    // 형식 Unsupported, 할당 실패, UserSettingsWriter::Write의 오류.
    Result<void> Show(const MaterialPlatform& platform, bool isShown) noexcept;

    // quality는 MaterialPlatformQualities의 것이다(아니면 거짓).
    bool IsShown(material::MaterialQualityLevel quality) const noexcept;
    // 오류: 다른 품질 InvalidArgument, 나머지는 위와 같다.
    Result<void> Show(material::MaterialQualityLevel quality, bool isShown) noexcept;

    MaterialDerivedInstanceStats DerivedInstances() const noexcept {
        return Values().derivedInstances;
    }
    // 오류: 없는 값 InvalidArgument, 나머지는 위와 같다.
    Result<void> SetDerivedInstances(MaterialDerivedInstanceStats value) noexcept;

    // 고른 것이 바뀔 때마다 커진다(처음 1).
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다(할당에 실패하면 처음 값이고 Warning이다).
    void Detach() noexcept;

    // 처음 값으로 바꾸고, EndTrial까지 고른 것을 저장하지 않는다(self-test). EndTrial은 앞의 값으로
    // 돌아간다.
    void BeginTrial() noexcept;
    void EndTrial() noexcept;

private:
    const MaterialPlatformStatsSettings& Values() const noexcept {
        if (isTrial_) {
            return trial_;
        }

        return attached_ != nullptr ? *attached_ : own_;
    }

    // 저장하지 않는 동안 바꿀 값이다.
    MaterialPlatformStatsSettings& Unsaved() noexcept {
        return isTrial_ ? trial_ : own_;
    }

    bool IsSaved() const noexcept {
        return writer_.IsAttached() && !isTrial_;
    }

    Allocator& allocator_;
    // 붙지 않은 동안의 값이다.
    MaterialPlatformStatsSettings own_;
    UserSettingsWriter writer_{LogEditorMaterial, "material platform stats"};
    const MaterialPlatformStatsSettings* attached_ = nullptr;
    MaterialPlatformStatsSettings trial_;
    bool isTrial_ = false;
    uint64 revision_ = 1;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
