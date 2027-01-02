#include <HlodBuild/MakeHlodActor.h>

#include "HlodBuildLog.h"
#include "HlodShearSplit.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodInstancedStaticMeshComponent.generated.h>
#include <Hlod/HlodInstancedStaticMeshComponent.h>
#include <Object/ConstructionContext.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Serialization/Record.h>
#include <World/ComponentCreateOptions.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks {

namespace {

constexpr StringView NoCollisionProfile = "NoCollision";
constexpr StringView MinDistanceField = "instanceMinDrawDistance";
constexpr StringView EndDistanceField = "instanceEndCullDistance";

// 설정 record를 만들 Component의 것으로 바꾼 것이다.
struct StandInSettings {
    explicit StandInSettings(Allocator& allocator) noexcept : record(allocator) {
    }

    // 비면 클래스 기본값 그대로다.
    Array<uint8> record;
    // 정적 메시일 때 되돌릴 그리기 거리(cm)다.
    float minDistance = 0.0f;
    float endDistance = 0.0f;
};

const FieldSchema* FindFieldNamed(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> shown = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(shown.Data(), shown.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

bool HasField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return true;
        }
    }

    return false;
}

Result<float> ReadDistance(RecordReader& record, const TypeSchema& schema,
                           StringView name) noexcept {
    using Out = Result<float>;
    const FieldSchema* field = FindFieldNamed(schema, name);
    if (field == nullptr) {
        // 필드 이름이 바뀌었는데 여기를 고치지 않은 것이다.
        return Out::Failure(ErrorCode::NotFound);
    }

    auto found = record.Find(field->id);
    if (!found) {
        return Out::Failure(found.Error());
    }

    if (found.Value().wireType != static_cast<uint32>(WireType::I64)) {
        return Out::Failure(ErrorCode::TypeMismatch);
    }

    auto reader = record.OpenValue(found.Value());
    if (!reader) {
        return Out::Failure(reader.Error());
    }

    auto value = reader.Value().ReadI64();
    return value ? Out::Success(static_cast<float>(value.Value())) : Out::Failure(value.Error());
}

// 소스의 record는 InstancedStaticMeshComponent(스플라인은 SplineMeshComponent)의 것이다. 값을
// 쓰려면 만들 클래스의 record여야 하므로 그 클래스에 있는 필드만 옮겨 담는다.
Result<void> ConvertSettings(Allocator& allocator, TypeRegistry& types, TypeId made,
                             Span<const uint8> source, StandInSettings& out) noexcept {
    if (source.IsEmpty()) {
        return Result<void>::Success();
    }

    const TypeId from = made == GeneratedType<SplineMeshComponent>::Id()
                            ? made
                            : GeneratedType<InstancedStaticMeshComponent>::Id();
    auto sourceType = types.Acquire(from);
    auto madeType = types.Acquire(made);
    if (!sourceType || !madeType) {
        return Result<void>::Failure(!sourceType ? sourceType.Error() : madeType.Error());
    }

    const TypeSchema& sourceSchema = sourceType.Value().Schema();
    const TypeSchema& schema = madeType.Value().Schema();
    auto reader = RecordReader::Open(allocator, source, sourceSchema.id, sourceSchema.version,
                                     sourceSchema.version);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    RecordBuilder builder(allocator, schema.id, schema.version);
    for (usize index = 0, count = reader.Value().FieldCount(); index < count; ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        if (!HasField(schema, field.Value().id)) {
            continue;
        }

        if (auto added =
                builder.AddField(field.Value().id, field.Value().wireType, field.Value().payload);
            !added) {
            return added;
        }
    }

    auto built = builder.Build();
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    out.record = Move(built.Value());
    if (made != GeneratedType<StaticMeshComponent>::Id()) {
        return Result<void>::Success();
    }

    auto nearest = ReadDistance(reader.Value(), sourceSchema, MinDistanceField);
    auto farthest = ReadDistance(reader.Value(), sourceSchema, EndDistanceField);
    if (!nearest || !farthest) {
        return Result<void>::Failure(!nearest ? nearest.Error() : farthest.Error());
    }

    out.minDistance = nearest.Value();
    out.endDistance = farthest.Value();
    return Result<void>::Success();
}

// 만들 클래스다. 프로젝트의 파생 클래스는 게임 동작을 가질 수 있어 쓰지 않는다.
Result<TypeId> ChooseComponentType(TypeRegistry& types,
                                   const HlodOutputComponent& component) noexcept {
    using Out = Result<TypeId>;
    if (component.shape == HlodOutputShape::Instances) {
        return Out::Success(GeneratedType<HlodInstancedStaticMeshComponent>::Id());
    }

    if (component.shape == HlodOutputShape::StaticMesh) {
        return Out::Success(GeneratedType<StaticMeshComponent>::Id());
    }

    auto source = types.Acquire(component.type);
    if (!source) {
        return Out::Failure(source.Error());
    }

    if (source.Value().IsNativeA(NativeTypeKey<SplineMeshComponent>())) {
        return Out::Success(GeneratedType<SplineMeshComponent>::Id());
    }

    // 인스턴스별 값과 씨앗은 정적 메시에 둘 곳이 없다.
    return Out::Success(source.Value().IsNativeA(NativeTypeKey<InstancedStaticMeshComponent>())
                            ? GeneratedType<HlodInstancedStaticMeshComponent>::Id()
                            : GeneratedType<StaticMeshComponent>::Id());
}

// 공개 전 Component에 설정을 쓴다.
struct SettingsStage {
    Allocator& allocator;
    Span<const uint8> record;

    static Result<void> Prepare(ConstructionContext& context, ObjectHandle staged,
                                void* user) noexcept {
        const auto& self = *static_cast<const SettingsStage*>(user);
        PartialRecordReferences references;
        // 소스의 record에는 객체 참조가 없다.
        references.resolve = [](uint32, bool, void*) noexcept {
            return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
        };
        return ApplyPartialRecord(self.allocator, context, staged, self.record, references);
    }
};

// HlodActor 하나를 채운다.
class StandInWriter {
public:
    StandInWriter(Allocator& allocator, World& world, ObjectHandle actor, ObjectHandle root,
                  bool castShadow) noexcept
        : allocator_(allocator), world_(world), actor_(actor), root_(root),
          castShadow_(castShadow) {
    }

    Result<void> Add(const HlodOutputComponent& component, usize index) noexcept;

private:
    Result<ObjectHandle> Create(TypeId type, StringView prefix, usize index,
                                Span<const uint8> record) noexcept;
    Result<void> Place(ObjectHandle component, ObjectHandle parent, const Transform& at) noexcept;
    // 행렬 하나의 자리에 둔다. shear가 있으면 부모를 하나 더 만든다.
    Result<void> PlaceMatrix(ObjectHandle component, const Mat4d& world, usize index) noexcept;
    Result<void> ApplyValues(ObjectHandle component, const HlodOutputComponent& source,
                             const StandInSettings& settings) noexcept;
    Result<void> AddInstances(ObjectHandle component, const HlodOutputComponent& source) noexcept;

    Allocator& allocator_;
    World& world_;
    ObjectHandle actor_;
    ObjectHandle root_;
    bool castShadow_;
};

Result<ObjectHandle> StandInWriter::Create(TypeId type, StringView prefix, usize index,
                                           Span<const uint8> record) noexcept {
    auto name = TryFormat(allocator_, "{}_{}", prefix, static_cast<uint64>(index));
    if (!name) {
        return Result<ObjectHandle>::Failure(name.Error());
    }

    SettingsStage stage{allocator_, record};
    ComponentCreateOptions options;
    options.name = name.Value().View();
    if (!record.IsEmpty()) {
        options.prepare = &SettingsStage::Prepare;
        options.user = &stage;
    }

    return world_.AddComponent(actor_, type, options);
}

Result<void> StandInWriter::Place(ObjectHandle component, ObjectHandle parent,
                                  const Transform& at) noexcept {
    return world_.With<SceneComponent>(component,
                                       [&](SceneComponent& value) noexcept -> Result<void> {
                                           // root가 Static이라 Movable이면 떨어진다.
                                           value.SetMobility(ComponentMobility::Static);
                                           if (auto attached = value.AttachTo(parent); !attached) {
                                               return attached;
                                           }

                                           return value.SetRelativeTransform(at);
                                       });
}

Result<void> StandInWriter::PlaceMatrix(ObjectHandle component, const Mat4d& world,
                                        usize index) noexcept {
    auto simple = Transform::TryFromMatrix(world);
    if (simple) {
        return Place(component, root_, simple.Value());
    }

    if (simple.Error() != ErrorCode::Unsupported) {
        return Result<void>::Failure(simple.Error());
    }

    auto split = hlod_build::SplitHlodShear(world);
    if (!split) {
        return Result<void>::Failure(split.Error());
    }

    auto frame = Create(GeneratedType<SceneComponent>::Id(), "Frame", index, {});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    if (auto placed = Place(frame.Value(), root_, split.Value().parent); !placed) {
        return placed;
    }

    return Place(component, frame.Value(), split.Value().child);
}

Result<void> StandInWriter::ApplyValues(ObjectHandle component, const HlodOutputComponent& source,
                                        const StandInSettings& settings) noexcept {
    return world_.With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            value.SetCanEverAffectNavigation(false);
            value.SetGenerateOverlapEvents(false);
            if (auto set = value.SetCollisionProfileName(NoCollisionProfile); !set) {
                return set;
            }

            if (!castShadow_) {
                value.SetCastShadow(false);
            }

            value.SetHlodBatching(source.batching);
            value.SetDisallowNanite(source.disallowPolyte);
            if (auto set = value.SetForcedLodModel(source.forcedLodModel); !set) {
                return set;
            }

            if (settings.minDistance > 0.0f) {
                if (auto set = value.SetMinDrawDistance(settings.minDistance); !set) {
                    return set;
                }
            }

            if (settings.endDistance > 0.0f) {
                if (auto set = value.SetDesiredMaxDrawDistance(settings.endDistance); !set) {
                    return set;
                }
            }

            SoftObjectRef<StaticMesh> mesh(allocator_);
            if (auto set = mesh.TryAssign(source.mesh, StringView()); !set) {
                return set;
            }

            if (auto set = value.SetStaticMesh(mesh); !set) {
                return set;
            }

            // 그 뒤의 슬롯은 소스에서도 그려지지 않았다.
            const usize slots = source.materials.Size() < ComponentMaterialSlotCount
                                    ? source.materials.Size()
                                    : usize{ComponentMaterialSlotCount};
            SoftObjectRef<MaterialBase> material(allocator_);
            for (usize slot = 0; slot < slots; ++slot) {
                if (source.materials[slot].IsNull()) {
                    continue;
                }

                if (auto set = material.TryAssign(source.materials[slot], StringView()); !set) {
                    return set;
                }

                if (auto set = value.SetMaterial(static_cast<int32>(slot), material); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
}

Result<void> StandInWriter::AddInstances(ObjectHandle component,
                                         const HlodOutputComponent& source) noexcept {
    Array<Transform> places(allocator_);
    if (source.shape == HlodOutputShape::Copy) {
        // 자리는 Component가 가진다. 인스턴스는 shear를 담지 못한다.
        if (auto added = places.TryPushBack(Transform{}); !added) {
            return added;
        }
    } else {
        for (const Mat4d& world : source.instances) {
            auto place = Transform::TryFromMatrix(world);
            if (!place) {
                return Result<void>::Failure(place.Error());
            }

            if (auto added = places.TryPushBack(place.Value()); !added) {
                return added;
            }
        }
    }

    return world_.With<InstancedStaticMeshComponent>(
        component, [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            value.SetInstancingRandomSeed(source.randomSeed);
            if (auto sized = value.SetNumCustomDataFloats(source.customFloats); !sized) {
                return sized;
            }

            if (auto added = value.AddInstances(places.View()); !added) {
                return added;
            }

            return source.customFloats == 0
                       ? Result<void>::Success()
                       : value.SetCustomDataRange(0, static_cast<int32>(places.Size()) - 1,
                                                  source.customData.View());
        });
}

Result<void> StandInWriter::Add(const HlodOutputComponent& component, usize index) noexcept {
    const bool isMany = component.shape == HlodOutputShape::Instances;
    if (component.instances.IsEmpty() || (!isMany && component.instances.Size() != 1)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TypeRegistry& types = world_.Objects().Types();
    auto type = ChooseComponentType(types, component);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    StandInSettings settings(allocator_);
    if (auto converted =
            ConvertSettings(allocator_, types, type.Value(), component.settings.View(), settings);
        !converted) {
        return converted;
    }

    auto made = Create(type.Value(), "Mesh", index, settings.record.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto done = isMany ? Place(made.Value(), root_, Transform{})
                       : PlaceMatrix(made.Value(), component.instances[0], index);
    if (done) {
        done = ApplyValues(made.Value(), component, settings);
    }

    if (done && type.Value() == GeneratedType<HlodInstancedStaticMeshComponent>::Id()) {
        done = AddInstances(made.Value(), component);
    }

    return done;
}

Result<void> FillActor(Allocator& allocator, World& world, ObjectHandle actor,
                       const HlodActorRequest& request) noexcept {
    ObjectHandle root;
    auto prepared = world.With<HlodActor>(actor, [&](HlodActor& value) noexcept -> Result<void> {
        value.stage = request.stage;
        root = value.RootComponent();
        return value.SetActorHiddenInGame(true);
    });
    if (!prepared) {
        return prepared;
    }

    StandInWriter writer(allocator, world, actor, root, request.castShadow);
    for (usize index = 0; index < request.components.Size(); ++index) {
        if (auto added = writer.Add(request.components[index], index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<ObjectHandle> MakeHlodActor(Allocator& allocator, World& world,
                                   const HlodActorRequest& request) noexcept {
    SpawnParams params;
    params.level = request.level;
    params.entityGuid = request.entity;
    auto actor = world.SpawnActor<HlodActor>(params);
    if (!actor) {
        Log::Error(LogHlodBuild, "HLOD actor {Entity} could not be created: {Error}",
                   request.entity, ErrorCodeName(actor.Error()));
        return actor;
    }

    if (auto filled = FillActor(allocator, world, actor.Value(), request); !filled) {
        Log::Error(LogHlodBuild, "The components of HLOD actor {Entity} could not be made: {Error}",
                   request.entity, ErrorCodeName(filled.Error()));
        (void)world.DestroyActor(actor.Value());
        return Result<ObjectHandle>::Failure(filled.Error());
    }

    return actor;
}

} // namespace rocks
