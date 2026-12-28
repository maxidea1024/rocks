#pragma once

#include "ClipRetargetBatchScene.h"

#include <AssetDatabase/Tests/MemoryFileSystem.h>

#include <Animation/AnimationClip.h>
#include <Animation/ClipSource.h>
#include <AssetDatabase/AssetService.h>
#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <PoseRetargetTools/ClipRetargetContext.h>
#include <Task/WorkerScheduler.h>

namespace rocks::clip_retarget_test {

// 메모리에 놓은 프로젝트와 그 에셋 서비스다. 실패는 ready가 거짓이 된다.
//
//   ClipRetargetProject project(scene);
//   REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), memory, plan));
//   REQUIRE(RunClipRetarget(project.Context(), plan, memory));
//   project.Reopen();                        // 파일에 남은 것을 본다
//   project.Read("/Game/Anims/Walk_Dwarf", [&](const AnimationClip& clip) noexcept { ... });
class ClipRetargetProject {
public:
    // 서비스가 memory로 할당한다. 비우면 scene의 것이다.
    explicit ClipRetargetProject(ClipRetargetBatchScene& scene,
                                 Allocator* memory = nullptr) noexcept;

    // 서비스를 버리고 파일에서 다시 연다.
    void Reopen() noexcept;

    // count가 0이면 부른 스레드에서 돈다.
    bool StartWorkers(uint32 count) noexcept;

    ClipRetargetContext Context() noexcept;

    // 색인에서 path의 에셋을 찾는다. 없으면 null이다.
    AssetId IdOf(StringView path) noexcept;
    // Content의 .rasset 파일의 수다.
    usize AssetCount() const noexcept;

    // path의 패키지를 열고 대표 에셋을 준다. 없으면 빈 handle이다.
    ObjectHandle Open(StringView path) noexcept;

    template <class T>
    T* Asset(StringView path) noexcept {
        const ObjectHandle asset = Open(path);
        return asset.IsNull() ? nullptr
                              : asset_test::Pointer<T>(service->Packages().Registry(), asset);
    }

    // path의 클립의 본 트랙이다. 읽지 못하면 비어 있고 ready가 거짓이다.
    ClipSource Tracks(StringView path) noexcept;

    ClipRetargetBatchScene& scene;
    Allocator& memory;
    asset_database_test::MemoryFileSystem files;
    WorkerScheduler scheduler;
    UniquePtr<AssetService> service;
    // 편집기처럼 엔진 폴더를 지키는지다. 바꾼 뒤에 Reopen한다.
    bool protectsEngine = false;
    bool ready = false;

private:
    uint32 openCount_ = 0;
};

} // namespace rocks::clip_retarget_test
