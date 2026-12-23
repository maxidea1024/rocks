#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Task/WorkerScheduler.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

struct TerrainExportFiles;

// 높이와 weight 파일을 작업 스레드에서 쓴다(Docs/Design/Terrain 8.9.8절, 8.10.6절). 압축하고 쓰는
// 동안 편집기가 멈추지 않는다. 한 번에 한 묶음이고, 시작한 쓰기는 버리지 않는다.
//
// 사용 예:
//   TerrainFileWriter writer(platform::PhysicalFileSystem());
//   if (auto started = writer.Start(path, formats.FindHeight(path), Move(image)); !started) { ... }
//   ...
//   if (writer.Update()) {                        // 프레임마다
//       if (writer.Report().IsError()) { panel.ShowError(writer.Report().message); }
//   }
//
// 스레드: 모든 함수는 만든 스레드에서 부른다. files는 이 객체보다 오래 살고 여러 스레드가 함께 써도
// 되어야 한다. 부서질 때 쓰고 있던 파일이 끝나기를 기다린다.
class TerrainFileWriter final {
public:
    explicit TerrainFileWriter(platform::FileSystem& files) noexcept;
    ~TerrainFileWriter();

    TerrainFileWriter(const TerrainFileWriter&) = delete;
    TerrainFileWriter& operator=(const TerrainFileWriter&) = delete;

    // files를 차례로 쓰기 시작한다. 하나를 쓰지 못해도 나머지는 쓰고, 쓰지 못한 파일마다 Error
    // 로그를 남긴다. 형식은 다 쓰면 놓는다. 오류:
    // 빈 files는 InvalidArgument, 나머지는 아래와 같다.
    Result<void> Start(TerrainExportFiles&& files) noexcept;
    // 높이 한 장을 path에 쓰기 시작한다. format은 다 쓰면 놓는다. 결과는 TerrainHeightFile::Write의
    // 것이다. 오류: 쓰는 중이면 Busy, 할당 실패 OutOfMemory, 작업 스레드를 만들지 못하면 그 오류.
    // 실패하면 쓰는 것도 결과도 없다.
    Result<void> Start(StringView path, TerrainHeightFormatRef format,
                       TerrainHeightImage&& image) noexcept;

    bool IsWriting() const noexcept {
        return task_.IsValid();
    }

    // 끝난 쓰기를 결과로 옮긴다. 이번에 끝났으면 참이다.
    bool Update() noexcept;
    // 쓰던 것이 끝나기를 기다린다. 이번에 끝났으면 참이고, 쓰던 것이 없으면 거짓이다.
    bool Finish() noexcept;

    // 마지막으로 끝난 쓰기의 결과다: 처음 실패한 파일의 것이고, 모두 썼으면 처음 주의가 있는 파일의
    // 것이다. 쓰는 중에는 부르지 않는다(계약). 쓴 적이 없으면 Success다.
    const TerrainFileReport& Report() const noexcept;
    // Report의 파일의 경로다. 쓰는 중이거나 모두 잘 썼으면 첫 파일이다. 쓴 적이 없으면 비어 있다.
    StringView Path() const noexcept;
    // 쓰거나 쓴 파일의 수다.
    usize Count() const noexcept;

private:
    struct Writing;

    Result<void> StartScheduler() noexcept;

    platform::FileSystem& files_;
    // 쓰는 동안은 작업 스레드만 내용을 쓴다. 경로는 시작 전에 정해지고 바뀌지 않는다.
    SharedPtr<Writing> writing_;
    TerrainFileReport none_;
    WorkerTaskHandle task_;
    // 처음 쓸 때 켠다.
    WorkerScheduler scheduler_;
    bool isStarted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
