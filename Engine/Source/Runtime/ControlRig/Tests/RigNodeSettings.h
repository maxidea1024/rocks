#pragma once

#include <ControlRig/RigAddControlProperties.generated.h>
#include <ControlRig/RigAttributeProperties.generated.h>
#include <ControlRig/RigControlValueProperties.generated.h>
#include <ControlRig/RigMetadataProperties.generated.h>
#include <ControlRig/RigModuleMetadataProperties.generated.h>
#include <ControlRig/RigNoiseProperties.generated.h>
#include <ControlRig/RigParentTargetProperties.generated.h>
#include <ControlRig/RigParentWeightProperties.generated.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRig/RigPinCountProperties.h>
#include <ControlRig/RigRandomProperties.generated.h>
#include <ControlRig/RigSpaceValueProperties.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Platform/Memory.h>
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

    RigNodeSettings(RigMetadataType type) noexcept {
        WriteEnum(GeneratedType<RigMetadataProperties>::Schema(), "type", type);
    }

    RigNodeSettings(RigAttributeType type) noexcept {
        WriteEnum(GeneratedType<RigAttributeProperties>::Schema(), "type", type);
    }

    RigNodeSettings(RigRandomType type) noexcept {
        WriteEnum(GeneratedType<RigRandomProperties>::Schema(), "type", type);
    }

    RigNodeSettings(RigNoiseType type) noexcept {
        WriteEnum(GeneratedType<RigNoiseProperties>::Schema(), "type", type);
    }

    RigNodeSettings(RigMetadataType type, RigModuleLevel module) noexcept {
        Write(GeneratedType<RigModuleMetadataProperties>::Schema(),
              [&](nodegraph::NodePropertyWriter& writer) noexcept {
                  CHECK(writer.WriteEnum("type", type));
                  return writer.WriteEnum("module", module);
              });
    }

    // 이미 만든 속성이다.
    explicit RigNodeSettings(Array<uint8>&& bytes) noexcept : bytes_(Move(bytes)) {
    }

    RigNodeSettings(const RigAddControlProperties& control) noexcept {
        Write(GeneratedType<RigAddControlProperties>::Schema(),
              [&control](nodegraph::NodePropertyWriter& writer) noexcept -> Result<void> {
                  const Result<void> written[] = {
                      writer.WriteEnum("type", control.type),
                      writer.WriteEnum("role", control.role),
                      writer.WriteEnum("primaryAxis", control.primaryAxis),
                      writer.WriteEnum("rotationOrder", control.rotationOrder),
                      writer.WriteBool("hasMinimum", control.hasMinimum),
                      writer.WriteBool("hasMaximum", control.hasMaximum),
                  };
                  for (const Result<void>& each : written) {
                      CHECK(each);
                  }

                  return Result<void>::Success();
              });
    }

    // Properties의 필드를 fill이 적는다.
    //
    // 사용 예:
    //   RigNodeSettings::With<RigConstraintProperties>([](auto& writer) noexcept {
    //       CHECK(writer.WriteBool("followsX", false));
    //   });
    template <typename Properties, typename Fill>
    static RigNodeSettings With(Fill fill) noexcept {
        RigNodeSettings settings;
        settings.Write(GeneratedType<Properties>::Schema(),
                       [&fill](nodegraph::NodePropertyWriter& writer) noexcept {
                           fill(writer);
                           return Result<void>::Success();
                       });
        return settings;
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

// 속성의 writer는 유한하지 않은 수를 적지 않는다. Marker를 적고 그 자리를 바꾼다.
inline constexpr float Marker = 12345.75f;

inline RigNodeSettings ReplaceMarker(const RigNodeSettings& settings, float value,
                                     Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryAppend(settings.View()));
    usize found = 0;
    for (usize index = 0; index + sizeof(float) <= bytes.Size(); ++index) {
        if (platform::MemoryCompare(bytes.Data() + index, &Marker, sizeof(float)) == 0) {
            platform::MemoryCopy(bytes.Data() + index, &value, sizeof(float));
            ++found;
        }
    }

    CHECK(found == 1);
    return RigNodeSettings(Move(bytes));
}

} // namespace rocks::rig_test
