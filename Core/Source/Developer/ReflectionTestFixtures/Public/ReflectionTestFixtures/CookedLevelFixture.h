#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/CookedLevelData.h>
#include <Object/Object.h>

// 쿠킹 레벨 데이터 hook의 시험 대상이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 —
// TNR13b1).
//   level  — 리플렉션 필드
//   cooked — read hook이 받은 byte(리플렉션 밖)
//   reads  — read hook이 불린 수
// read hook은 첫 byte가 CookedLevelPoison이면 cooked를 비우고 CorruptData를 돌려준다. hook은
// private이다(생성 코드 GeneratedType<T>는 friend라 파생 CookedLevelHolderChild의 생성 코드도 기반
// hook을 찾는다 — 등록의 물려받기는 손 함수표로 시험한다). CookedLevelPlain은 hook이 없다.
namespace rocks::reflection_fixture {

// read hook이 거부하는 첫 byte다.
inline constexpr uint8 CookedLevelPoison = 0xee;

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API CookedLevelHolder : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit CookedLevelHolder(Allocator& allocator) noexcept : cooked(allocator) {
    }

    ROCKS_PROPERTY() int32 level = 0;

    ROCKS_NATIVE() Array<uint8> cooked;
    ROCKS_NATIVE() uint32 reads = 0;

private:
    Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
        ++reads;
        const Span<const uint8> bytes = in.Bytes();
        cooked.Clear();
        if (bytes.Size() != 0 && bytes[0] == CookedLevelPoison) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return cooked.TryAppend(bytes);
    }
};

// 파생이다(자기 hook 없음 — 기반 hook으로 읽는다).
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API CookedLevelHolderChild : public CookedLevelHolder {
    ROCKS_GENERATED_BODY()

public:
    explicit CookedLevelHolderChild(Allocator& allocator) noexcept : CookedLevelHolder(allocator) {
    }

    ROCKS_PROPERTY() int32 extra = 0;
};

// hook이 없는 형이다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API CookedLevelPlain : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit CookedLevelPlain(Allocator&) noexcept {
    }

    ROCKS_PROPERTY() int32 level = 0;
};

} // namespace rocks::reflection_fixture
