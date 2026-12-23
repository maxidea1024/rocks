#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditNotice.h"
#include "TerrainHeightReader.h"
#include "TerrainHeightWriter.h"

#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>

namespace rocks {

struct TerrainRegionClip;

namespace platform {

class FileSystem;

} // namespace platform

// Copy/Paste 상자의 높이 파일이다(Docs/Design/Terrain 8.9.8절 "상자의 파일"). 파일을 복사본으로
// 읽고 복사본을 파일로 쓴다. 둘 다 작업 스레드에서 하고 한 번에 하나다. 패널에 보일 알림도 가진다.
//
// 사용 예:
//   file.StartReading(path, formats.FindHeight(path));
//   ...
//   if (file.FinishReading()) {                       // 프레임마다. 읽은 때 한 번 참이다
//       auto clip = file.MakeClip(box.size);
//       file.EndReading(clip && Keep(Move(clip.Value())));
//   }
//   file.UpdateWriting(true);                          // 프레임마다
//
// 스레드와 수명은 TerrainHeightReader와 TerrainHeightWriter의 것이다.
class TerrainRegionFile final {
public:
    explicit TerrainRegionFile(platform::FileSystem& files) noexcept
        : reader_(files), writer_(files) {
    }

    TerrainRegionFile(const TerrainRegionFile&) = delete;
    TerrainRegionFile& operator=(const TerrainRegionFile&) = delete;

    bool IsReading() const noexcept {
        return reader_.IsReading();
    }
    bool IsBusy() const noexcept {
        return reader_.IsReading() || writer_.IsWriting();
    }

    // path를 읽기 시작한다. IsBusy가 거짓일 때만 부른다. format이 비어 있으면 모르는 형식이라는
    // 알림이 된다. 시작하지 못하면 Error 로그와 알림을 남긴다.
    void StartReading(StringView path, TerrainHeightFormatRef format) noexcept;
    // 읽기가 끝났는지 본다. 이번에 읽었으면 참이고, 그때 EndReading을 불러야 한다. 읽지 못했으면
    // 까닭을 알림으로 남기고 거짓이다.
    bool FinishReading() noexcept;
    // 읽은 파일을 size(cm) 상자의 복사본으로 만든다. 오류는 MakeTerrainRegionClip의 것이다.
    Result<SharedPtr<const TerrainRegionClip>> MakeClip(const Vec3d& size) const noexcept;
    // 읽은 값을 버리고 결과를 알림으로 남긴다. isKept면 복사본으로 삼은 것이다.
    void EndReading(bool isKept) noexcept;
    // 읽던 것을 버리고 마지막 결과의 알림을 지운다. 쓰던 것은 그대로다.
    void Forget() noexcept;

    // clip의 높이를 path에 쓰기 시작한다. IsBusy가 거짓일 때만 부른다. 형식이 쓸 수 없는 것이면
    // 알림만 남긴다. 시작하지 못하면 Error 로그와 알림을 남긴다.
    void StartWriting(StringView path, TerrainHeightFormatRef format,
                      const TerrainRegionClip& clip) noexcept;
    // 쓰기가 끝났는지 본다. 이번에 끝났으면 참이다. 실패는 Error 로그를 남긴다. isShown이 아니면
    // 알림은 남기지 않는다.
    bool UpdateWriting(bool isShown) noexcept;
    // 읽던 것을 버리고, 쓰던 것이 끝나기를 기다린다. 알림은 모두 지운다.
    void Stop() noexcept;

    // 지금 하는 일이나 마지막 결과다. 없으면 비어 있다.
    Optional<TerrainEditNotice> Notice() const noexcept;

private:
    void Note(ui::NoticeKind kind, Text&& message) noexcept;
    void LogWriting() const noexcept;

    TerrainHeightReader reader_;
    TerrainHeightWriter writer_;
    Optional<TerrainEditNotice> notice_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
