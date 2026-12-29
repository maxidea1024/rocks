#pragma once

#include "ExchangeRigNames.h"
#include "ExchangeRigTypes.h"

#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigElementKind.h>
#include <Core/Math/Quaternion.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>

namespace rocks::exchange_detail {

// HasOldName일 때의 경고다.
inline constexpr StringView ExchangeRigOldNameReason =
    "its value is the old name of a renamed element; change it by hand if it names that element";

// UE ERigElementType의 이름을 Rocks의 종류로 바꾼다. 거짓이면 Rocks에 없는 종류다(Reference,
// Physics, 여러 종류를 합친 값).
bool FindExchangeRigKind(StringView name, RigElementKind& out) noexcept;

// value를 노드의 속성에 적는 ControlRigValue Record로 쓴다. 이름은 pool의 것이다. 오류: 이름과
// 할당의 오류.
Result<Array<uint8>> WriteExchangeRigValue(const ControlRigValue& value, NamePool& pool,
                                           Allocator& allocator) noexcept;

// UE의 사원수를 단위 길이로 만든다. 거짓이면 회전이 아니라 out은 그대로다.
bool ReadExchangeRigRotation(JsonValue value, Quatd& out) noexcept;

// UE rig의 값(변수의 기본값, 핀의 상수, 메타데이터)을 에셋에 적는 값으로 바꾼다
// (Docs/Design/UnrealExchange 27.4절).
//
//   ExchangeRigValueReader reader(pool, elementNames);
//   auto exact = reader.Read(Member(variable, "value"), cell, out);
//   if (exact && !exact.Value()) { ... }   // 일부를 기본값이나 가까운 값으로 두었다
class ExchangeRigValueReader {
public:
    // elements는 요소가 Rocks에서 갖는 이름이다. 둘 다 이 객체보다 오래 산다.
    ExchangeRigValueReader(NamePool& pool, const ExchangeRigNames& elements) noexcept
        : pool_(pool), elements_(elements) {
    }

    // value에서 cell의 칸을 읽어 out에 둔다(앞 내용은 지운다). value가 없으면 out은 비고, 그것은
    // 타입의 기본값이다. 거짓이면 그대로 옮기지 못한 값이 있다: 유한하지 않은 수, 회전이 아닌
    // 사원수, 이름이 될 수 없는 글, Rocks에 없는 종류의 요소, 180°를 넘는 각도, 너무 긴 배열,
    // UE가 저장하지 않는 자세와 스플라인. 오류: NamePool과 할당의 오류.
    Result<bool> Read(JsonValue value, const ExchangeRigCell& cell, ControlRigValue& out) noexcept;

    // 마지막으로 읽은 이름이나 글 가운데 이름이 바뀐 요소의 옛 이름과 같은 것이 있는지다. 요소를
    // 가리키는지는 값만 보고 알 수 없어 고치지 않았다.
    bool HasOldName() const noexcept {
        return hasOldName_;
    }

    const ExchangeRigNames& Elements() const noexcept {
        return elements_;
    }

private:
    static JsonValue At(JsonValue value, StringView path) noexcept;
    Result<void> AppendLeaf(JsonValue value, const ExchangeRigCell& cell,
                            ControlRigValue& out) noexcept;
    Result<void> AppendName(JsonValue value, ControlRigValue& out) noexcept;
    Result<void> AppendElement(JsonValue value, ControlRigValue& out) noexcept;
    Result<void> AppendTransform(JsonValue value, bool isEuler, ControlRigValue& out) noexcept;
    // keys의 수를 차례로 적는다. 읽지 못한 것은 0이다.
    Result<void> AppendMembers(JsonValue value, Span<const StringView> keys,
                               ControlRigValue& out) noexcept;
    // 읽지 못하면 fallback이다.
    double ReadNumber(JsonValue value, double fallback) noexcept;
    double ReadInteger(JsonValue value) noexcept;
    double ReadEnumerator(JsonValue value, JsonValue values) noexcept;

    NamePool& pool_;
    const ExchangeRigNames& elements_;
    bool isExact_ = true;
    bool hasOldName_ = false;
};

} // namespace rocks::exchange_detail
