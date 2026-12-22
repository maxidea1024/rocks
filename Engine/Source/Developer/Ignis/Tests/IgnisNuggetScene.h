#pragma once

#include "IgnisExtractFixture.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>

namespace rocks::ignis_extract_test {

// 디스크 너겟 캐시다(임시 프로젝트의 기본 경로 — 끝에 지운다). Reopen은 메모리 계층과 세션 고정을
// 비우고 디스크 항목만 남긴다.
struct NuggetScene {
    explicit NuggetScene(Allocator& sceneAllocator) noexcept
        : allocator(sceneAllocator), project("ignis_surface_nuggets"), settings(sceneAllocator) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) && Reopen();
    }

    bool Reopen() noexcept {
        cache.Reset();
        auto made = UniquePtr<NuggetCache>::TryMake(allocator, allocator,
                                                    platform::PhysicalFileSystem(), clock);
        if (!made) {
            return false;
        }

        cache = Move(made.Value());
        return static_cast<bool>(cache->Open(settings, project.Root()));
    }

    Allocator& allocator;
    asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    NuggetSystemClock clock;
    UniquePtr<NuggetCache> cache;
    bool ready = false;
};

} // namespace rocks::ignis_extract_test
