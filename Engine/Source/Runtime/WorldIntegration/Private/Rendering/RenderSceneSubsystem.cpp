#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::RenderSceneSubsystem)

namespace rocks {

namespace {

inline constexpr LogCategory LogRenderScene{"WorldIntegration.RenderScene"};

template <class T>
Result<Span<const T>> CopyToArena(FrameArena& arena, Span<const T> source) noexcept {
    if (source.IsEmpty()) {
        return Result<Span<const T>>::Success(Span<const T>{});
    }

    auto copied = arena.TryNewArray<T>(source.Size());
    if (!copied) {
        return Result<Span<const T>>::Failure(copied.Error());
    }

    for (usize index = 0; index < source.Size(); ++index) {
        copied.Value()[index] = source[index];
    }

    return Result<Span<const T>>::Success(Span<const T>(copied.Value().Data(), source.Size()));
}

} // namespace

RenderSceneSubsystem::RenderSceneSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), primitives_(allocator), freePrimitives_(allocator),
      instanceGenerations_(allocator), freeInstances_(allocator), removes_(allocator) {
}

RenderSceneSubsystem::~RenderSceneSubsystem() noexcept = default;

WorldSubsystemType RenderSceneSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<RenderSceneSubsystem>();
    type.name = "RenderScene";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<RenderSceneSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> RenderSceneSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    // 엔진 연결은 Initialize에서만 찾을 수 있다(조회 창 — Deinitialize에서는 닫혀 있다).
    if (auto* engine = GetEngineSubsystem<RenderSceneEngineSubsystem>(world)) {
        return AttachConnection(engine->Connection());
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    (void)AttachConnection(nullptr);
    world_ = nullptr;
}

Result<void> RenderSceneSubsystem::AttachConnection(RenderSceneConnection* connection) noexcept {
    if (connection == connection_) {
        return Result<void>::Success();
    }

    if (connection_ != nullptr) {
        // 남은 프리미티브의 사용을 놓고 연결에서 뗀다(장면 제거는 연결이 다음 프레임에 알린다).
        for (Primitive& primitive : primitives_) {
            if (primitive.state != PrimitiveState::Free) {
                ReleaseUses(primitive);
                primitive.state = PrimitiveState::Free;
            }
        }

        removes_.Clear();
        removesInFlight_ = 0;
        connection_->RemoveWorld(*this);
        connection_ = nullptr;
    }

    if (connection == nullptr) {
        return Result<void>::Success();
    }

    auto added = connection->AddWorld(*this);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    connection_ = connection;
    scene_ = added.Value();
    defaultSent_ = false;
    defaultInFlight_ = false;
    // 월드가 연결보다 먼저 생겼으면(호스트가 lane을 엔진 초기화 뒤에 연다) 이미 등록된 정적 메시
    // 컴포넌트는 프리미티브 없이 Render 상태를 가졌다 — 다시 만들게 표시한다(다음 PreRender).
    if (world_ != nullptr) {
        world_->ForEachActor([this](ObjectHandle actor) noexcept {
            ObjectHandle components[RenderSceneRescanComponents];
            auto count = world_->GetComponents(actor, Span<ObjectHandle>(components));
            const usize visible =
                count ? (count.Value() < RenderSceneRescanComponents ? count.Value()
                                                                     : RenderSceneRescanComponents)
                      : 0;
            if (count && count.Value() > RenderSceneRescanComponents) {
                Log::Warning(LogRenderScene,
                             "Actor has {Count} components; only the first {Limit} are added to "
                             "the render scene on a late connection",
                             static_cast<uint64>(count.Value()),
                             static_cast<uint64>(RenderSceneRescanComponents));
            }

            for (usize index = 0; index < visible; ++index) {
                (void)world_->With<StaticMeshComponent>(
                    components[index], [](StaticMeshComponent& component) noexcept {
                        (void)component.MarkSystemStateDirty(SystemStateKind::Render);
                    });
            }
        });
    }

    return Result<void>::Success();
}

Result<RenderPrimitiveId> RenderSceneSubsystem::AddPrimitive(ObjectHandle component) noexcept {
    if (connection_ == nullptr) {
        return Result<RenderPrimitiveId>::Success(RenderPrimitiveId{});
    }

    uint32 index = 0;
    if (!freePrimitives_.IsEmpty()) {
        index = freePrimitives_[freePrimitives_.Size() - 1];
        (void)freePrimitives_.TryPopBack();
    } else {
        auto added = primitives_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<RenderPrimitiveId>::Failure(added.Error());
        }

        index = static_cast<uint32>(primitives_.Size() - 1);
    }

    Primitive& primitive = primitives_[index];
    const uint32 generation = primitive.generation + 1;
    primitive = Primitive(allocator_);
    primitive.generation = generation;
    primitive.state = PrimitiveState::Pending;
    primitive.component = component;
    return Result<RenderPrimitiveId>::Success(RenderPrimitiveId{SlotHandle{index, generation}});
}

RenderSceneSubsystem::Primitive* RenderSceneSubsystem::Find(RenderPrimitiveId primitive) noexcept {
    if (primitive.IsNull() || primitive.slot.index >= primitives_.Size()) {
        return nullptr;
    }

    Primitive& entry = primitives_[primitive.slot.index];
    return entry.state != PrimitiveState::Free && entry.generation == primitive.slot.generation
               ? &entry
               : nullptr;
}

void RenderSceneSubsystem::RemovePrimitive(RenderPrimitiveId id) noexcept {
    Primitive* primitive = Find(id);
    if (primitive == nullptr) {
        return;
    }

    if (connection_ != nullptr && connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderScene, "A render primitive was removed between BuildFrame and Commit");
    }

    if (primitive->state == PrimitiveState::Live) {
        if (primitive->addSent) {
            if (!removes_.TryPushBack(primitive->instance)) {
                // 제거를 잃으면 렌더러에 인스턴스가 남는다 — 계약을 지킬 수 없다.
                Log::Fatal(LogRenderScene, "Render scene could not queue an instance removal");
            }
        }

        // 인스턴스 index는 바로 다시 쓴다(렌더러는 제거를 추가보다 먼저 적용한다 — 23.4절).
        (void)freeInstances_.TryPushBack(primitive->instance.slot.index);
    }

    ReleaseUses(*primitive);
    primitive->state = PrimitiveState::Free;
    (void)freePrimitives_.TryPushBack(id.slot.index);
}

void RenderSceneSubsystem::MarkTransformDirty(RenderPrimitiveId id) noexcept {
    if (Primitive* primitive = Find(id); primitive != nullptr) {
        primitive->transformDirty = true;
    }
}

void RenderSceneSubsystem::ReleaseUses(Primitive& primitive) noexcept {
    if (connection_ == nullptr) {
        return;
    }

    if (primitive.materialsUsed) {
        for (const AssetId material : primitive.materials) {
            connection_->UnuseMaterial(material);
        }

        primitive.materials.Clear();
        primitive.materialIds.Clear();
        primitive.materialsUsed = false;
    }

    if (primitive.meshUsed) {
        connection_->UnuseMesh(primitive.mesh);
        primitive.meshUsed = false;
    }
}

Result<render::RenderInstanceId> RenderSceneSubsystem::AllocateInstance() noexcept {
    uint32 index = 0;
    if (!freeInstances_.IsEmpty()) {
        index = freeInstances_[freeInstances_.Size() - 1];
        (void)freeInstances_.TryPopBack();
    } else {
        if (instanceGenerations_.Size() >= render::RenderIdIndexLimit) {
            return Result<render::RenderInstanceId>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = instanceGenerations_.TryPushBack(0); !pushed) {
            return Result<render::RenderInstanceId>::Failure(pushed.Error());
        }

        index = static_cast<uint32>(instanceGenerations_.Size() - 1);
    }

    const uint32 generation = ++instanceGenerations_[index];
    return Result<render::RenderInstanceId>::Success(
        render::RenderInstanceId{SlotHandle{index, generation}});
}

Result<void> RenderSceneSubsystem::Prepare() noexcept {
    if (connection_ == nullptr || world_ == nullptr) {
        return Result<void>::Success();
    }

    for (Primitive& primitive : primitives_) {
        if (primitive.state == PrimitiveState::Pending) {
            PreparePrimitive(primitive);
        }
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::PreparePrimitive(Primitive& primitive) noexcept {
    ++primitive.waitFrames;
    bool ready = false;
    (void)world_->With<StaticMeshComponent>(
        primitive.component, [&](StaticMeshComponent& component) noexcept {
            const AssetId mesh = component.GetStaticMesh().asset;
            if (mesh.IsNull()) {
                return;
            }

            if (!primitive.meshUsed) {
                auto used = connection_->UseMesh(mesh);
                if (!used) {
                    return;
                }

                primitive.mesh = mesh;
                primitive.meshId = used.Value();
                primitive.meshUsed = true;
            }

            StaticMeshRenderInfo info;
            if (!connection_->FindMesh(mesh, info) || info.desc == nullptr ||
                !component.HasLoadedMeshInfo()) {
                return;
            }

            // section 머티리얼(override 또는 메시 슬롯 — UE GetMaterial 순서)을 정한다.
            if (!primitive.materialsUsed) {
                const usize sections = info.sectionMaterialIndices.Size();
                if (!primitive.materials.TryResize(sections) ||
                    !primitive.materialIds.TryResize(sections)) {
                    return;
                }

                for (usize section = 0; section < sections; ++section) {
                    const AssetId material =
                        component.RenderMaterialAsset(info.sectionMaterialIndices[section]);
                    auto used = connection_->UseMaterial(material);
                    if (!used) {
                        Log::Warning(LogRenderScene,
                                     "Material {Asset} could not be requested for rendering "
                                     "({Error}); the section is drawn with the engine default "
                                     "material",
                                     material, ErrorCodeName(used.Error()));
                    }

                    primitive.materials[section] = used ? material : AssetId{};
                    primitive.materialIds[section] =
                        used ? used.Value() : render::RenderMaterialId{};
                }

                primitive.materialsUsed = true;
            }

            for (usize section = 0; section < primitive.materials.Size(); ++section) {
                const AssetId material = primitive.materials[section];
                if (material.IsNull()) {
                    continue;
                }

                MaterialRenderInfo materialInfo;
                if (!connection_->FindMaterial(material, materialInfo)) {
                    return;
                }

                if (materialInfo.state == MaterialRenderState::Failed) {
                    // 실패한 머티리얼은 null로 바꾼다(렌더러가 기본 머티리얼로 그린다).
                    Log::Warning(LogRenderScene,
                                 "Material {Asset} could not be used for rendering; the section "
                                 "is drawn with the engine default material",
                                 material);
                    connection_->UnuseMaterial(material);
                    primitive.materials[section] = AssetId{};
                    primitive.materialIds[section] = render::RenderMaterialId{};
                    continue;
                }

                if (materialInfo.state != MaterialRenderState::Ready) {
                    return;
                }
            }

            ready = true;
        });

    if (!ready) {
        if (primitive.waitFrames > RenderSceneLongWaitFrames && !primitive.waitReported) {
            primitive.waitReported = true;
            Log::Info(LogRenderScene,
                      "A static mesh primitive has waited {Frames} frames for its mesh or "
                      "materials (mesh {Asset})",
                      static_cast<uint64>(primitive.waitFrames), primitive.mesh);
        }

        return;
    }

    auto instance = AllocateInstance();
    if (!instance) {
        return;
    }

    primitive.instance = instance.Value();
    primitive.state = PrimitiveState::Live;
    primitive.addSent = false;
    primitive.transformDirty = false;
}

Result<void> RenderSceneSubsystem::BuildChanges(FrameArena& arena,
                                                render::SceneChangeList& out) noexcept {
    out = render::SceneChangeList{};
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    usize addCount = 0;
    usize moveCount = 0;
    for (const Primitive& primitive : primitives_) {
        if (primitive.state != PrimitiveState::Live) {
            continue;
        }

        addCount += primitive.addSent ? 0u : 1u;
        moveCount += primitive.addSent && primitive.transformDirty ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderInstanceAdd>(addCount);
    auto moves = arena.TryNewArray<render::RenderInstanceTransform>(moveCount);
    if (!adds || !moves) {
        return Result<void>::Failure(!adds ? adds.Error() : moves.Error());
    }

    usize add = 0;
    usize move = 0;
    for (Primitive& primitive : primitives_) {
        if (primitive.state != PrimitiveState::Live) {
            continue;
        }

        // 메시·머티리얼 추가가 렌더러에 갔거나 이번 packet에 실린 인스턴스만 추가한다(방어 — 리뷰).
        bool sendable = connection_ == nullptr || connection_->IsMeshSendable(primitive.mesh);
        for (const AssetId material : primitive.materials) {
            sendable =
                sendable && (connection_ == nullptr || connection_->IsMaterialSendable(material));
        }

        const bool needsAdd = !primitive.addSent && sendable;
        const bool needsMove = primitive.addSent && primitive.transformDirty;
        if (!needsAdd && !needsMove) {
            continue;
        }

        Mat4d matrix;
        Vec3d location;
        (void)world_->With<StaticMeshComponent>(primitive.component,
                                                [&](StaticMeshComponent& component) noexcept {
                                                    matrix = component.WorldMatrix();
                                                    location = component.WorldLocation();
                                                });
        if (needsAdd) {
            auto materials =
                CopyToArena<render::RenderMaterialId>(arena, primitive.materialIds.View());
            if (!materials) {
                return Result<void>::Failure(materials.Error());
            }

            render::RenderInstanceAdd& entry = adds.Value()[add++];
            entry.id = primitive.instance;
            entry.desc.mesh = primitive.meshId;
            entry.desc.localToWorld = matrix;
            entry.desc.actorWorldPosition = location;
            entry.desc.sectionMaterials = materials.Value();
            primitive.addInFlight = true;
        } else {
            render::RenderInstanceTransform& entry = moves.Value()[move++];
            entry.id = primitive.instance;
            entry.localToWorld = matrix;
            entry.actorWorldPosition = location;
            primitive.transformInFlight = true;
        }
    }

    auto removes = CopyToArena<render::RenderInstanceId>(arena, removes_.View());
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    removesInFlight_ = removes_.Size();
    out.adds = Span<const render::RenderInstanceAdd>(adds.Value().Data(), add);
    out.transforms = Span<const render::RenderInstanceTransform>(moves.Value().Data(), moveCount);
    out.removes = removes.Value();
    return Result<void>::Success();
}

void RenderSceneSubsystem::Commit(bool accepted) noexcept {
    for (Primitive& primitive : primitives_) {
        if (accepted && primitive.addInFlight) {
            primitive.addSent = true;
            primitive.transformDirty = false;
        }

        if (accepted && primitive.transformInFlight) {
            primitive.transformDirty = false;
        }

        primitive.addInFlight = false;
        primitive.transformInFlight = false;
    }

    if (accepted) {
        // 실은 앞부분만 지운다(BuildChanges 뒤에 쌓인 제거는 남는다).
        Array<render::RenderInstanceId> kept(allocator_);
        for (usize index = removesInFlight_; index < removes_.Size(); ++index) {
            (void)kept.TryPushBack(removes_[index]);
        }

        removes_ = Move(kept);
        defaultSent_ = defaultSent_ || defaultInFlight_;
    }

    removesInFlight_ = 0;
    defaultInFlight_ = false;
}

uint32 RenderSceneSubsystem::LivePrimitives() const noexcept {
    uint32 count = 0;
    for (const Primitive& primitive : primitives_) {
        count += primitive.state == PrimitiveState::Live ? 1u : 0u;
    }

    return count;
}

uint32 RenderSceneSubsystem::PendingPrimitives() const noexcept {
    uint32 count = 0;
    for (const Primitive& primitive : primitives_) {
        count += primitive.state == PrimitiveState::Pending ? 1u : 0u;
    }

    return count;
}

} // namespace rocks
