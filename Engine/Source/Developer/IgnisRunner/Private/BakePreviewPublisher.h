#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <IgnisRunner/BakePreviewLink.h>
#include <IgnisRunner/BakeRunHooks.h>

#include "BakeUnitStore.h"

namespace rocks::ignis {

// 미리보기 파일에 번호를 매겨 쓰고 부모에게 알린다(Docs/Design/Ignis 14.20.5절). 멈춘 뒤에는 쓰지도
// 알리지도 않는다.
//
// 예:
//   file.number = publisher.NextNumber();
//   if (const ErrorCode error = publisher.WriteTiles(bytes.View()); error != ErrorCode::None) {
//       publisher.Stop();
//   }
//
// 스레드: 한 스레드에서만 부른다.
class BakePreviewPublisher {
public:
    // link가 nullptr이면 미리보기를 쓰지 않는 굽기다. hooks는 쓰기를 실패시키거나 취소된 것으로
    // 만든다(시험). allocator의 메모리는 상한에 세지 않는다. 파일 이름처럼 작은 것만 잡는데, 상한이
    // 거절하면 굽기가 실패한 까닭으로 남기 때문이다.
    BakePreviewPublisher(BakeUnitStore& store, BakePreviewLink* link, const BakeRunHooks& hooks,
                         Allocator& allocator) noexcept
        : store_(store), link_(link), hooks_(hooks), allocator_(allocator), left_(allocator),
          isActive_(link != nullptr) {
    }

    bool IsActive() const noexcept {
        return isActive_;
    }

    // 볼륨도 미리 보이는지다. 볼륨만 멈출 수 있다.
    bool IsVolumeActive() const noexcept {
        return isActive_ && isVolumeActive_;
    }

    // 다음에 쓸 파일의 번호다.
    uint32 NextNumber() const noexcept {
        return lastNumber_ + 1;
    }

    // 쓰고 알린 파일의 수다.
    uint32 WrittenCount() const noexcept {
        return writtenCount_;
    }

    // 파일을 쓰고 알린다. 실패하면 알리지 않고 번호만 는다.
    //
    // 실패: OutOfMemory, 쓰기 오류, Cancelled(시험).
    ErrorCode WriteTiles(Span<const uint8> bytes) noexcept;
    ErrorCode WriteVolume(Span<const uint8> bytes) noexcept;

    // 부모가 지우지 않은 파일이 많아 가운데 구간의 묶음을 내지 말아야 하는지다.
    bool IsBehind() noexcept;

    // 초벌이 끝났음을 알린다. 그때까지 쓴 볼륨의 수를 함께 보낸다.
    void FinishDraft() noexcept;

    void StopVolume() noexcept {
        isVolumeActive_ = false;
    }

    // 멈춘 것을 알린다.
    void Stop() noexcept;

private:
    struct WrittenFile {
        BakePreviewEventKind kind = BakePreviewEventKind::Tiles;
        uint32 number = 0;
    };

    ErrorCode Write(BakePreviewEventKind kind, Span<const uint8> bytes) noexcept;

    BakeUnitStore& store_;
    BakePreviewLink* link_;
    const BakeRunHooks& hooks_;
    Allocator& allocator_;
    // 부모가 아직 지우지 않았을 수 있는 파일이다.
    Array<WrittenFile> left_;
    uint32 lastNumber_ = 0;
    uint32 writtenCount_ = 0;
    uint32 volumeCount_ = 0;
    bool isActive_;
    bool isVolumeActive_ = true;
};

} // namespace rocks::ignis
