#pragma once

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetRecord.h>
#include <Core/Text/String.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/File.h>

// 메시·물리 쿠킹 처리기 시험이 함께 쓰는 너겟 캐시다(임시 프로젝트의 Intermediate/AssetNuggets —
// 정적 메시·스킨 메시·physics asset 쿠킹 시험).
//
// 사용 예:
//   NuggetScene nuggets(allocator, "static-mesh-cook-nuggets");
//   REQUIRE(nuggets.ready);
//   REQUIRE(scene.Cook(processor, out, nuggets.cache.Get()));
namespace rocks::test::mesh_cook_nugget_test {

struct NuggetScene {
    NuggetScene(Allocator& sceneAllocator, const char* tag) noexcept
        : allocator(sceneAllocator), project(tag), settings(sceneAllocator), root(sceneAllocator) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) &&
                static_cast<bool>(ResolveNuggetLocalPath(settings, project.Root(), root)) &&
                Reopen();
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

    // key 항목을 values로 바꿔 쓴다(지우고 새 캐시로 bucket에 Put — 같은 키 다른 값의 적중).
    bool Replace(const ContentHash& key, AssetId member, Array<NuggetValue>& values,
                 StringView bucket = NuggetBucketMesh) noexcept {
        char hex[ContentHash::HexBytes + 1];
        key.ToHex(hex);
        String path(allocator);
        if (!path.TryAppend(root.View()) || !path.TryAppend("/") ||
            !path.TryAppend(StringView(hex, 2)) || !path.TryAppend("/") ||
            !path.TryAppend(StringView(hex, ContentHash::HexBytes)) || !path.TryAppend(".rnug") ||
            !platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()) ||
            !Reopen()) {
            return false;
        }

        NuggetCachePut put;
        put.bucket = bucket;
        put.key = key;
        put.values = values.View();
        const AssetId members[1] = {member};
        const NuggetCachePutResult stored = cache->PutScc(Span<const AssetId>(members), put);
        return stored.status == NuggetStatus::Stored && Reopen();
    }

    Allocator& allocator;
    rocks::asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    String root;
    NuggetSystemClock clock;
    UniquePtr<NuggetCache> cache;
    bool ready = false;
};

} // namespace rocks::test::mesh_cook_nugget_test
