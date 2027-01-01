#include <HlodBuild/HlodBuildKey.h>

#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <ObjectSerialization/StructRecord.h>
#include <Object/ObjectRegistry.h>
#include <Serialization/Record.h>
#include <TargetProfiles/TargetProfile.generated.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks {

namespace {

constexpr StringView BuildKeyDomain = "Rocks.Hlod.BuildKey";
constexpr StringView ProfileKeyDomain = "Rocks.Hlod.Profile";

void WriteVector(NuggetKeyWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64(value.x);
    writer.WriteF64(value.y);
    writer.WriteF64(value.z);
}

void WriteBox(NuggetKeyWriter& writer, const Box<double>& box) noexcept {
    WriteVector(writer, box.min);
    WriteVector(writer, box.max);
}

// 아래 셋은 struct의 칸을 structured binding으로 모두 푼다. 칸을 더하면 여기서 컴파일이 깨져 key에
// 넣는 것을 잊지 않는다.
class InputWriter {
public:
    InputWriter(Allocator& allocator, ObjectRegistry& registry, NuggetKeyWriter& writer) noexcept
        : allocator_(allocator), registry_(registry), writer_(writer) {
    }

    void Write(const HlodBuildInput& input) noexcept {
        const auto& [sources, meshes, settings, visibleDistance, bounds] = input;
        writer_.WriteList(sources.Size());
        for (const HlodSource& source : sources) {
            Write(source);
        }

        writer_.WriteList(meshes.Size());
        for (const HlodMeshFacts& mesh : meshes) {
            Write(mesh);
        }

        if (settings == nullptr) {
            writer_.WriteNone();
        } else {
            Write(*settings);
        }

        writer_.WriteF64(visibleDistance);
        WriteBox(writer_, bounds);
    }

private:
    void Write(const HlodSource& source) noexcept {
        const auto& [actor, component, type, batching, builder, mesh, materials, settings,
                     instances, customData, customFloats, randomSeed, bounds, instanced,
                     canInstance, standsAlone, drawnInMainPass, layerOverride, custom] = source;
        writer_.WriteGuid(actor);
        writer_.WriteString(component.View());
        writer_.WriteGuid(type);
        writer_.WriteU32(static_cast<uint32>(batching));
        writer_.WriteString(builder.View());
        writer_.WriteGuid(mesh.value);
        writer_.WriteList(materials.Size());
        for (const AssetId& material : materials) {
            writer_.WriteGuid(material.value);
        }

        writer_.WriteBytes(settings.View());
        writer_.WriteList(instances.Size());
        for (const Mat4d& instance : instances) {
            for (const double value : instance.m) {
                writer_.WriteF64(value);
            }
        }

        writer_.WriteList(customData.Size());
        for (const float value : customData) {
            writer_.WriteF32(value);
        }

        writer_.WriteI64(customFloats);
        writer_.WriteI64(randomSeed);
        WriteBox(writer_, bounds);
        for (const bool value : {instanced, canInstance, standsAlone, drawnInMainPass}) {
            writer_.WriteBool(value);
        }

        writer_.WriteGuid(layerOverride.value);
        Write(custom);
    }

    void Write(const HlodMeshFacts& facts) noexcept {
        const auto& [mesh, content, bounds, lodScreenSizes, hasPolyte] = facts;
        writer_.WriteGuid(mesh.value);
        writer_.WriteDigest(content);
        WriteVector(writer_, bounds.origin);
        WriteVector(writer_, bounds.boxExtent);
        writer_.WriteF64(bounds.sphereRadius);
        writer_.WriteList(lodScreenSizes.Size());
        for (const float size : lodScreenSizes) {
            writer_.WriteF32(size);
        }

        writer_.WriteBool(hasPolyte);
    }

    void Write(const InstancedStruct<>& value) noexcept {
        if (value.IsEmpty()) {
            writer_.WriteNone();
            return;
        }

        auto record = SaveStructRecord(allocator_, registry_, registry_.OwnerAccess(), value.Type(),
                                       value.Data());
        if (!record) {
            writer_.Fail(record.Error());
            return;
        }

        writer_.WriteBytes(record.Value().View());
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    NuggetKeyWriter& writer_;
};

Result<RecordReader> OpenRecord(Allocator& allocator, Span<const uint8> record) noexcept {
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<RecordReader>::Failure(header.Error());
    }

    return RecordReader::Open(allocator, record, header.Value().schema,
                              header.Value().schemaVersion, header.Value().schemaVersion);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// value에서 defaults와 다른 칸을 번호와 함께 적는다. struct인 칸은 안으로 들어가 본다.
Result<void> WriteDifferences(Allocator& allocator, Span<const uint8> value,
                              Span<const uint8> defaults, NuggetKeyWriter& writer) noexcept {
    auto values = OpenRecord(allocator, value);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    auto bases = OpenRecord(allocator, defaults);
    if (!bases) {
        return Result<void>::Failure(bases.Error());
    }

    writer.WriteStructBegin();
    for (;;) {
        auto field = values.Value().Next();
        if (!field) {
            if (field.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(field.Error());
            }

            break;
        }

        auto base = bases.Value().Find(field.Value().id);
        if (!base && base.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(base.Error());
        }

        const bool comparable = base && base.Value().wireType == field.Value().wireType;
        if (comparable && SameBytes(base.Value().payload, field.Value().payload)) {
            continue;
        }

        writer.WriteGuid(field.Value().id);
        if (comparable && field.Value().wireType == static_cast<uint32>(WireType::Record)) {
            if (auto written = WriteDifferences(allocator, field.Value().payload,
                                                base.Value().payload, writer);
                !written) {
                return written;
            }
        } else {
            writer.WriteBytes(field.Value().payload);
        }
    }

    writer.WriteStructEnd();
    return Result<void>::Success();
}

} // namespace

Result<ContentHash> MakeHlodBuildKey(Allocator& allocator, ObjectRegistry& registry,
                                     const HlodBuilder& builder, const HlodBuildInput& input,
                                     bool castShadow, const ContentHash& profile) noexcept {
    NuggetKeyWriter writer;
    writer.WriteString(BuildKeyDomain);
    writer.WriteU32(HlodBuildFormatVersion);
    writer.WriteString(builder.Name());
    writer.WriteU32(builder.Version());
    writer.WriteBool(castShadow);
    writer.WriteDigest(profile);
    InputWriter(allocator, registry, writer).Write(input);
    return writer.Finish();
}

Result<ContentHash> HashHlodProfile(Allocator& allocator, ObjectRegistry& registry,
                                    const TargetProfile& profile) noexcept {
    auto type =
        registry.Types().AcquireValueType(GeneratedType<TargetProfile>::Id(), TypeKind::Struct);
    if (!type) {
        return Result<ContentHash>::Failure(type.Error());
    }

    const ObjectAccessContext access = registry.OwnerAccess();
    auto value = SaveStructRecord(allocator, registry, access, type.Value(), &profile);
    if (!value) {
        return Result<ContentHash>::Failure(value.Error());
    }

    const TargetProfile standard(allocator);
    auto defaults = SaveStructRecord(allocator, registry, access, type.Value(), &standard);
    if (!defaults) {
        return Result<ContentHash>::Failure(defaults.Error());
    }

    NuggetKeyWriter writer;
    writer.WriteString(ProfileKeyDomain);
    if (auto written =
            WriteDifferences(allocator, value.Value().View(), defaults.Value().View(), writer);
        !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    return writer.Finish();
}

} // namespace rocks
