#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainEncodedFile.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 높이 파일 형식 하나다(Docs/Design/Terrain 7.9.5절 — UE ILandscapeHeightmapFileFormat).
// TerrainFileFormatRegistry에 등록한다.
//
// 스레드: 작업 스레드에서도 부르므로 상태를 갖지 않는다.
class ROCKS_TERRAINTOOLS_API TerrainHeightFileFormat {
public:
    virtual ~TerrainHeightFileFormat() = default;

    // 파일 고르기 창에 보이는 이름이다(예 "Heightmap .png files").
    virtual Text Description() const noexcept = 0;
    // 점 없는 소문자 확장자들이다(예 "png").
    virtual Span<const StringView> Extensions() const noexcept = 0;

    // path와 함께 읽는 파일들의 경로를 companions에 담는다(먼저 비운다). 읽지 못했거나 아직 없는
    // 파일도 담는다. 그 파일이 생기거나 바뀌면 path를 다시 읽어야 한다. 기본은 없다. 오류: 할당
    // 실패.
    virtual Result<void> Companions(StringView path, Array<String>& companions) const noexcept {
        (void)path;
        companions.Clear();
        return Result<void>::Success();
    }

    // 파일이 가질 수 있는 크기를 sizes에 담는다(먼저 비운다). 파일이 크기를 적어 두면 하나다.
    // Error가 아니면 하나 이상이다.
    virtual TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path,
                                        Array<TerrainFileSize>& sizes) const noexcept = 0;

    // size로 읽은 높이를 heights에 담는다(파일의 첫 행부터, 행 우선, 32768이 높이 0). size는
    // ReadSizes가 준 것이다. Error면 heights는 비어 있다.
    virtual TerrainFileReport ReadHeights(platform::FileSystem& files, StringView path,
                                          const TerrainFileSize& size,
                                          Array<uint16>& heights) const noexcept = 0;

    // 이 형식으로 쓸 수 있는지다. 거짓이면 저장 창에 나오지 않는다.
    virtual bool CanWrite() const noexcept {
        return false;
    }

    // size 크기의 높이(행 우선)를 path에 둘 파일의 byte로 만든다. encoded를 먼저 비운다. 파일은
    // 만지지 않는다. 함께 두는 파일(RAW의 .json)이 있으면 그것이 앞이고 path가 끝이다: 그
    // 순서로 쓴다. size와 heights의 수는 맞아야 한다(계약). 쓸 수 없는 형식은 Unsupported
    // Error다(기본). Error면 encoded는 비어 있다.
    virtual TerrainFileReport EncodeHeights(StringView path, const TerrainFileSize& size,
                                            Span<const uint16> heights,
                                            Array<TerrainEncodedFile>& encoded) const noexcept;
};

} // namespace rocks
