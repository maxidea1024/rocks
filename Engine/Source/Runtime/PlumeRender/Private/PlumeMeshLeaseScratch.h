#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 행 자원 묶음을 보내는 동안만 쥐는 메시 lease 작업 칸이다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5절 — 렌더 캐시가 첫 사용 때 복제해 쥔다). AssetRuntime은
// PlumeRender의 private 의존이라 PlumeSceneSubsystem이 이 칸을 UniquePtr로 가진다.
//
// 수명: PlumeSceneSubsystem이 가진다. 스레드: World 게임 스레드 전용이다.
struct PlumeMeshLeaseScratch {
    explicit PlumeMeshLeaseScratch(Allocator& allocator) noexcept : leases(allocator) {
    }

    Array<AssetLease> leases;
};

} // namespace rocks
