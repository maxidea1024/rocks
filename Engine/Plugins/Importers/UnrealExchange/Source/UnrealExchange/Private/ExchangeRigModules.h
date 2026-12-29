#pragma once

#include "ExchangeRigContext.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigVariables.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <UnrealExchange/ExchangeControlRigModule.h>
#include <UnrealExchange/ExchangeControlRigModuleRig.h>

namespace rocks::exchange_detail {

// 조립 rig의 모듈과 커넥터의 연결을 읽는다(Docs/Design/UnrealExchange 28.12절). 끼울 수 없는
// 모듈과 그 자식은 빼고 알린다. Rocks가 조립 rig 전체의 오류로 보는 연결과 이음도 뺀다.
//
//   ExchangeRigModules modules({context, types, elementNames, variables, rigs}, rig.modules);
//   auto done = modules.Read(Member(data, "modules"));
//   done = done ? modules.ReadConnections(Member(data, "connections")) : Move(done);
//
// 오류는 모두 덤프의 형식이 틀림(context에 알린다) CorruptData, 이름과 할당의 오류다.
class ExchangeRigModules {
public:
    // 모두 ExchangeRigModules보다 오래 산다.
    struct Input {
        ExchangeRigContext& context;
        const ExchangeRigTypes& types;
        // 조립 rig 자신의 요소와 변수다. 이미 모두 읽은 것이다.
        const ExchangeRigNames& elementNames;
        const ExchangeRigVariables& variables;
        // 끼울 rig를 미리 본 것이다. 없는 rig는 쓸 수 있다고 본다.
        Span<const ExchangeControlRigModuleRig> rigs;
    };

    ExchangeRigModules(const Input& input, Array<ExchangeControlRigModule>& out) noexcept
        : context_(input.context), types_(input.types), elementNames_(input.elementNames),
          variables_(input.variables), rigs_(input.rigs), out_(out),
          sources_(input.context.allocator), byName_(input.context.allocator),
          places_(input.context.allocator) {
    }

    // 모듈의 목록을 읽는다. 한 번만 부른다.
    Result<void> Read(JsonValue items) noexcept;

    // 연결의 목록을 읽어 모듈에 나눠 담는다. Read 뒤에 부른다.
    Result<void> ReadConnections(JsonValue items) noexcept;

private:
    static constexpr uint32 NoModule = NumericLimits<uint32>::Max();

    // 덤프의 모듈 하나다.
    struct Source {
        JsonValue json;
        StringView text;
        Name name;
        AssetId rig;
        // sources_의 번호다. 뿌리면 NoModule이다.
        uint32 parent = NoModule;
        bool isDropped = false;
        // out_의 번호다. 뺀 모듈이면 NoModule이다.
        uint32 index = NoModule;
    };

    // "모듈/이름"을 마지막 '/'에서 나눈 것이다. '/'가 없으면 module이 비어 있다.
    struct Place {
        StringView module;
        StringView name;
    };

    static Place Split(StringView path) noexcept;

    Result<void> Collect(JsonValue item) noexcept;
    Result<void> FindParent(Source& source) noexcept;
    Result<void> FindRig(Source& source) noexcept;
    // 미리 본 rig다. 없으면 null이다.
    const ExchangeControlRigModuleRig* FindInfo(AssetId rig) const noexcept;
    // 빠진 모듈의 자식과, 서로를 부모로 삼는 모듈을 뺀다.
    Result<void> DropChildren() noexcept;
    // 남은 모듈을 out_에 더하고 도는 차례를 정한다.
    Result<void> Keep() noexcept;

    Result<void> ReadOverride(const Source& source, JsonValue item) noexcept;
    Result<void> ReadBinding(const Source& source, JsonValue item) noexcept;
    // 변수 하나를 칸으로 펼친다. 옮길 수 없으면 알리고 cells가 비어 있다.
    Result<void> ReadVariable(const Source& source, JsonValue item, StringView text,
                              Array<ExchangeRigCell>& cells) noexcept;
    // 모듈 안의 변수 text의 칸이 갖는 이름이다.
    Result<Name> CellName(StringView text, const ExchangeRigCell& cell) noexcept;
    // 조립 rig 전체의 오류가 되는, 돌고 돌아 자기 값을 받는 이음을 뺀다.
    Result<void> DropCycles() noexcept;
    bool IsCycle(const ControlRigModuleBinding& first) const noexcept;
    const ControlRigModuleBinding* FindBinding(Name module, Name variable) const noexcept;

    Result<void> ReadConnection(JsonValue item) noexcept;
    // target을 out 뒤에 더한다. 이을 수 없는 요소면 알리고 더하지 않는다.
    Result<void> ReadTarget(uint32 module, bool isAfterConstruction, JsonValue target,
                            StringView connector, Array<ControlRigTarget>& out) noexcept;

    // 이름이 text인 모듈이다. 없으면 null이다.
    Result<const Source*> FindModule(StringView text) noexcept;
    Result<void> WarnPart(const Source& source, StringView item, StringView reason) noexcept;

    ExchangeRigContext& context_;
    const ExchangeRigTypes& types_;
    const ExchangeRigNames& elementNames_;
    const ExchangeRigVariables& variables_;
    Span<const ExchangeControlRigModuleRig> rigs_;
    Array<ExchangeControlRigModule>& out_;
    Array<Source> sources_;
    // 모듈의 이름 → sources_의 번호다.
    HashMap<Name, uint32> byName_;
    // out_의 번호 → 도는 차례다.
    Array<uint32> places_;
};

} // namespace rocks::exchange_detail
