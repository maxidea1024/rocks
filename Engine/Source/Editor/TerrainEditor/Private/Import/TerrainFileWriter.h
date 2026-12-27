#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

template <class TSample>
struct TerrainSampleExport;
struct TerrainExportFiles;

// 높이와 weight 파일을 작업 스레드에서 쓴다(Docs/Design/Terrain 8.9.8절, 8.10.6절, 9.8.6절).
// 압축하고 쓰는 동안 편집기가 멈추지 않는다. 한 번에 한 묶음이고, 시작한 쓰기는 버리지 않는다.
//
// 사용 예(값을 모두 읽어 둔 파일들):
//   TerrainFileWriter writer(platform::PhysicalFileSystem());
//   if (auto started = writer.Start(path, formats.FindHeight(path), Move(image)); !started) { ... }
//   ...
//   if (writer.Update()) {                        // 프레임마다
//       if (writer.Report().IsError()) { panel.ShowError(writer.Report().message); }
//   }
//
// 사용 예(하나씩 읽어 가며 쓰기):
//   auto begun = writer.Begin(tiles.Size(), firstPath);
//   for (...) { ... 한 장을 읽는다 ... added = writer.Add(Move(file)); }   // 많이 쌓이면 기다린다
//   added ? writer.End() : writer.Abandon();
//
// 스레드: 모든 함수는 만든 스레드에서 부른다. files는 이 객체보다 오래 살고 여러 스레드가 함께 써도
// 되어야 한다. 부서질 때 쓰고 있던 파일이 끝나기를 기다린다.
class TerrainFileWriter final {
public:
    // 아직 쓰지 않은 그림을 이만큼까지 쌓아 둔다. 한 변 8192의 높이와 weight 둘이 든다.
    static constexpr usize DefaultMaxHeldBytes = usize{256} * 1024 * 1024;

    explicit TerrainFileWriter(platform::FileSystem& files,
                               usize maxHeldBytes = DefaultMaxHeldBytes) noexcept;
    ~TerrainFileWriter();

    TerrainFileWriter(const TerrainFileWriter&) = delete;
    TerrainFileWriter& operator=(const TerrainFileWriter&) = delete;

    // files를 차례로 쓰기 시작한다. 하나를 쓰지 못해도 나머지는 쓰고, 쓰지 못한 파일마다 Error
    // 로그를 남긴다. 형식은 다 쓰면 놓는다. 그림이 상한보다 많이 쌓이면 앞의 것을 쓸 때까지
    // 기다린다. 오류: 빈 files는 InvalidArgument, 나머지는 Begin과 Add의 것이다.
    Result<void> Start(TerrainExportFiles&& files) noexcept;
    // 높이 한 장을 path에 쓰기 시작한다. format은 다 쓰면 놓는다. 결과는 TerrainHeightFile::Write의
    // 것이다. 오류는 위와 같다. 실패하면 쓰는 것도 결과도 없다.
    Result<void> Start(StringView path, TerrainHeightFormatRef format,
                       TerrainHeightImage&& image) noexcept;

    // count개를 하나씩 더하는 묶음을 연다. firstPath는 Path()가 쓰는 동안 돌려줄 이름이다. 오류:
    // 쓰는 중이면 Busy, count가 0이면 InvalidArgument, 할당 실패 OutOfMemory, 작업 스레드를 만들지
    // 못하면 그 오류. 실패하면 앞 묶음의 결과도 없다(Busy는 앞의 것에 닿지 않는다).
    Result<void> Begin(usize count, StringView firstPath) noexcept;
    // 파일 하나를 더한다. 더한 차례로 쓴다. 쌓인 그림이 상한을 넘으면 앞의 것을 쓸 때까지
    // 기다린다. 상한보다 큰 그림도 혼자면 받는다. Begin과 End 사이에 부른다(계약). 오류: 할당 실패
    // OutOfMemory.
    Result<void> Add(TerrainSampleExport<uint16>&& file) noexcept;
    Result<void> Add(TerrainSampleExport<uint8>&& file) noexcept;
    // 모두 더했다. 남은 쓰기는 작업 스레드가 끝낸다. note는 path 파일의 주의이고, 쓴 파일에 실패도
    // 주의도 없을 때 결과가 된다.
    void End(TerrainFileReport&& note = {}, StringView path = {}) noexcept;
    // 더 더하지 못하게 되었다. 더한 것을 다 쓸 때까지 기다리고 결과를 버린다. 이미 쓴 파일은
    // 남는다.
    void Abandon() noexcept;

    platform::FileSystem& Files() const noexcept {
        return files_;
    }

    // Begin부터, 끝난 쓰기를 Update나 Finish가 결과로 옮길 때까지다.
    bool IsWriting() const noexcept {
        return isActive_;
    }

    // 아직 다 쓰지 않은 그림의 크기다(마지막으로 살펴본 때의 값).
    usize HeldBytes() const noexcept {
        return heldBytes_;
    }

    // 끝난 쓰기를 결과로 옮긴다. 묶음이 이번에 끝났으면 참이다.
    bool Update() noexcept;
    // 쓰던 것이 끝나기를 기다린다. 이번에 끝났으면 참이고, 쓰던 것이 없으면 거짓이다. Begin과 End
    // 사이에는 부르지 않는다(계약).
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

    // 작업 스레드에 맡긴 파일 하나다.
    struct Pending {
        WorkerTaskHandle task;
        usize bytes = 0;
    };

    // 이보다 많이 맡기지 않는다(WorkerSchedulerConfig::maxInFlight보다 작다).
    static constexpr usize MaxPending = 128;

    Result<void> StartScheduler() noexcept;
    template <class TSample>
    Result<void> AddFile(TerrainSampleExport<TSample>&& file) noexcept;
    // 앞에서부터 끝난 것을 뺀다.
    void DropWritten() noexcept;
    // 다 썼다. End의 주의를 결과에 합친다.
    void Close() noexcept;
    // 가장 앞의 것이 끝나기를 기다렸다가 뺀다.
    void WaitForFirst() noexcept;
    void DropFirst() noexcept;

    platform::FileSystem& files_;
    const usize maxHeldBytes_;
    // 쓰는 동안 결과는 작업 스레드만 쓴다. 첫 경로와 수는 시작 전에 정해지고 바뀌지 않는다.
    SharedPtr<Writing> writing_;
    TerrainFileReport none_;
    // 더한 차례다.
    Array<Pending> pending_{TerrainAllocator()};
    usize heldBytes_ = 0;
    // 처음 쓸 때 켠다.
    WorkerScheduler scheduler_;
    bool isStarted_ = false;
    bool isActive_ = false;
    // Begin과 End 사이다.
    bool isOpen_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
