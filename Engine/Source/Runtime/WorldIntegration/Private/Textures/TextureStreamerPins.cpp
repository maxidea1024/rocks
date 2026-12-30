#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TextureStreaming/TextureGroupLimits.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

// 텍스처의 pin이다(Docs/Design/TextureStreaming 5.10.4절). 승인은 상주 계획이 하고
// (ResidencyPins.cpp) 여기서는 pin의 목록과 결정을 갖는다.
namespace rocks {

Result<TexturePinId> TextureStreamer::Pin(const TexturePinDesc& desc) noexcept {
    using Pinned = Result<TexturePinId>;
    if (desc.texture.IsNull() || desc.mips == 0) {
        return Pinned::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Pinned::Failure(ErrorCode::ShuttingDown);
    }

    PinRow row;
    row.desc = desc;
    row.framesLeft = desc.frames;
    DecideFixedPin(row);
    auto added = pins_.TryAdd(Move(row));
    if (!added) {
        return Pinned::Failure(added.Error());
    }

    ++changeSerial_;
    return Pinned::Success(TexturePinId{added.Value()});
}

void TextureStreamer::Unpin(TexturePinId pin) noexcept {
    if (pins_.Find(pin.slot) != nullptr) {
        (void)pins_.TryRemove(pin.slot);
        ++changeSerial_;
    }
}

const TexturePinDesc* TextureStreamer::FindPin(TexturePinId pin) const noexcept {
    const PinRow* row = pins_.Find(pin.slot);
    return row != nullptr ? &row->desc : nullptr;
}

TexturePinStatus TextureStreamer::PinStatus(TexturePinId pin) const noexcept {
    TexturePinStatus status;
    const PinRow* row = pins_.Find(pin.slot);
    if (row == nullptr) {
        return status;
    }

    status.state = TexturePinState::Waiting;
    status.wasApproved = row->wasApproved;
    const uint32 index = PinnedTexture(*row);
    if (index == NoIndex || !(row->decided.slot == textures_.HandleAt(index))) {
        return status;
    }

    status.mips = row->mips;
    if (row->failed) {
        status.state = TexturePinState::Failed;
    } else if (!row->approved) {
        status.state = TexturePinState::Rejected;
    } else {
        // 곧 내려갈 mip은 세지 않는다.
        status.state = KeptMipsOf(textures_.ElementAt(index)) >= row->mips
                           ? TexturePinState::Ready
                           : TexturePinState::Loading;
    }

    return status;
}

uint32 TextureStreamer::PinnedTexture(const PinRow& pin) const noexcept {
    const uint32* asset = assetIndices_.Find(pin.desc.texture);
    return asset != nullptr ? IndexOf(assets_.ElementAt(*asset).primary) : NoIndex;
}

void TextureStreamer::DecideFixedPin(PinRow& pin) const noexcept {
    const uint32 index = PinnedTexture(pin);
    const uint32 target = index != NoIndex ? FixedTarget(textures_.ElementAt(index)) : 0;
    if (target == 0) {
        return;
    }

    // 계획의 답과 같은 뜻이 되게 한다: 요구는 선택 mip까지 세어 자르고, 읽지 못한 mip이 들었으면
    // 실패다.
    const TextureRow& row = textures_.ElementAt(index);
    const streaming::StreamingTextureDesc& plan = row.desc.plan;
    const uint32 reachable = plan.optionalMipsAvailable
                                 ? streaming::SelectTextureMipLimit(row.desc.group, groupLevels_)
                                       .Apply(plan.mipCount, plan.residentTailMips)
                                 : RequiredMips(row);
    pin.decided = StreamedTextureId{textures_.HandleAt(index)};
    pin.mips = math::Min(pin.desc.mips, reachable);
    const bool missing = KeptMipsOf(row) < pin.mips;
    pin.failed =
        missing && (row.fixedFailed || (row.optionalFailed && pin.mips > RequiredMips(row)));
    pin.approved = !pin.failed && (!missing || pin.mips <= target);
    pin.wasApproved = pin.wasApproved || pin.approved;
}

void TextureStreamer::StepPins() noexcept {
    for (usize index = 0; index < pins_.SlotCount(); ++index) {
        PinRow* pin = pins_.FindAt(index);
        if (pin == nullptr) {
            continue;
        }

        if (pin->desc.frames != 0) {
            if (pin->framesLeft == 0) {
                Unpin(TexturePinId{pins_.HandleAt(index)});
                continue;
            }

            --pin->framesLeft;
        }

        DecideFixedPin(*pin);
    }
}

bool TextureStreamer::ListCyclePins() noexcept {
    cyclePins_.Clear();
    cyclePinOwners_.Clear();
    if (!cyclePins_.TryEnsureCapacity(pins_.Size()) ||
        !cyclePinOwners_.TryEnsureCapacity(pins_.Size())) {
        return false;
    }

    for (usize index = 0; index < pins_.SlotCount(); ++index) {
        const PinRow* pin = pins_.FindAt(index);
        const uint32 texture = pin != nullptr ? PinnedTexture(*pin) : NoIndex;
        if (texture == NoIndex || !textures_.ElementAt(texture).planned) {
            continue;
        }

        (void)cyclePins_.TryPushBack(
            streaming::ResidencyPin{.texture = textures_.ElementAt(texture).planHandle,
                                    .mips = pin->desc.mips,
                                    .priority = pin->desc.priority,
                                    .approved = pin->approved});
        (void)cyclePinOwners_.TryPushBack(
            CyclePin{.pin = TexturePinId{pins_.HandleAt(index)},
                     .texture = StreamedTextureId{textures_.HandleAt(texture)}});
    }

    return true;
}

void TextureStreamer::CollectPins() noexcept {
    const Span<const streaming::ResidencyPinResult> results = planner_.PinResults();
    for (usize index = 0; index < results.Size(); ++index) {
        // 계산이 도는 동안 놓았을 수 있다.
        PinRow* pin = pins_.Find(cyclePinOwners_[index].pin.slot);
        if (pin != nullptr) {
            const streaming::ResidencyPinResult& result = results[index];
            pin->decided = cyclePinOwners_[index].texture;
            pin->mips = result.mips;
            pin->approved = result.approved;
            pin->failed = result.failed;
            pin->wasApproved = pin->wasApproved || result.approved;
        }
    }
}

} // namespace rocks
