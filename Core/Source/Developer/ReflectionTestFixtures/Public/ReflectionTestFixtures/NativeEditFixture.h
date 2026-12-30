#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/NativeEditData.h>
#include <Object/Object.h>

// native 편집 데이터 hook 짝의 시험 대상이다(Docs/Design/ChangeNotification.ko.md CN-D30,
// Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.6절 — NP1).
//   level     — 리플렉션 필드(블록에 실리지 않는다)
//   payload   — 리플렉션 밖 데이터(hook 짝이 판 byte 하나 + payload로 쓰고 읽는다)
//   failWrite — None이 아니면 write hook이 byte 일부를 붙인 뒤 이 오류로 실패한다
//   writePurpose — 참이면 write hook이 판 byte 뒤에 writer 용도 byte를 하나 더 쓴다(40.8절 1)
//   readPurpose — read hook이 받은 reader 용도다
// read hook은 판 byte가 다르면 payload를 비우고 CorruptData를 돌려준다. hook은 private이다(생성
// 코드 GeneratedType<T>는 모두 friend라 파생 NativeEditHolderChild의 생성 코드도 기반 짝을 찾아
// 자기 칸을 채운다 — 등록의 짝 물려받기는 손 함수표로 시험한다).
namespace rocks::reflection_fixture {

// NativeEditHolder가 자기 byte 맨 앞에 두는 판 번호다.
inline constexpr uint8 NativeEditHolderVersion = 7;

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API NativeEditHolder : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit NativeEditHolder(Allocator& allocator) noexcept : payload(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;

    ROCKS_NATIVE() Array<uint8> payload;
    ROCKS_NATIVE() ErrorCode failWrite = ErrorCode::None;
    ROCKS_NATIVE() bool writePurpose = false;
    ROCKS_NATIVE() NativeEditDataPurpose readPurpose = NativeEditDataPurpose::Undo;
    // read hook이 불린 수다.
    ROCKS_NATIVE() uint32 reads = 0;

private:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        const uint8 header[] = {NativeEditHolderVersion};
        if (auto written = out.Write(Span<const uint8>(header, sizeof(header))); !written) {
            return written;
        }

        if (failWrite != ErrorCode::None) {
            return Result<void>::Failure(failWrite);
        }

        if (writePurpose) {
            const uint8 purpose[] = {static_cast<uint8>(out.Purpose())};
            if (auto written = out.Write(Span<const uint8>(purpose, sizeof(purpose))); !written) {
                return written;
            }
        }

        return out.Write(payload.View());
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        ++reads;
        readPurpose = in.Purpose();
        const Span<const uint8> bytes = in.Bytes();
        payload.Clear();
        if (bytes.Size() == 0 || bytes[0] != NativeEditHolderVersion) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return payload.TryAppend(bytes.Slice(1, bytes.Size() - 1));
    }
#endif
};

// 파생이다(자기 hook 없음 — 기반 짝으로 쓰고 읽는다).
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API NativeEditHolderChild : public NativeEditHolder {
    ROCKS_GENERATED_BODY()

public:
    explicit NativeEditHolderChild(Allocator& allocator) noexcept : NativeEditHolder(allocator) {
    }

    ROCKS_PROPERTY() int32 extra = 0;
};

} // namespace rocks::reflection_fixture
