#pragma once

#include "LightBakeSessionFixture.h"

#include <Base/Compiler.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>

// 굽는 중의 미리보기를 받는 World의 시험 지원이다(Docs/Design/Ignis 14.20.7절, 공개 헤더가 아니다).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::light_bake_preview_test {

using namespace rocks::light_bake_session_test;

// 조명 등록부를 가진 SessionScene이다. 렌더 장면은 없으므로 화면에 켜졌는지(Display)는 시험이
// 적는다.
struct PreviewScene : SessionScene {
    explicit PreviewScene(const char* tag) noexcept : SessionScene(tag, Subsystems()) {
        ready = ready && Registry() != nullptr;
    }

    static Span<const WorldSubsystemType> Subsystems() noexcept {
        static const WorldSubsystemType Types[] = {LevelLightingRegistry::Type()};
        return Span<const WorldSubsystemType>(Types);
    }

    LevelLightingRegistry* Registry() noexcept {
        return GetWorld().GetSubsystem<LevelLightingRegistry>();
    }

    LightmapPreview* Preview() noexcept {
        return Registry()->Preview();
    }

    // 렌더 장면처럼 상태를 적는다.
    void NoteShown(uint32 blockedEntries = 0, ErrorCode error = ErrorCode::None) noexcept {
        LightmapPreviewDisplay display;
        display.isShown = error == ErrorCode::None;
        display.blockedEntries = blockedEntries;
        display.error = error;
        Preview()->NoteDisplay(display);
    }

    // 중간 결과에 있는 미리보기 폴더의 수다.
    usize PreviewFolderCount() noexcept {
        auto root = TryFormat(env.allocator, "{}/Ignis/{}", project.layout.IntermediateDirectory(),
                              FixedId(MainLevelId).value);
        CHECK(root);
        usize count = 0;
        for (const String& revision : FoldersIn(root.Value().View())) {
            auto out = TryFormat(env.allocator, "{}/{}/out", root.Value().View(), revision.View());
            CHECK(out);
            for (const String& name : FoldersIn(out.Value().View())) {
                count += name.View() == ignis::BakePreviewFolderName ? 1u : 0u;
            }
        }

        return count;
    }

    Array<String> FoldersIn(StringView path) noexcept {
        Array<String> names(env.allocator);
        bool exists = false;
        CHECK(ListDirectoryFolders(platform::PhysicalFileSystem(), path, names, exists));
        return names;
    }

    // FinishPreview가 받은 판의 수다.
    usize FinishedPublishes() noexcept {
        usize count = 0;
        Registry()->ForEachPreviewPublish(
            [&](PublishedLightingState, uint64) noexcept { ++count; });
        return count;
    }
};

} // namespace rocks::light_bake_preview_test

#endif
