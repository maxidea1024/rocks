#include <Renderer/RaySceneRecords.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

RaySceneRecords::RaySceneRecords(Allocator& allocator) noexcept
    : values_(allocator), ranges_(allocator, graphics::MaxRayInstanceValue), dirty_(allocator) {
}

Result<bool> RaySceneRecords::Resize(ElementRange& range, uint32 count) noexcept {
    using Out = Result<bool>;
    if (range.count != count) {
        Free(range);
        auto first = ranges_.Allocate(count);
        if (!first) {
            if (first.Error() != ErrorCode::CapacityExceeded) {
                return Out::Failure(first.Error());
            }

            if (!fullReported_) {
                fullReported_ = true;
                Log::Error(LogRenderer,
                           "The ray scene holds at most {Limit} instance sections; instances "
                           "beyond that are not traced (reported once)",
                           graphics::MaxRayInstanceValue);
            }

            return Out::Success(false);
        }

        range = ElementRange{first.Value(), count};
        if (values_.Size() < ranges_.Size()) {
            if (auto sized = values_.TryResize(ranges_.Size()); !sized) {
                Free(range);
                return Out::Failure(sized.Error());
            }
        }
    }

    if (auto reserved = dirty_.Reserve(count); !reserved) {
        Free(range);
        return Out::Failure(reserved.Error());
    }

    return Out::Success(true);
}

void RaySceneRecords::Free(ElementRange& range) noexcept {
    if (range.count != 0) {
        ranges_.Free(range.first, range.count);
    }

    range = ElementRange{};
}

void RaySceneRecords::Set(uint32 index, const shader::ShaderUint4& value) noexcept {
    values_[index] = value;
    (void)dirty_.Mark(index);
}

} // namespace rocks::render
