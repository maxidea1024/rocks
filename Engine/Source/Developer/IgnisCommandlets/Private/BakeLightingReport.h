#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Ignis/LightBakeOutcome.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::commandlet_host {

// 끝난 굽기를 줄로 쓴다(Docs/Design/Ignis 14.16.5절). 진단·저장 실패·다시 구워야 하는 Level은
// 표준 오류에, Level마다의 통계와 마지막 요약은 results에 쓴다.
//
//   bake-lighting: IGN013 warning: Wall (Mesh): 12 lightmap texels ...
//   /Game/Maps/CornellBox: 8 objects, 1 atlases (largest 512x512, 83.1% used), 0 of 9216 texels
//   invalid
//   volume lightmap: 884 bricks, 120 samples invalid, 3 buried and 40 redundant bricks removed
//   bake-lighting: succeeded in 12.3 s (scene 1.0 s, bake 10.2 s, save 1.1 s)
struct ROCKS_IGNISCOMMANDLETS_API BakeLightingReport {
    Allocator& allocator;
    CommandletOutput& output;
    CommandletStream results = CommandletStream::Output;
    // 진단의 물체와 에셋을 이름으로 바꾸는 데 쓴다.
    World& world;
    const AssetIndex& index;

    // 오류: 출력 실패, OutOfMemory.
    Result<void> Write(const LightBakeOutcome& outcome) noexcept;

private:
    Result<void> WriteDiagnostic(const BakeDiagnostic& diagnostic) noexcept;
    Result<void> WriteStatistics(const LightBakeLevelStatistics& level) noexcept;
    // 볼륨 라이트맵이 없으면 쓰지 않는다.
    Result<void> WriteVolume(const LightBakeVolumeStatistics& volume) noexcept;
    Result<void> WriteSummary(const LightBakeOutcome& outcome) noexcept;
    // 에셋의 논리 경로다. 색인에 없으면 id다.
    Result<void> AppendAsset(StringBuilderBase& line, AssetId asset) noexcept;
    // Actor의 이름이다. 이름이 없거나 World에 없으면 entity다. 컴포넌트면 괄호 안에 경로를 더한다.
    Result<void> AppendObject(StringBuilderBase& line, const EntityRef& object) noexcept;
};

} // namespace rocks::commandlet_host
