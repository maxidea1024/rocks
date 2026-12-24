#pragma once

#include "../MeshSettingsServices.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorMesh/SkeletonViewSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 뒤집을 수 있는 보기 옵션이다.
enum class SkeletonViewFlag : uint8 {
    FlattenWhenFiltering,
    HideParentsWhenFiltering,
    ShowBoneIndex
};

// 스켈레톤 보기의 사용자 설정을 읽고 고친다(Docs/Design/MeshEditor 17.2절 MXD40). Skeleton 탭과
// viewport의 메뉴가 함께 쓴다. 설정 서비스가 없는 창(시험·도구)에서는 처음 값만 읽힌다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   if (options.Value().showBoneIndex) { ... }
//   options.Toggle(SkeletonViewFlag::ShowBoneIndex);
class SkeletonViewOptions final {
public:
    // config와 services는 Release까지 산다. 둘 다 없어도 된다.
    SkeletonViewOptions(Allocator& allocator, config::ConfigContext* config,
                        const MeshSettingsServices& services) noexcept
        : allocator_(allocator), config_(config), services_(services) {
    }

    SkeletonViewOptions(const SkeletonViewOptions&) = delete;
    SkeletonViewOptions& operator=(const SkeletonViewOptions&) = delete;

    // 그 뒤에는 처음 값만 읽히고 고칠 수 없다.
    void Release() noexcept;

    // 지금 값이다(설정이 없으면 처음 값).
    SkeletonViewSettings Value() const noexcept;
    bool IsSet(SkeletonViewFlag flag) const noexcept;

    // 고칠 재료가 있는지다. 사용자 층에 쓸 수 있는지는 Toggle이 안다.
    bool CanEdit() const noexcept;
    // flag를 뒤집어 사용자 설정에 저장한다. 실패는 Warning으로 남긴다. 오류: 재료가 없음 NotReady,
    // 설정 창구를 열지 못함, 쓰기의 오류.
    Result<void> Toggle(SkeletonViewFlag flag) noexcept;

private:
    Result<void> Write(SkeletonViewFlag flag, bool value) noexcept;

    Allocator& allocator_;
    config::ConfigContext* config_ = nullptr;
    MeshSettingsServices services_{};
};

} // namespace rocks::editor
