#pragma once

#include "ExchangeRigContext.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigValue.h"

#include <Base/NumericLimits.h>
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

// 교환 rig의 요소 목록을 읽는다(Docs/Design/UnrealExchange 28.4절). 요소의 이름은 names에 더한다.
// 변수의 값과 그래프의 상수가 그것으로 요소를 찾는다.
//
//   ExchangeRigElements elements(context, names, type, {rig.elements, rig.controls,
//   rig.connectors}); auto read = elements.Read(Member(data, "elements"));
class ExchangeRigElements {
public:
    ExchangeRigElements(ExchangeRigContext& context, ExchangeRigNames& names,
                        ExchangeControlRigType type, const ExchangeRigElementLists& out) noexcept
        : context_(context), names_(names), values_(context.names, names), type_(type), out_(out),
          sources_(context.allocator), parents_(context.allocator), indices_(context.allocator),
          chain_(context.allocator) {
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
        // 다른 요소의 부모로 적을 수 있다. 거짓이면 뺀 요소다.
        bool isParent = false;
        // 조립 rig에서 모듈이 만드는 요소다.
        bool isFromModule = false;
        // parents_의 어디부터 몇 개인지다.
        uint32 firstParent = 0;
        uint32 parentCount = 0;
        Transform3d local;

        // 아래는 뺀 요소를 따라 올라간 결과다(Climb). 뺀 요소는 sources_[end]까지 이어지고, toEnd는
        // 이 요소에서 end의 부모까지의 변환이다.
        bool isClimbed = false;
        bool passesModule = false;
        uint32 end = 0;
        Transform3d toEnd;
    };

    struct Parent {
        // sources_의 번호다.
        uint32 source;
        Vec3d weight;
    };

    static constexpr uint32 NoSource = NumericLimits<uint32>::Max();

    static bool ReadKey(JsonValue item, StringView& text, RigElementKind& kind) noexcept;
    Result<void> Collect(JsonValue items) noexcept;
    // 요소를 어디에 넣을지 정한다.
    Result<void> Place(Source& source) noexcept;
    // 뺀 컨트롤의 자리에 처음 값을 더한다. 컨트롤의 자리는 오프셋과 값으로 나뉘어 있다.
    static void AddControlPose(Source& source) noexcept;
    Result<void> NameSources() noexcept;
    // 모든 요소의 부모를 parents_에 모은다.
    Result<void> CollectParents() noexcept;
    Result<void> CollectParent(Source& source, JsonValue item) noexcept;
    Span<const Parent> ParentsOf(const Source& source) const noexcept {
        return parents_.View().Slice(source.firstParent, source.parentCount);
    }

    // source가 뺀 요소 하나만 온전히 따르면 그 번호다. 아니면 NoSource다.
    uint32 FindDroppedParent(const Source& source) const noexcept;
    // 뺀 요소 index에서 뺀 요소만 따라 올라간다.
    Result<void> Climb(uint32 index) noexcept;
    Result<void> ReadElement(const Source& source) noexcept;
    Result<void> ReadParents(const Source& source, ControlRigElement& out) noexcept;
    // 부모 하나를 out에 더한다. 종류마다 따를 수 있는 수를 지킨다. 이미 있으면 가중을 더한다.
    Result<void> AddParent(const Source& source, const Parent& parent,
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
    Array<Parent> parents_;
    // UE의 종류와 이름 → sources_의 번호다.
    HashMap<RigElementKey, uint32> indices_;
    // Climb이 올라가는 길이다.
    Array<uint32> chain_;
    // 로그에 한 번만 알리는 것의 수다.
    uint32 previewElements_ = 0;
    uint32 moduleElements_ = 0;
    uint32 editorControls_ = 0;
};

} // namespace rocks::exchange_detail
