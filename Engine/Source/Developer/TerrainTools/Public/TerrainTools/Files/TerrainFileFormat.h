#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 지형 파일 형식에서 값의 타입과 상관없는 부분이다(Docs/Design/Terrain 7.9.5절). 이름, 확장자,
// 크기를 답한다. 형식은 이것이 아니라 TerrainSampleFormat을 상속한다.
//
// 스레드: 작업 스레드에서도 부르므로 상태를 갖지 않는다.
class ROCKS_TERRAINTOOLS_API TerrainFileFormat {
public:
    virtual ~TerrainFileFormat();

    // 파일 고르기 창에 보이는 이름이다(예 "Heightmap .png files").
    virtual Text Description() const noexcept = 0;

    // 점 없는 소문자 확장자들이다(예 "png").
    virtual Span<const StringView> Extensions() const noexcept = 0;

    // path와 함께 읽는 파일들의 경로를 companions에 담는다(먼저 비운다). 읽지 못했거나 아직 없는
    // 파일도 담는다. 그 파일이 생기거나 바뀌면 path를 다시 읽어야 한다. 기본은 없다. 오류: 할당
    // 실패.
    virtual Result<void> Companions(StringView path, Array<String>& companions) const noexcept;

    // 파일이 가질 수 있는 크기를 sizes에 담는다(먼저 비운다). 파일이 크기를 적어 두면 하나다.
    // Error가 아니면 하나 이상이다.
    virtual TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path,
                                        Array<TerrainFileSize>& sizes) const noexcept = 0;

    // 이 형식으로 쓸 수 있는지다. 거짓이면 저장 창에 나오지 않는다.
    virtual bool CanWrite() const noexcept {
        return false;
    }

protected:
    TerrainFileFormat() noexcept = default;
    TerrainFileFormat(const TerrainFileFormat&) noexcept = default;
    TerrainFileFormat& operator=(const TerrainFileFormat&) noexcept = default;
};

} // namespace rocks
