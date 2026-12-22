#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/CookedLevelData.h>
#include <Object/NativeEditData.h>
#include <World/Component.h>
#include <WorldTestFixtures/NativeEditDataFixture.h>

// 레벨 componentData 쿠킹·로드 시험 대상이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절·
// 7.6절 — TNR13b). 편집 원천 payload는 native 편집 데이터 hook 짝(판 byte + payload —
// WriteNativePayload)으로 저장되고, 쿠커가 만든 쿠킹 byte는 ReadCookedLevelData hook이 cooked에
// 옮긴다. 쿠킹 byte 첫 byte가 CookedPayloadPoison이면 hook이 cooked를 비우고 CorruptData다.
//   CookedPayloadComponent       — hook 셋을 가진 기반(파생 가능)
//   CookedPayloadChildComponent  — 파생(자기 hook·쿠커 없음 — base 쿠커·hook을 물려받는다)
//   CookedEditorPayloadComponent — EditorOnly 클래스(쿠킹 Strip이 빼므로 행이 실리지 않는다)
namespace rocks::world_fixture {

// cooked hook을 실패시키는 쿠킹 byte 첫 값이다.
inline constexpr uint8 CookedPayloadPoison = 0xec;

// CookedPayloadComponent의 cooked hook이 시작할 때 부르는 함수다(시험이 hook 안에서 로더를 다시
// 부른다). null이면 부르지 않는다. 시험은 끝나기 전에 null로 되돌린다.
using CookedReadObserver = void (*)(void* context) noexcept;
ROCKS_WORLDTESTFIXTURES_API void SetCookedReadObserver(CookedReadObserver observer,
                                                       void* context) noexcept;
// 걸린 함수를 부른다(cooked hook이 부른다).
ROCKS_WORLDTESTFIXTURES_API void NotifyCookedRead() noexcept;

ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API CookedPayloadComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CookedPayloadComponent(Allocator& allocator) noexcept
        : Component(allocator), payload(allocator), cooked(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;

    // 편집 원천이다(native 편집 데이터로 저장·열기).
    ROCKS_NATIVE() Array<uint8> payload;
    // cooked hook이 받은 쿠킹 byte다.
    ROCKS_NATIVE() Array<uint8> cooked;
    // cooked hook이 불린 수와, 마지막으로 불렸을 때 이미 World에 등록되어 있었는지다(7.6절 —
    // 편입 전이다).
    ROCKS_NATIVE() uint32 cookedReads = 0;
    ROCKS_NATIVE() bool cookedWhileRegistered = false;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
        return WriteNativePayload(out, payload.View(), ErrorCode::None);
    }

    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
        return ReadNativePayload(in, payload);
    }
#endif

    Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
        ++cookedReads;
        NotifyCookedRead();
        cookedWhileRegistered = IsRegistered();
        const Span<const uint8> bytes = in.Bytes();
        cooked.Clear();
        if (bytes.Size() != 0 && bytes[0] == CookedPayloadPoison) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return cooked.TryAppend(bytes);
    }
};

// 파생 Component다(hook·쿠커를 기반에서 물려받는다).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API CookedPayloadChildComponent final
    : public CookedPayloadComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit CookedPayloadChildComponent(Allocator& allocator) noexcept
        : CookedPayloadComponent(allocator) {
    }
};

// EditorOnly 클래스 Component다(쿠킹 Strip이 레벨에서 뺀다 — 그 행은 쿠킹되지 않는다).
ROCKS_CLASS(EditorOnly)
class ROCKS_WORLDTESTFIXTURES_API CookedEditorPayloadComponent final
    : public CookedPayloadComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit CookedEditorPayloadComponent(Allocator& allocator) noexcept
        : CookedPayloadComponent(allocator) {
    }
};

} // namespace rocks::world_fixture
