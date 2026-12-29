#pragma once

#include "ExchangeRigContext.h"
#include "ExchangeRigGraphSource.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigVariables.h"

#include <Base/Types.h>
#include <ControlRig/ControlRigVariable.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 덤프의 변수를 읽어 ExchangeRigVariables에 넣는다(Docs/Design/UnrealExchange 28.4절, 28.11절).
// Rocks에 없는 타입의 변수는 빼고 알린다.
//
//   ExchangeRigVariableReader reader(context, types, elementNames, variables);
//   auto done = reader.Read(Member(data, "variables"));
//   done = done ? reader.ReadFunctions(source) : Move(done);
//
// 오류는 모두 덤프의 형식이 틀림(context에 알린다) CorruptData, 이름과 할당의 오류다.
class ExchangeRigVariableReader {
public:
    // 모두 이 객체보다 오래 산다. elementNames는 요소의 새 이름이다.
    ExchangeRigVariableReader(ExchangeRigContext& context, const ExchangeRigTypes& types,
                              const ExchangeRigNames& elementNames,
                              ExchangeRigVariables& variables) noexcept
        : context_(context), types_(types), elementNames_(elementNames), variables_(variables),
          names_(context.names, context.allocator), renamed_(context.allocator),
          changed_(context.allocator) {
    }

    // rig의 변수 목록(data.variables)이다. 한 번만 부른다.
    Result<void> Read(JsonValue items) noexcept;

    // 그래프의 함수마다 지역 변수를 읽고, 함수가 핀으로 드러낸 바깥 변수 가운데 rig에 없는 것을
    // 비공개로 더한다. Read 뒤에 한 번만 부른다.
    Result<void> ReadFunctions(const ExchangeRigGraphSource& source) noexcept;

private:
    // 이름을 바꿔야 해 뒤로 미룬 변수다.
    struct Renamed {
        explicit Renamed(Allocator& allocator) noexcept : place(allocator) {
        }

        usize index = 0;
        Name source;
        // UE의 이름과 구조 안의 자리다.
        String place;
    };

    // function의 변수 목록이고 names는 그 목록의 이름이다.
    Result<void> ReadList(JsonValue items, uint32 function, StringView place,
                          ExchangeRigNames& names) noexcept;
    // 변수 하나를 칸마다 하나씩 더한다.
    Result<void> ReadVariable(JsonValue item, uint32 function, StringView place,
                              ExchangeRigNames& names) noexcept;
    Result<void> AddVariable(JsonValue item, StringView text, const ExchangeRigCell& cell,
                             uint32 function, ExchangeRigNames& names) noexcept;
    Result<void> NameVariable(Name source, StringView place, ExchangeRigNames& names,
                              ControlRigVariable& variable) noexcept;
    // 미룬 변수의 이름을 정한다.
    Result<void> NameRenamed(uint32 function, ExchangeRigNames& names) noexcept;
    Result<void> AddOuterVariables(const ExchangeRigGraphSource& source) noexcept;

    ExchangeRigContext& context_;
    const ExchangeRigTypes& types_;
    const ExchangeRigNames& elementNames_;
    ExchangeRigVariables& variables_;
    // rig의 변수의 이름이다.
    ExchangeRigNames names_;
    Array<Renamed> renamed_;
    // UE와 이름이 다른 rig의 변수다. 지역 변수가 이 이름을 쓰면 다른 변수를 가린다.
    Array<Name> changed_;
};

} // namespace rocks::exchange_detail
