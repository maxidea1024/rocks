#pragma once

#include <Core/Result.h>
#include <World/World.h>

namespace sandbox {

// 텍스처 스트리밍 시험 장면을 채운다(`Sandbox --engine --window --showcase texture-streaming` —
// Docs/Design/TextureStreaming 5.9.2절). mip마다 색이 다른 텍스처를 붙인 판들이라, 그림의 색만 보고
// 어느 mip을 읽었는지 안다. 노출은 고정하고 하늘과 bloom은 없다.
//
// whole이면(`--showcase texture-streaming-whole`) 같은 장면을 스트리밍하지 않는 짝 텍스처로 그린다.
// 시험이 견줄 기준이다.
//
// 에셋은 쿠킹 매니페스트의 로직 경로(`/Game/TextureStreaming/...` — TestContent 쿠킹)로 찾는다.
// 판 하나라도 빠지면 시험이 뜻을 잃으므로 실패한다. 게임 스레드에서 populate 중에 부른다.
//
// 오류: AssetManager나 에셋이 없음 NotFound(Error 로그), 스폰의 오류.
rocks::Result<void> PopulateTextureStreaming(rocks::World& world, bool whole) noexcept;

} // namespace sandbox
