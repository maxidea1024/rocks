#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainHeightReading.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Task/WorkerScheduler.h>
#include <TerrainTools/Files/TerrainHeightFormatRef.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 높이 파일을 작업 스레드에서 읽는다(Docs/Design/Terrain 7.9.5절). 큰 파일을 읽는 동안 편집기가
// 멈추지 않는다. 한 번에 하나이고, 새로 읽기 시작하면 앞의 것은 버린다.
//
// 사용 예:
//   TerrainHeightReader reader(platform::PhysicalFileSystem());
//   if (auto started = reader.Start(path, flipY, formats.FindHeight(path)); !started) { ... }
//   ...
//   if (reader.Update()) {                        // 프레임마다
//       const TerrainHeightReading& done = *reader.Reading();
//       if (!done.report.IsError()) { Use(done.size, done.heights.View()); }
//   }
//
// 스레드: 모든 함수는 만든 스레드에서 부른다. files는 이 객체보다 오래 살고 여러 스레드가 함께 써도
// 되어야 한다. 부서질 때 읽고 있던 파일 하나가 끝나기를 기다린다.
class TerrainHeightReader final {
public:
    explicit TerrainHeightReader(platform::FileSystem& files) noexcept;
    ~TerrainHeightReader();

    TerrainHeightReader(const TerrainHeightReader&) = delete;
    TerrainHeightReader& operator=(const TerrainHeightReader&) = delete;

    // path를 읽기 시작한다. 앞의 결과와 읽던 것은 버린다. path는 앞의 결과의 것이어도 된다.
    // format은 다 읽으면 놓는다. format이 비어 있으면 모르는 형식이라는 결과가 나온다. 파일의 크기
    // 후보가 여럿이면 size와 같은 것으로 읽고, 같은 것이 없으면 첫 후보로 읽는다. 오류: 할당
    // 실패 OutOfMemory, 작업 스레드를 만들지 못하면 그 오류. 실패하면 읽는 것도 결과도 없다.
    Result<void> Start(StringView path, bool flipY, TerrainHeightFormatRef format,
                       const TerrainFileSize& size = {}) noexcept;

    // 읽던 것과 결과를 버린다.
    void Clear() noexcept;

    bool IsReading() const noexcept {
        return task_.IsValid();
    }

    // 끝난 읽기를 결과로 옮긴다. 이번에 끝났으면 참이다.
    bool Update() noexcept;

    // 마지막으로 끝난 읽기다. 없거나 읽는 중이면 null이다. 다음 Start나 Clear까지 산다.
    const TerrainHeightReading* Reading() const noexcept {
        return IsReading() ? nullptr : reading_.Get();
    }

    // 읽었거나 읽고 있는 파일이 이것인지다.
    bool IsFor(StringView path, bool flipY) const noexcept;

private:
    Result<void> StartScheduler() noexcept;

    platform::FileSystem& files_;
    // 읽는 동안은 작업 스레드만 내용을 쓴다. 경로와 flipY는 시작 전에 정해지고 바뀌지 않는다.
    SharedPtr<TerrainHeightReading> reading_;
    WorkerTaskHandle task_;
    // 처음 읽을 때 켠다.
    WorkerScheduler scheduler_;
    bool isStarted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
