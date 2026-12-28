#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditNotice.h"
#include "TerrainFileWriter.h"
#include "TerrainHeightReader.h"
#include "TerrainTransferSelection.h"
#include "TerrainWeightReader.h"

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class TerrainFileFormatRegistry;
struct TerrainExportFiles;
struct TerrainFileReport;
struct TerrainRegionClip;
struct TerrainRegionExport;

namespace platform {

class FileSystem;

} // namespace platform

// Copy/Paste 상자의 높이와 weight 파일이다(Docs/Design/Terrain 8.9.8절 "상자의 파일", 8.10.6절
// TN8e4). 파일들을 복사본으로 읽고 복사본을 파일들로 쓴다. 둘 다 작업 스레드에서 하고 한 번에
// 하나다. 패널에 보일 알림도 가진다.
//
// 사용 예:
//   file.StartReading(Move(selection));               // 높이 파일과 칠 layer마다의 파일
//   ...
//   if (file.FinishReading()) {                       // 프레임마다. 읽은 때 한 번 참이다
//       auto clip = file.MakeClip(box.size);
//       file.EndReading(clip && Keep(Move(clip.Value())));
//   }
//   file.UpdateWriting(true);                          // 프레임마다
//
// 스레드와 수명은 TerrainHeightReader, TerrainWeightReader, TerrainFileWriter의 것이다. formats도
// 이 객체보다 오래 산다.
class TerrainRegionFile final {
public:
    TerrainRegionFile(platform::FileSystem& files,
                      const TerrainFileFormatRegistry& formats) noexcept
        : formats_(formats), heights_(files), weights_(files), writer_(files) {
    }

    TerrainRegionFile(const TerrainRegionFile&) = delete;
    TerrainRegionFile& operator=(const TerrainRegionFile&) = delete;

    bool IsReading() const noexcept {
        return heights_.IsReading() || weights_.IsLoading();
    }
    bool IsBusy() const noexcept {
        return IsReading() || writer_.IsWriting();
    }

    // wanted의 높이를 읽고, 그 크기로 칠 layer마다의 weight를 읽기 시작한다. IsBusy가 거짓이고
    // wanted에 높이 파일과 layer마다의 파일이 있을 때만 부른다. 모르는 형식은 읽지 못한 까닭이
    // 된다. 시작하지 못하면 Error 로그와 알림을 남긴다.
    void StartReading(TerrainTransferSelection&& wanted) noexcept;
    // 읽기가 끝났는지 본다. 이번에 모두 읽었으면 참이고, 그때 EndReading을 불러야 한다. 하나라도
    // 읽지 못했거나 weight의 크기가 높이와 다르면 처음 것의 까닭을 알림으로 남기고 거짓이다.
    bool FinishReading() noexcept;
    // 읽은 파일을 size(cm) 상자의 복사본으로 만든다. 오류는 MakeTerrainRegionClip의 것이다.
    Result<SharedPtr<const TerrainRegionClip>> MakeClip(const Vec3d& size) const noexcept;
    // 읽은 값을 버리고 결과를 알림으로 남긴다. isKept면 복사본으로 삼은 것이다.
    void EndReading(bool isKept) noexcept;
    // 읽던 것을 버리고 마지막 결과의 알림을 지운다. 쓰던 것은 그대로다.
    void Forget() noexcept;
    // 마지막 결과의 알림만 지운다.
    void ForgetNotice() noexcept {
        notice_ = {};
    }

    // clip에서 wanted의 것을 저마다의 파일에 쓰기 시작한다. IsBusy가 거짓일 때만 부른다. 쓸 수 없는
    // 형식이나 겹치는 파일이 있으면 알림만 남기고 하나도 쓰지 않는다. 시작하지 못하면 Error 로그와
    // 알림을 남긴다.
    void StartWriting(const TerrainRegionExport& wanted, const TerrainRegionClip& clip) noexcept;
    // 두 칠 layer가 같은 layer info를 써서 읽지 않았다고 알린다.
    void RefuseSharedLayerInfo() noexcept;
    // 묻는 동안 복사본이 바뀌어 쓰지 않았다고 알린다.
    void RefuseChangedClip() noexcept;
    // 쓰기가 끝났는지 본다. 이번에 끝났으면 참이다. 실패는 Error 로그를 남긴다. isShown이 아니면
    // 알림은 남기지 않는다.
    bool UpdateWriting(bool isShown) noexcept;
    // 읽던 것을 버리고, 쓰던 것이 끝나기를 기다린다. 알림은 모두 지운다.
    void Stop() noexcept;

    // 지금 하는 일이나 마지막 결과다. 없으면 비어 있다.
    Optional<TerrainEditNotice> Notice() const noexcept;

private:
    void Note(ui::NoticeKind kind, Text&& message) noexcept;
    // 읽은 값과 읽던 것을 버린다.
    void DropReading() noexcept;
    void FailReading(Text&& reason) noexcept;
    // 높이를 다 읽었다. 칠 layer가 있으면 읽기 시작하고 거짓이다.
    bool TakeHeights() noexcept;
    // 칠 layer를 모두 읽었는지 본다. 아니면 까닭을 남긴다.
    bool CheckWeights() noexcept;
    // 읽은 파일들의 첫 주의다. 없으면 빈 글이다.
    Text ReadingWarning() const noexcept;
    // 파일마다의 경로와 형식을 files에 담는다.
    Result<void> ListFiles(const TerrainRegionExport& wanted,
                           TerrainExportFiles& files) const noexcept;

    const TerrainFileFormatRegistry& formats_;
    TerrainHeightReader heights_;
    TerrainWeightReader weights_;
    // 읽고 있거나 읽은 것이다. 읽지 않으면 비어 있다.
    TerrainTransferSelection wanted_;
    TerrainFileWriter writer_;
    Optional<TerrainEditNotice> notice_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
