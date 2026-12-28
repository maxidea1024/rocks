#pragma once

#include <ControlRig/RigControlValueProperties.generated.h>
#include <ControlRig/RigParentTargetProperties.generated.h>
#include <ControlRig/RigParentWeightProperties.generated.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRig/RigPinCountProperties.h>
#include <ControlRig/RigSpaceValueProperties.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TestSupport/Test.h>

namespace rocks::rig_test {

// 시험하는 노드의 속성이다. 필드 하나를 고친 것이고 나머지는 기본값이다.
struct RigNodeSettings {
    RigNodeSettings() noexcept = default;

    // 핀의 수다. 0이면 기본값이다.
    RigNodeSettings(uint32 count) noexcept {
        if (count != 0) {
            Write(GeneratedType<RigPinCountProperties>::Schema(),
                  [count](nodegraph::NodePropertyWriter& writer) noexcept {
                      return writer.WriteInteger("count", count);
                  });
        }
    }

    RigNodeSettings(RigControlValueType type) noexcept {
        WriteEnum(GeneratedType<RigControlValueProperties>::Schema(), "type", type);
    }

    RigNodeSettings(RigSpaceValueType type) noexcept {
        WriteEnum(GeneratedType<RigSpaceValueProperties>::Schema(), "type", type);
    }

    RigNodeSettings(RigParentTarget target) noexcept {
        WriteEnum(GeneratedType<RigParentTargetProperties>::Schema(), "target", target);
    }

    // Set Parent Weights의 Per Component다.
    static RigNodeSettings PerComponent() noexcept {
        RigNodeSettings settings;
        settings.Write(GeneratedType<RigParentWeightProperties>::Schema(),
                       [](nodegraph::NodePropertyWriter& writer) noexcept {
                           return writer.WriteBool("isPerComponent", true);
                       });
        return settings;
    }

    Span<const uint8> View() const noexcept {
        return bytes_.View();
    }

private:
    static Allocator& SharedAllocator() noexcept {
        static SystemAllocator allocator;
        return allocator;
    }

    template <typename T>
    void WriteEnum(const TypeSchema& schema, StringView field, T value) noexcept {
        Write(schema, [field, value](nodegraph::NodePropertyWriter& writer) noexcept {
            return writer.WriteEnum(field, value);
        });
    }

    template <typename Fill>
    void Write(const TypeSchema& schema, Fill fill) noexcept {
        nodegraph::NodePropertyWriter writer(SharedAllocator(), schema);
        CHECK(fill(writer));
        auto bytes = writer.Finish();
        CHECK(bytes);
        if (bytes) {
            bytes_ = Move(bytes.Value());
        }
    }

    Array<uint8> bytes_ = Array<uint8>(SharedAllocator());
};

} // namespace rocks::rig_test
