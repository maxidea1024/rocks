#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/NativeEditData.h>
#include <World/Component.h>

// native 편집 데이터 hook 짝을 가진 Component다(Docs/Design/ChangeNotification.ko.md CN-D30,
// Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.6절 — NP1 구조 스냅샷 시험). payload는 리플렉션
// 밖 데이터이고 hook 짝이 판 byte 하나 + payload로 쓰고 읽는다. payload 첫 byte가
// NativePayloadPoison이면 read hook이 payload를 비우고 CorruptData를 돌려준다(되살린 객체는 새로
// 만들어지므로 실패 조건은 기록된 byte에 싣는다).
namespace rocks::world_fixture {

// NativePayloadComponent가 자기 byte 맨 앞에 두는 판 번호다.
inline constexpr uint8 NativePayloadVersion = 3;
// read hook을 실패시키는 payload 첫 byte다.
inline constexpr uint8 NativePayloadPoison = 0xee;

ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API NativePayloadComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit NativePayloadComponent(Allocator& allocator) noexcept
        : Component(allocator), payload(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;

    ROCKS_NATIVE() Array<uint8> payload;
    // None이 아니면 write hook이 이 오류로 실패한다(스냅샷 실패 시험 — 쓸 때는 객체가 있다).
    ROCKS_NATIVE() ErrorCode failWrite = ErrorCode::None;
    // read hook이 불린 수와, 마지막으로 불렸을 때 이미 World에 등록되어 있었는지다(40.6절 3 —
    // 읽기는 등록 전이다).
    ROCKS_NATIVE() uint32 reads = 0;
    ROCKS_NATIVE() bool readWhileRegistered = false;
    // 마지막 read hook이 받은 용도다(40.8절 1 — Tryout 복제는 Tryout).
    ROCKS_NATIVE() NativeEditDataPurpose readPurpose = NativeEditDataPurpose::Undo;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        if (failWrite != ErrorCode::None) {
            return Result<void>::Failure(failWrite);
        }

        const uint8 header[] = {NativePayloadVersion};
        if (auto written = out.Write(Span<const uint8>(header, sizeof(header))); !written) {
            return written;
        }

        return out.Write(payload.View());
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        const Span<const uint8> bytes = in.Bytes();
        ++reads;
        readWhileRegistered = IsRegistered();
        readPurpose = in.Purpose();
        payload.Clear();
        if (bytes.Size() == 0 || bytes[0] != NativePayloadVersion ||
            (bytes.Size() > 1 && bytes[1] == NativePayloadPoison)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return payload.TryAppend(bytes.Slice(1, bytes.Size() - 1));
    }
#endif
};

} // namespace rocks::world_fixture
