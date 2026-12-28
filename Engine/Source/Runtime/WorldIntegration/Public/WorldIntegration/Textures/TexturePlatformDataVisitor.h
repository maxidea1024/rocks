#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>

namespace rocks {

struct TexturePlatformData;

// 쿠킹 데이터 방문 함수다. data는 방문하는 동안만 유효하고, bulk는 reader(readerContext, ref)로
// 읽는다.
using TexturePlatformDataVisitor = void (*)(void* context, const TexturePlatformData& data,
                                            PlatformBulkReader reader,
                                            void* readerContext) noexcept;

// lease가 가리키는 텍스처의 쿠킹 데이터를 열어 visit을 한 번 부른다. 모든 mip을 CPU에서 읽는
// 도구와 self-test가 쓴다. 그리는 텍스처는 TextureRenderCache가 올린다.
//
// sidecar에 있는 mip은 visit 전에 모두 읽으며, 그동안 부른 스레드를 막는다
// (StreamedBulk::ReadBlocking). 읽지 못한 mip은 reader가 그 오류를 준다. 선택 mip은 읽지 않으므로
// reader가 실패한다.
//
//   auto visited = VisitTexturePlatformData(allocator, manager, lease, &CopyMips, &copy);
//
// 스레드: AssetManager를 소유한 게임 lane에서, AssetManager::With 밖에서 부른다.
// 오류: lease가 비었으면 InvalidArgument, 객체 접근 오류, 할당 실패. 이때는 visit을 부르지 않는다.
ROCKS_WORLDINTEGRATION_API Result<void>
VisitTexturePlatformData(Allocator& allocator, AssetManager& manager, const AssetLease& lease,
                         TexturePlatformDataVisitor visit, void* context) noexcept;

} // namespace rocks
