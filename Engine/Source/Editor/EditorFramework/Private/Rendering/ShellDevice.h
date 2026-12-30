#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Graphics/GraphicsBackendRegistry.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

// 호스트가 고른 backend의 장치를 만든다(Docs/Design/RocksStrata 16.12절). 그 backend의 모듈은
// 호스트가 먼저 올려 등록부(GraphicsBackendRegistry 서비스)에 생성 함수를 넣었다. 까닭은 Error로
// 남긴다.
//
// 오류: 등록부가 없거나 그 backend의 생성 함수가 없으면 NotFound, 그 밖은 장치 만들기의 오류.
Result<UniquePtr<graphics::Device>> CreateShellDevice(Allocator& allocator, ModuleLoader& modules,
                                                      graphics::Backend backend,
                                                      const graphics::DeviceDesc& desc) noexcept;

} // namespace rocks::editor
