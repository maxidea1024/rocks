#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/NativeEditData.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>

// native 편집 데이터 hook 짝을 가진 Component다(Docs/Design/ChangeNotification.ko.md CN-D30,
// Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.6절 — NP1 구조 스냅샷 시험). payload는 리플렉션
// 밖 데이터이고 hook 짝이 판 byte 하나 + payload로 쓰고 읽는다. payload 첫 byte가
// NativePayloadPoison이면 read hook이 payload를 비우고 CorruptData를 돌려준다(되살린 객체는 새로
// 만들어지므로 실패 조건은 기록된 byte에 싣는다). NativePayloadObject(Inner)·NativePayloadActor·
// NativeInnerComponent는 Tryout 복제의 노드 고르기 시험이다(40.8절 4 — Actor 자신·다단 경로·본문에
// 없는 Inner).
namespace rocks::world_fixture {

// NativePayloadComponent가 자기 byte 맨 앞에 두는 판 번호다.
inline constexpr uint8 NativePayloadVersion = 3;
// read hook을 실패시키는 payload 첫 byte다.
inline constexpr uint8 NativePayloadPoison = 0xee;

#if ROCKS_WITH_EDITOR_DATA

// 판 byte 하나 + payload를 쓴다(fixture 형들의 write hook 본문).
inline Result<void> WriteNativePayload(NativeEditDataWriter& out, Span<const uint8> payload,
                                       ErrorCode failWrite) noexcept {
    if (failWrite != ErrorCode::None) {
        return Result<void>::Failure(failWrite);
    }

    const uint8 header[] = {NativePayloadVersion};
    if (auto written = out.Write(Span<const uint8>(header, sizeof(header))); !written) {
        return written;
    }

    return out.Write(payload);
}

// WriteNativePayload의 byte를 payload로 읽는다(판이 다르거나 poison이면 payload를 비우고
// CorruptData).
inline Result<void> ReadNativePayload(NativeEditDataReader& in, Array<uint8>& payload) noexcept {
    const Span<const uint8> bytes = in.Bytes();
    payload.Clear();
    if (bytes.Size() == 0 || bytes[0] != NativePayloadVersion ||
        (bytes.Size() > 1 && bytes[1] == NativePayloadPoison)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return payload.TryAppend(bytes.Slice(1, bytes.Size() - 1));
}

#endif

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
    // 참이면 write hook이 아무 byte도 쓰지 않는다(빈 편집 원천 — 0 byte 레벨 행 시험,
    // Docs/Design/LevelPackage/07-ComponentData.ko.md 7.2절). read hook은 0 byte를 빈 payload로
    // 읽는다.
    ROCKS_NATIVE() bool writeEmpty = false;
    // read hook이 불린 수와, 마지막으로 불렸을 때 이미 World에 등록되어 있었는지다(40.6절 3 —
    // 읽기는 등록 전이다).
    ROCKS_NATIVE() uint32 reads = 0;
    ROCKS_NATIVE() bool readWhileRegistered = false;
    // 마지막 read hook이 받은 용도다(40.8절 1 — Tryout 복제는 Tryout).
    ROCKS_NATIVE() NativeEditDataPurpose readPurpose = NativeEditDataPurpose::Undo;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        if (writeEmpty && failWrite == ErrorCode::None) {
            return Result<void>::Success();
        }

        return WriteNativePayload(out, payload.View(), failWrite);
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        ++reads;
        readWhileRegistered = IsRegistered();
        readPurpose = in.Purpose();
        if (in.Bytes().Size() == 0) {
            payload.Clear();
            return Result<void>::Success();
        }

        return ReadNativePayload(in, payload);
    }
#endif
};

// native 편집 데이터 hook 짝을 가진 Inner 객체다(Component 아래 — 다단 이름 경로).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API NativePayloadObject final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit NativePayloadObject(Allocator& allocator) noexcept : payload(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;

    ROCKS_NATIVE() Array<uint8> payload;
    // read hook이 불린 수다.
    ROCKS_NATIVE() uint32 reads = 0;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        return WriteNativePayload(out, payload.View(), ErrorCode::None);
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        ++reads;
        return ReadNativePayload(in, payload);
    }
#endif
};

// NativePayloadObject를 강한 참조로 담는 Component다. inner는 본문에 실리고, editorInner(EditorOnly
// 필드)로만 닿는 Inner는 Tryout 다시 쓰기(쿠킹 구성)가 따라가지 않아 실리지 않는다.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API NativeInnerComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit NativeInnerComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    ROCKS_PROPERTY() ObjectRef<NativePayloadObject> inner;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) ObjectRef<NativePayloadObject> editorInner;
#endif
};

// 선언 subobject로 NativePayloadObject를 가진 Component다(컴포넌트 복제가 선언 이름을 지키는지 —
// Docs/Design/RocksStrata/62-ComponentDuplicate.ko.md 62.8절). part의 이름은 "part"다.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API NativeHostComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY(Subobject) ObjectRef<NativePayloadObject> part;
};

// native 편집 데이터 hook 짝을 가진 Actor다(Actor 자신이 노드 — 빈 이름 경로).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API NativePayloadActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NativePayloadActor(Allocator& allocator) noexcept
        : Actor(allocator), payload(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;

    ROCKS_NATIVE() Array<uint8> payload;
    // read hook이 불린 수다.
    ROCKS_NATIVE() uint32 reads = 0;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        return WriteNativePayload(out, payload.View(), ErrorCode::None);
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        ++reads;
        return ReadNativePayload(in, payload);
    }
#endif
};

// 선언 subobject로 NativePayloadComponent를 가진 Actor다(레벨 componentData 행의 선언 이름 경로 —
// Docs/Design/LevelPackage/07-ComponentData.ko.md 7.8절 TNR13a). part의 이름 경로는 "part"다.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API NativeSubobjectActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ROCKS_PROPERTY(Subobject) ObjectRef<NativePayloadComponent> part;
};

} // namespace rocks::world_fixture
