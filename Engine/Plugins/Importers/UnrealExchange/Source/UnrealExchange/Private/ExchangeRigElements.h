#pragma once

#include "ExchangeRigContext.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigValue.h"

#include <ControlRig/ControlRigConnector.h>
#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigElement.h>
#include <Core/Containers/HashMap.h>

namespace rocks::exchange_detail {

// 요소 목록에서 만든 것을 둘 곳이다.
struct ExchangeRigElementLists {
    Array<ControlRigElement>& elements;
    Array<ControlRigControl>& controls;
    Array<ControlRigConnector>& connectors;
};

// 교환 rig의 요소 목록을 읽는다(Docs/Design/UnrealExchange 27.4절). 요소의 이름은 names에 더한다.
// 변수의 값과 그래프의 상수가 그것으로 요소를 찾는다.
//
//   ExchangeRigElements elements(context, names, type, {rig.elements, rig.controls,
//   rig.connectors}); auto read = elements.Read(Member(data, "elements"));
class ExchangeRigElements {
public:
    ExchangeRigElements(ExchangeRigContext& context, ExchangeRigNames& names,
                        ExchangeControlRigType type, const ExchangeRigElementLists& out) noexcept
        : context_(context), names_(names), values_(context.names, names), type_(type), out_(out),
          sources_(context.allocator), indices_(context.allocator) {
    }

    // 오류: 형식이 틀림 CorruptBundle / CorruptData, OutOfMemory.
    Result<void> Read(JsonValue items) noexcept;

private:
    // Rocks에 없는 UE의 종류다. 부모로 찾기만 한다.
    static constexpr RigElementKind Reference = static_cast<RigElementKind>(RigElementKeyKindCount);
    static constexpr RigElementKind Physics =
        static_cast<RigElementKind>(RigElementKeyKindCount + 1);

    // 읽을 요소 하나다.
    struct Source {
        JsonValue json;
        // 문서 안의 이름이다.
        StringView text;
        // UE의 종류와 이름이다.
        RigElementKey key;
        Name name;
        // 요소의 목록에 넣는다.
        bool isElement = false;
        // 다른 요소의 부모로 적을 수 있다.
        bool isParent = false;
        Transform3d local;
    };

    static bool ReadKey(JsonValue item, StringView& text, RigElementKind& kind) noexcept;
    Result<void> Collect(JsonValue items) noexcept;
    // 요소를 어디에 넣을지 정한다.
    Result<void> Place(Source& source) noexcept;
    Result<void> NameSources() noexcept;
    Result<void> ReadElement(const Source& source) noexcept;
    Result<void> ReadParents(const Source& source, ControlRigElement& out) noexcept;
    // 부모 하나를 out에 더한다. 종류마다 따를 수 있는 수를 지킨다.
    Result<void> AddParent(const Source& source, const Source& parent, JsonValue weight,
                           ControlRigElement& out) noexcept;
    Result<void> ReadMetadata(const Source& source, ControlRigElement& out) noexcept;
    Result<void> ReadMetadataItem(const Source& source, JsonValue item,
                                  ControlRigElement& out) noexcept;
    Result<void> ReadControl(const Source& source, ControlRigElement& out) noexcept;
    Result<void> ReadConnectors() noexcept;

    ExchangeRigContext& context_;
    ExchangeRigNames& names_;
    ExchangeRigValueReader values_;
    ExchangeControlRigType type_;
    ExchangeRigElementLists out_;
    Array<Source> sources_;
    // UE의 종류와 이름 → sources_의 번호다.
    HashMap<RigElementKey, uint32> indices_;
    // 로그에 한 번만 알리는 것의 수다.
    uint32 previewElements_ = 0;
    uint32 moduleElements_ = 0;
    uint32 editorControls_ = 0;
};

} // namespace rocks::exchange_detail
