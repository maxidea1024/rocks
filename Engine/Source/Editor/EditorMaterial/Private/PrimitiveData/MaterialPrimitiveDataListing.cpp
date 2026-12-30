#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPrimitiveDataListing.h"

#include "../Parameters/MaterialParameterList.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace {

using material::MaterialParameterType;

constexpr StringView PrimitiveDataChannels[] = {".r", ".g", ".b", ".a"};
static_assert(sizeof(PrimitiveDataChannels) / sizeof(StringView) ==
              material::MaterialParameterComponents);

// view의 custom primitive data를 읽는 파라미터를 out 뒤에 붙인다.
Result<void> AppendPrimitiveDataParameters(Allocator& allocator,
                                           const nodegraph::GraphReadView& view,
                                           const material::MaterialNodeCatalog& catalog,
                                           Array<MaterialParameterEntry>& out) noexcept {
    Array<MaterialParameterEntry> found(allocator);
    if (auto collected = CollectMaterialParameters(allocator, view, catalog, found); !collected) {
        return collected;
    }

    for (MaterialParameterEntry& entry : found) {
        if (entry.primitiveDataIndex < 0) {
            continue;
        }

        if (auto added = out.TryPushBack(Move(entry)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 번호와 이름이 모두 같은 줄이 이미 있으면 더하지 않는다(같은 파라미터를 여러 노드가 읽는다).
Result<void> AddPrimitiveDataSlot(Allocator& allocator, const MaterialParameterEntry& parameter,
                                  usize channel, StringView suffix,
                                  Array<MaterialPrimitiveDataSlot>& out) noexcept {
    MaterialPrimitiveDataSlot slot(allocator);
    slot.index = parameter.primitiveDataIndex + static_cast<int32>(channel);
    slot.defaultValue = static_cast<float>(parameter.defaults[channel]);
    slot.isOutOfRange = slot.index >= material::MaxCustomPrimitiveDataFloats;
    Result<void> named = slot.name.TryAssign(parameter.name.View());
    if (named) {
        named = slot.name.TryAppend(suffix);
    }

    if (!named) {
        return named;
    }

    for (const MaterialPrimitiveDataSlot& listed : out) {
        if (listed.index == slot.index &&
            nodegraph::CompareNameText(listed.name.View(), slot.name.View()) == 0) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(Move(slot));
}

// 기본값을 번호마다 하나로 맞추고 차례와 겹침을 정한다.
void FinishPrimitiveDataSlots(Array<MaterialPrimitiveDataSlot>& slots) noexcept {
    // 같은 번호에서는 먼저 모은 것의 기본값이다(UE CopyDefaultToPreviewValues의 FindOrAdd).
    for (usize index = 0; index < slots.Size(); ++index) {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (slots[earlier].index == slots[index].index) {
                slots[index].defaultValue = slots[earlier].defaultValue;
                break;
            }
        }
    }

    algo::Sort(slots.View(), [](const MaterialPrimitiveDataSlot& left,
                                const MaterialPrimitiveDataSlot& right) noexcept {
        return left.index != right.index
                   ? left.index < right.index
                   : nodegraph::CompareNameText(left.name.View(), right.name.View()) < 0;
    });
    for (usize index = 1; index < slots.Size(); ++index) {
        if (slots[index - 1].index == slots[index].index) {
            slots[index - 1].isOverlapping = true;
            slots[index].isOverlapping = true;
        }
    }
}

} // namespace

Result<void> MaterialPrimitiveDataListing::Collect(const nodegraph::GraphReadView& view,
                                                   Array<MaterialPrimitiveDataSlot>& out) noexcept {
    out.Clear();
    called_.Begin();
    Array<MaterialParameterEntry> parameters(allocator_);
    Array<AssetId> calls(allocator_);
    const auto collect = [&](const nodegraph::GraphReadView& graphs) noexcept {
        auto added =
            AppendPrimitiveDataParameters(allocator_, graphs, sources_.catalog, parameters);
        return added ? called_.AppendCalls(graphs, calls) : Move(added);
    };
    if (auto collected = collect(view); !collected) {
        return collected;
    }

    // calls는 도는 동안 는다. 함수마다 한 번만 본다.
    Array<AssetId> visited(allocator_);
    for (usize next = 0; next < calls.Size(); ++next) {
        const AssetId function = calls[next];
        if (visited.Contains(function)) {
            continue;
        }

        if (auto noted = visited.TryPushBack(function); !noted) {
            return noted;
        }

        if (auto read =
                called_.Read(function, MaterialCalledFunctions::Reader::CreateLambda(collect));
            !read) {
            return Result<void>::Failure(read.Error());
        }
    }

    // Scalar를 먼저 모은다. 겹친 번호의 기본값이 UE와 같아진다.
    for (const MaterialParameterEntry& parameter : parameters) {
        if (parameter.type != MaterialParameterType::Scalar) {
            continue;
        }

        if (auto added = AddPrimitiveDataSlot(allocator_, parameter, 0, {}, out); !added) {
            return added;
        }
    }

    for (const MaterialParameterEntry& parameter : parameters) {
        if (parameter.type != MaterialParameterType::Vector) {
            continue;
        }

        for (usize channel = 0; channel < material::MaterialParameterComponents; ++channel) {
            if (auto added = AddPrimitiveDataSlot(allocator_, parameter, channel,
                                                  PrimitiveDataChannels[channel], out);
                !added) {
                return added;
            }
        }
    }

    FinishPrimitiveDataSlots(out);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
