#pragma once

#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../../PoseRetargetTools/Tests/ClipRetargetBatchScene.h"

#include <Animation/ClipSource.h>
#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_test {

// clip-retarget을 디스크 프로젝트에서 부른다. 에셋은 ClipRetargetBatchScene으로 만든다. 새 에셋의
// 이름은 뒤에 _Dwarf가 붙는다.
//
//   ClipRetargetBatchScene content("clip-command-make");
//   (void)content.AddClip("Walk");
//   ClipRetargetCommandScene scene("clip-command-make-disk", content);
//   REQUIRE(scene.ready);
//   CHECK(scene.Run({"/Game/Anims/Walk"}) == 0);
class ClipRetargetCommandScene {
public:
    // content를 이 엔진이 저장한 파일로 놓는다.
    ClipRetargetCommandScene(const char* tag,
                             clip_retarget_test::ClipRetargetBatchScene& content) noexcept;

    // 꼭 있어야 하는 인수와 --suffix, --project를 더해 부른다. 실행 오류면 -1이다.
    int32 Run(std::initializer_list<StringView> given) noexcept;

    // given만으로 부른다.
    int32 RunOnly(Span<const StringView> given) noexcept;

    // 쓰기 잠금을 session에 잡는다. session은 context로 만든 것이다.
    bool Hold(commandlet_host::EditSession& session) noexcept;

    // path의 클립에 있는 본 트랙의 수다. 읽지 못하면 시험이 실패하고 0이다.
    usize TrackCount(StringView path) noexcept;

    // path의 클립의 첫 키에서 bone의 위치다. 트랙이 없으면 시험이 실패한다.
    Vec3 FirstTranslation(StringView path, StringView bone) noexcept;

    bool IsSaying(StringView text) noexcept;
    bool IsFailingWith(StringView text) noexcept;

    // Content에서 잰 파일이 있는지다.
    bool Has(StringView file) noexcept;

    SystemAllocator allocator;
    CommandScene project;
    Captured captured;
    commandlet_host::AssetCommandContext context;
    bool ready = false;

private:
    // path의 클립을 읽어 use(본 트랙, 그 이름이 든 pool)를 부른다.
    template <typename Use>
    void ReadClip(StringView path, Use use) noexcept;
};

} // namespace rocks::commandlet_test
