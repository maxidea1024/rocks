#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Ignis/BakedLightmapAtlas.h>
#include <Ignis/BakedLightmapEntry.h>

namespace rocks {

struct BakedLightmapImages;
struct BakeExtractResult;

namespace ignis {

struct BakeResultFile;

} // namespace ignis

} // namespace rocks

namespace rocks::bake_session {

// 게시하지 않고 결과를 폴더에 쓴다(Docs/Design/Ignis 14.16.4절 — bake-lighting --out-only). 두
// 컴퓨터의 결과를 견주거나 다른 도구로 볼 때 쓴다.
//
//   <폴더>/result.rigr
//   <폴더>/volume.rigv   볼륨 라이트맵이 있을 때만
//   <폴더>/Atlas<번호>_<HighQuality|LowQuality|SkyOcclusion|StaticShadow>.bin   mip 사슬의 byte
//   <폴더>/lightmaps.json   atlas·할당·광원의 값. 마지막에 쓴다
class BakeOutputWriter {
public:
    BakeOutputWriter() noexcept;

    // 폴더를 만들고 전의 lightmaps.json과 volume.rigv를 지운다. 실패: OutOfMemory, IO 오류.
    Result<void> Open(StringView directory) noexcept;

    // 실패: OutOfMemory, IO 오류.
    Result<void> AddAtlas(const BakedLightmapImages& images) noexcept;

    // result.rigr, volume.rigv, lightmaps.json을 쓴다. bakedDirectory는 worker의 결과 폴더이고
    // volume.rigv를 거기서 가져온다. extracted가 Disabled면 lightmaps.json만 쓰고 나머지 인자는
    // 보지 않는다. 실패: OutOfMemory, IO 오류, CorruptData(volume.rigv가 결과와 맞지 않음).
    Result<void> Finish(const BakeExtractResult& extracted, const ignis::BakeResultFile& result,
                        StringView bakedDirectory, Span<const BakedLightmapAtlas> atlases,
                        Span<const BakedLightmapEntry> entries) noexcept;

private:
    Result<void> CopyVolume(const ContentHash& hash, StringView bakedDirectory) noexcept;
    Result<void> Write(StringView name, Span<const uint8> bytes) noexcept;

    String directory_;
};

} // namespace rocks::bake_session
