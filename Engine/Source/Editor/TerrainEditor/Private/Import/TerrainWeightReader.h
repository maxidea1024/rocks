#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSampleReading.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainFileFormatRegistry;

namespace platform {

class FileSystem;

} // namespace platform

// 칠 layer마다의 weight 파일을 작업 스레드에서 읽는다(Docs/Design/Terrain 8.10.6절 TN8e2). 고른
// 파일은 열어서 크기 후보와 까닭만 알아 두고(Sync), 값은 넣을 때 다시 열어 읽는다(Load). 도구를 켜
// 둔 동안 큰 지형의 칠 전체를 들고 있지 않는다.
//
// 사용 예:
//   const TerrainWeightReader::Request requests[] = {{grass, "D:/Maps/Grass.png"}};
//   reader.Sync(requests, flipY, formats);          // 고른 파일이 바뀐 때
//   if (reader.Update()) { ... reader.Find(grass)->file.Sizes() ... }    // 프레임마다
//   ...
//   if (auto started = reader.Load(requests, flipY, formats, size); !started) { ... }
//   ...
//   if (!reader.IsLoading()) { Use(reader.Loaded(grass)->image); reader.Unload(); }
//
// 스레드: 모든 함수는 만든 스레드에서 부른다. files는 이 객체보다 오래 살고 여러 스레드가 함께 써도
// 되어야 한다. 부서질 때 읽고 있던 파일 하나가 끝나기를 기다린다.
class TerrainWeightReader final {
public:
    struct Request {
        Name layer;
        StringView path;
    };

    explicit TerrainWeightReader(platform::FileSystem& files) noexcept;
    ~TerrainWeightReader();

    TerrainWeightReader(const TerrainWeightReader&) = delete;
    TerrainWeightReader& operator=(const TerrainWeightReader&) = delete;

    // 연 파일을 requests에 맞춘다: 새 것은 열기 시작하고, 없는 것은 버리고, layer와 경로와 flipY가
    // 같은 것은 그대로 둔다. 시작하지 못한 것은 Error 로그를 남기고 다음 Sync가 다시 한다.
    void Sync(Span<const Request> requests, bool flipY,
              const TerrainFileFormatRegistry& formats) noexcept;
    // layer의 연 파일을 버린다. 다음 Sync가 다시 연다.
    void Forget(Name layer) noexcept;

    // requests의 파일을 size 크기로 읽기 시작한다. 앞의 Load는 버린다. 파일에 그 크기가 없으면 첫
    // 후보로 읽으므로 끝난 뒤 크기를 본다. 오류: 할당 실패 OutOfMemory, 작업 스레드를 만들지 못하면
    // 그 오류. 실패하면 읽는 것이 없다.
    Result<void> Load(Span<const Request> requests, bool flipY,
                      const TerrainFileFormatRegistry& formats,
                      const TerrainFileSize& size) noexcept;
    // Load의 결과나 읽던 것을 버린다.
    void Unload() noexcept {
        Drop(loaded_);
    }

    // 연 것과 읽은 것을 모두 버린다.
    void Clear() noexcept {
        Drop(opened_);
        Drop(loaded_);
    }

    // 끝난 읽기를 결과로 옮긴다. 이번에 하나라도 끝났으면 참이다.
    bool Update() noexcept;

    // 여는 중이거나 읽는 중인 파일이 있는지다.
    bool IsBusy() const noexcept {
        return IsReading(opened_) || IsReading(loaded_);
    }
    bool IsLoading() const noexcept {
        return IsReading(loaded_);
    }

    // layer의 파일을 연 결과다. 값은 비어 있다. 없거나 여는 중이면 null이다. 다음 Sync까지 산다.
    const TerrainWeightReading* Find(Name layer) const noexcept {
        return FindIn(opened_, layer);
    }
    // Load가 읽은 값이다. 없거나 읽는 중이면 null이다. 다음 Load나 Unload까지 산다.
    const TerrainWeightReading* Loaded(Name layer) const noexcept {
        return FindIn(loaded_, layer);
    }

private:
    // 파일 하나다. 읽는 동안은 작업 스레드만 결과를 쓴다. 경로와 flipY는 시작 전에 정해진다.
    struct Entry {
        Name layer;
        SharedPtr<TerrainWeightReading> reading;
        WorkerTaskHandle task;
    };

    using Entries = Array<Entry>;

    static void Drop(Entries& entries) noexcept;
    static bool IsReading(const Entries& entries) noexcept;
    static bool Update(Entries& entries) noexcept;
    static const TerrainWeightReading* FindIn(const Entries& entries, Name layer) noexcept;

    Result<void> StartScheduler() noexcept;
    // size가 null이면 열기만 한다.
    Result<void> Start(const Request& request, bool flipY, const TerrainFileFormatRegistry& formats,
                       const TerrainFileSize* size, Entries& entries) noexcept;

    platform::FileSystem& files_;
    Entries opened_{TerrainAllocator()};
    Entries loaded_{TerrainAllocator()};
    // 처음 읽을 때 켠다.
    WorkerScheduler scheduler_;
    bool isStarted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
