#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// 인스턴스 정적 메시의 인스턴스 body다(Docs/Design/EngineRuntime 43.10절 CM6a3 — 규칙은
// PhysicsModule 13.3절, UE InstancedMeshComponentBodies.cpp·ISM.cpp:4246–4300·:4733).
namespace rocks {

namespace {

constexpr LogCategory LogInstancedStaticMeshPhysics{"WorldIntegration.InstancedStaticMesh"};
// 진단 이름이다(43.10절 — weld 거부).
constexpr char DiagInstancedStaticMeshWeldUnsupported[] = "InstancedStaticMeshWeldUnsupported";
// UE FVector::IsNearlyZero 기본 허용 오차다(UE_KINDA_SMALL_NUMBER — 빈 자리, Bodies.cpp:95–98).
constexpr double EmptySlotScale = 1.0e-4;
// 재구성 실패 Warning의 인스턴스 번호다(13.3절 4 — 특정 인스턴스가 아니다).
constexpr int32 AllInstances = -1;

bool IsEmptySlotScale(const Vec3d& scale) noexcept {
    return math::Abs(scale.x) <= EmptySlotScale && math::Abs(scale.y) <= EmptySlotScale &&
           math::Abs(scale.z) <= EmptySlotScale;
}

bool SameMaterials(Span<const BodyMaterial> left, Span<const BodyMaterial> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at] == right[at])) {
            return false;
        }
    }

    return true;
}

// 마스크는 만든 뒤 바뀌지 않으므로 포인터로 견준다.
bool SameMasks(Span<const SharedPtr<const TriangleMaterialMask>> left,
               Span<const SharedPtr<const TriangleMaterialMask>> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (left[at].Get() != right[at].Get()) {
            return false;
        }
    }

    return true;
}

} // namespace

bool InstancedStaticMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    // 인스턴스가 없으면 장면에 넣지 않는다(UE CreateSceneProxy — ISM.cpp:2611–2624).
    if (kind == SystemStateKind::Render) {
        return !perInstanceSmData_.IsEmpty() && StaticMeshComponent::WantsSystemState(kind);
    }

    if (kind != SystemStateKind::Physics) {
        return StaticMeshComponent::WantsSystemState(kind);
    }

    // PhysicsModule 13.3절 1(UE ShouldCreatePhysicsState — ISM.cpp:4733): 형상이 비어도, 인스턴스가
    // 0개여도 만든다(빈 칸 목록). 재질을 기다리는 동안은 만들지 않는다(재질이 오면 기반
    // CreateDeferredBody가 다시 만든다).
    if (!HasWorld() || GetWorld().GetPhysicsScene() == nullptr || IsWaitingForBodyMaterial() ||
        AreMaterialsSettling() || disableCollision_ || !HasLoadedMeshInfo()) {
        return false;
    }

    // body 구조 판단이라 자기 값이다(Actor 충돌 표지는 필터만 바꾼다 — WorldSettings 3.4.1절).
    auto resolved = ResolveOwnCollision();
    return resolved && WantsBodyForCollision(resolved.Value().collisionEnabled);
}

Result<void> InstancedStaticMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Physics) {
        auto created = StaticMeshComponent::CreateSystemState(kind);
        if (created && kind == SystemStateKind::Render && HasRenderPrimitive()) {
            StartRenderChanges();
        }

        return created;
    }

    // 기반 자기 body·자동 weld는 부르지 않는다(UE USceneComponent::OnCreatePhysicsState —
    // ISM.cpp:2916–2936, 13.3절 2).
    return CreateInstanceBodies();
}

void InstancedStaticMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Physics) {
        if (kind == SystemStateKind::Render && HasRenderPrimitive()) {
            StopRenderChanges();
        }

        StaticMeshComponent::DestroySystemState(kind);
        return;
    }

    DestroyInstanceBodies();
}

bool InstancedStaticMeshComponent::QueryBodies(Span<const PhysicsBodyHandle>& out) const noexcept {
    out = instanceBodies_.View();
    return true;
}

void InstancedStaticMeshComponent::BodyReferencePose(Vec3d& location,
                                                     Quatd& rotation) const noexcept {
    location = bodyReferenceLocation_;
    rotation = bodyReferenceRotation_;
}

PhysicsBodyHandle
InstancedStaticMeshComponent::GetInstanceBodyHandle(int32 instance) const noexcept {
    if (instance < 0 || static_cast<usize>(instance) >= instanceBodies_.Size()) {
        return {};
    }

    return instanceBodies_[static_cast<usize>(instance)];
}

Result<void> InstancedStaticMeshComponent::SetDisableCollision(bool disable) noexcept {
    if (disableCollision_ == disable) {
        return Result<void>::Success();
    }

    // 렌더도 다시 보낸다(43.3절 — CM6a4 그리기 값).
    Change(disableCollision_, disable);
    // UE PostEditChangeProperty → RecreatePhysicsState(ERD165). 등록 전·해제 뒤는 무동작이다.
    auto recreated = RecreateSystemStateNow(SystemStateKind::Physics);
    OnDisableCollisionChanged();
    return recreated;
}

void InstancedStaticMeshComponent::OnDisableCollisionAssigned() noexcept {
    MarkRenderStateDirtyIfPresent();
    // 재생성 실패는 기반이 이미 Warning을 남긴다(DiagSystemStateRecreateFailed). 재생성 중이라
    // 건너뛴 경우(Busy)만 여기서 알린다.
    if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics);
        !recreated && recreated.Error() == ErrorCode::Busy) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogInstancedStaticMeshPhysics,
                     "Instanced static mesh component #{Slot} physics state was not recreated: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(recreated.Error()));
    }

    OnDisableCollisionChanged();
}

void InstancedStaticMeshComponent::OnDisableCollisionChanged() noexcept {
    if (!IsRegistered()) {
        return;
    }

    // 기반 UpdateBodyCollision과 같다: body가 생기거나 없어져 겹침과 navigation 수집이 달라진다.
    UpdateOverlaps();
    NotifyNavigationDataChanged();
}

// --- 만들기·지우기 ---

Result<void> InstancedStaticMeshComponent::ReserveInstanceBodies(int32 count) noexcept {
    if (!HasSystemState(SystemStateKind::Physics) || instanceBodiesLost_) {
        return Result<void>::Success();
    }

    return instanceBodies_.TryEnsureCapacity(static_cast<usize>(count));
}

Result<void> InstancedStaticMeshComponent::CreateInstanceBodies() noexcept {
    // 어느 실패든 이전 body를 남기지 않는다(재구성 경로 — 칸을 줄이며 handle을 잃지 않는다).
    DestroyInstanceBodies();
    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    auto resolved = TryResolveCollision();
    if (scene == nullptr || !resolved) {
        return Result<void>::Failure(!resolved ? resolved.Error() : ErrorCode::NotReady);
    }

    // 공유 값이다(43.10절 — 형상은 메시 body 형상 전체, UE BodySetup).
    Result<void> made = BuildBodyGeometry(instanceGeometry_);
    if (made) {
        made = BuildTriangleMaterials(instanceTriangleMaterials_);
    }

    if (made) {
        made = BuildTriangleMasks(instanceTriangleMasks_);
    }

    const usize count = perInstanceSmData_.Size();
    if (made) {
        made = instanceBodies_.TryResize(count);
    }

    // 칸 용량은 인스턴스 배열 용량만큼 잡는다. 늘리는 API가 상태 없이 확보를 건너뛴 뒤 통지
    // 구독자가 상태를 만들어도 남은 Added 삽입이 할당하지 않는다(43.10절).
    if (made) {
        made = instanceBodies_.TryEnsureCapacity(perInstanceSmData_.Capacity());
    }

    Allocator& allocator = instanceBodies_.GetAllocator();
    Array<BodyCreateDesc> descs(allocator);
    Array<int32> slots(allocator);
    if (made && !instanceGeometry_.IsEmpty()) {
        made = descs.TryReserve(count);
        if (made) {
            made = slots.TryReserve(count);
        }
    }

    if (!made) {
        DestroyInstanceBodies();
        return made;
    }

    instanceSceneMaterial_ = GetBodyMaterial();
    if (!instanceGeometry_.IsEmpty()) {
        const BodyCreateDesc shared =
            InstanceBodyDesc(resolved.Value(), InstanceBodiesStartAwake());
        for (usize at = 0; at < count; ++at) {
            const int32 index = static_cast<int32>(at);
            BodyCreateDesc desc = shared;
            desc.worldTransform = InstanceWorldTransform(index);
            if (IsEmptySlotScale(desc.worldTransform.scale)) {
                continue;
            }

            desc.bodyIndex = index;
            // 용량을 앞에서 잡았다.
            static_cast<void>(descs.TryPushBack(desc));
            static_cast<void>(slots.TryPushBack(index));
        }

        Array<PhysicsBodyHandle> handles(allocator);
        made = handles.TryResize(descs.Size());
        if (made) {
            made = scene->CreateBodies(descs.View(), handles.View());
        }

        if (!made) {
            DestroyInstanceBodies();
            return made;
        }

        for (usize at = 0; at < handles.Size(); ++at) {
            instanceBodies_[static_cast<usize>(slots[at])] = handles[at];
        }
    }

    RecordBodyReferencePose();
    return Result<void>::Success();
}

void InstancedStaticMeshComponent::DestroyInstanceBodies() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr) {
        for (const PhysicsBodyHandle body : instanceBodies_) {
            if (!body.IsNull()) {
                scene->DestroyBody(body);
            }
        }
    }

    instanceBodies_.Clear();
    instanceGeometry_.Clear();
    instanceTriangleMaterials_.Clear();
    instanceTriangleMasks_.Clear();
    instanceBodiesLost_ = false;
}

void InstancedStaticMeshComponent::RebuildInstanceBodies() noexcept {
    if (!HasSystemState(SystemStateKind::Physics)) {
        return;
    }

    auto created = CreateInstanceBodies();
    if (created) {
        return;
    }

    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogInstancedStaticMeshPhysics,
                 "Instanced static mesh component #{Slot} instance {Index} body was not created: "
                 "{Error}",
                 Handle().slot, AllInstances, ErrorCodeName(created.Error()));
    // 모든 칸을 빈 자리로 둔다(13.3절 4). 칸조차 못 잡으면 다음 상태 만들기까지 body를 맞추지
    // 않는다(칸 번호가 인스턴스 번호와 어긋난 채 두지 않는다).
    if (auto sized = instanceBodies_.TryResize(perInstanceSmData_.Size()); !sized) {
        Log::Error(LogInstancedStaticMeshPhysics,
                   "Instanced static mesh component #{Slot} lost its instance bodies until its "
                   "physics state is recreated: {Error}",
                   Handle().slot, ErrorCodeName(sized.Error()));
        instanceBodies_.Clear();
        instanceBodiesLost_ = true;
    }
}

// --- 번호 알림(13.3절 3) ---

void InstancedStaticMeshComponent::SyncInstanceBodies(
    Span<const InstanceIndexUpdate> updates) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (!HasSystemState(SystemStateKind::Physics) || instanceBodiesLost_ || scene == nullptr) {
        return;
    }

    for (const InstanceIndexUpdate& update : updates) {
        const usize index = static_cast<usize>(update.index);
        switch (update.type) {
        case InstanceIndexUpdateType::Added: {
            // 칸 용량은 늘리는 API가 데이터를 바꾸기 전에 잡았다(ReserveInstanceBodies).
            if (auto inserted = instanceBodies_.TryInsert(PhysicsBodyHandle{}, index); !inserted) {
                Log::Fatal(LogInstancedStaticMeshPhysics,
                           "InstancedStaticMeshComponent instance body slots exceeded their "
                           "reserved capacity");
            }

            instanceBodies_[index] = CreateInstanceBody(*scene, update.index);
            // 뒤 칸 번호를 고친다(UE Insert — Bodies.cpp:238–244, ISM API는 끝에만 더해 보통 없다).
            for (usize at = index + 1; at < instanceBodies_.Size(); ++at) {
                if (!instanceBodies_[at].IsNull()) {
                    if (auto set = scene->SetBodyIndex(instanceBodies_[at], static_cast<int32>(at));
                        !set) {
                        Log::Error(LogInstancedStaticMeshPhysics,
                                   "Instanced static mesh component #{Slot} instance {Index} body "
                                   "was not renumbered: {Error}",
                                   Handle().slot, at, ErrorCodeName(set.Error()));
                    }
                }
            }

            break;
        }

        case InstanceIndexUpdateType::Removed: {
            if (!instanceBodies_[index].IsNull()) {
                scene->DestroyBody(instanceBodies_[index]);
            }

            // 인스턴스 배열과 같은 방식이다(UE Bodies.cpp:191–197·:215–218). 뒤따르는 Relocated가
            // 번호를 고친다.
            Result<void> removed = supportRemoveAtSwap_ ? instanceBodies_.TryRemoveAtSwap(index)
                                                        : instanceBodies_.TryRemoveAt(index);
            if (!removed) {
                Log::Fatal(LogInstancedStaticMeshPhysics,
                           "InstancedStaticMeshComponent instance body slots are out of step with "
                           "its instances");
            }

            break;
        }

        case InstanceIndexUpdateType::Relocated: {
            const PhysicsBodyHandle body = instanceBodies_[index];
            if (!body.IsNull()) {
                if (auto set = scene->SetBodyIndex(body, update.index); !set) {
                    // 칸 장부가 어긋났다(PhysicsModule 13.3절 3 — 11.4절 꼴).
                    Log::Error(LogInstancedStaticMeshPhysics,
                               "Instanced static mesh component #{Slot} instance {Index} body was "
                               "not renumbered: {Error}",
                               Handle().slot, update.index, ErrorCodeName(set.Error()));
                }
            }

            break;
        }

        case InstanceIndexUpdateType::Cleared:
            for (const PhysicsBodyHandle body : instanceBodies_) {
                if (!body.IsNull()) {
                    scene->DestroyBody(body);
                }
            }

            instanceBodies_.Clear();
            break;
        case InstanceIndexUpdateType::TransformChanged:
            UpdateInstanceBody(*scene, update.index, update.teleport);
            break;
        case InstanceIndexUpdateType::AllTransformsChanged:
            // 결과 반영·skipPhysicsMove 이동은 body로 되돌려 보내지 않는다(UE SkipPhysicsUpdate —
            // ISM.cpp:4256–4259, 기준 자세도 그대로 — PhysicsModule 11.3.3절).
            if (IsApplyingPhysicsResult()) {
                break;
            }

            for (usize at = 0; at < instanceBodies_.Size(); ++at) {
                UpdateInstanceBody(*scene, static_cast<int32>(at), update.teleport);
            }

            RecordBodyReferencePose();
            break;
        case InstanceIndexUpdateType::Reset:
        case InstanceIndexUpdateType::Destroyed:
            // Reset은 같은 맞추기의 재구성이 먼저 끝났다. Destroyed 때는 물리 상태가 이미 없다.
            break;
        }
    }
}

Transform InstancedStaticMeshComponent::InstanceWorldTransform(int32 index) const noexcept {
    // UE FTransform(Matrix) * GetComponentTransform() — 성분별 곱(shear를 버린다).
    const Transform& local = perInstanceSmData_[static_cast<usize>(index)].transform;
    return Transform3d::MultiplyDiscardShear(local.ToTransform3d(), ComponentToWorld())
        .ToTransform();
}

void InstancedStaticMeshComponent::UpdateInstanceBody(PhysicsScene& scene, int32 index,
                                                      TeleportMode teleport) noexcept {
    PhysicsBodyHandle& body = instanceBodies_[static_cast<usize>(index)];
    const Transform world = InstanceWorldTransform(index);
    // UE UpdateTransform(Bodies.cpp:141–174): 빈 자리 조건이면 지우고, 있으면 옮기고(scale이 바뀌면
    // 장면이 형상을 다시 만든다 — UpdateBodyScale), 없으면 만든다.
    if (instanceGeometry_.IsEmpty() || IsEmptySlotScale(world.scale)) {
        if (!body.IsNull()) {
            scene.DestroyBody(body);
            body = {};
        }

        return;
    }

    if (!body.IsNull()) {
        scene.SetBodyTransform(body, world, teleport);
        return;
    }

    body = CreateInstanceBody(scene, index);
}

PhysicsBodyHandle InstancedStaticMeshComponent::CreateInstanceBody(PhysicsScene& scene,
                                                                   int32 index) noexcept {
    const Transform world = InstanceWorldTransform(index);
    if (instanceGeometry_.IsEmpty() || IsEmptySlotScale(world.scale)) {
        return {};
    }

    Result<PhysicsBodyHandle> created = Result<PhysicsBodyHandle>::Failure(ErrorCode::NotReady);
    if (auto resolved = TryResolveCollision(); resolved) {
        BodyCreateDesc desc = InstanceBodyDesc(resolved.Value(), InstanceBodiesStartAwake());
        desc.worldTransform = world;
        desc.bodyIndex = index;
        created = scene.CreateBody(desc);
    } else {
        created = Result<PhysicsBodyHandle>::Failure(resolved.Error());
    }

    if (!created) {
        // 인스턴스 데이터는 이미 바뀌었으므로 되돌리지 않고 빈 자리로 둔다(13.3절 3 — UE InitBody
        // 실패는 조용하다, 13.4절).
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogInstancedStaticMeshPhysics,
                     "Instanced static mesh component #{Slot} instance {Index} body was not "
                     "created: {Error}",
                     Handle().slot, index, ErrorCodeName(created.Error()));
        return {};
    }

    return created.Value();
}

BodyCreateDesc InstancedStaticMeshComponent::InstanceBodyDesc(const ResolvedCollision& collision,
                                                              bool startAwake) const noexcept {
    // 컴포넌트 body 값과 같다(UE CopyBodyInstancePropertiesFrom — Bodies.cpp:29·:105). 시뮬레이션은
    // 끄고(Movable이면 Kinematic) 뼈 이름은 없다(Bodies.cpp:101–108).
    BodyCreateDesc desc;
    desc.component = Handle();
    desc.actor = GetOwner();
    desc.geometry = instanceGeometry_.View();
    desc.collision = collision;
    desc.settings = &GetBodySettings();
    desc.material = instanceSceneMaterial_;
    desc.triangleMaterials = instanceTriangleMaterials_.View();
    desc.triangleMasks = instanceTriangleMasks_.View();
    desc.multiBodyOverlap = MultiBodyOverlap();
    desc.motion =
        Mobility() == ComponentMobility::Movable ? BodyMotion::Kinematic : BodyMotion::Static;
    desc.startAwake = startAwake;
    return desc;
}

bool InstancedStaticMeshComponent::InstanceBodiesStartAwake() const noexcept {
    // 기반 CreateOwnBody와 같다(2.3절 — 인스턴스 body는 Dynamic이 아니라 효과는 없다).
    auto ownerState = GetWorld().GetActorState(GetOwner());
    const bool ownerPlaying = ownerState && ownerState.Value() == ActorState::Playing;
    return GetBodySettings().startAwake || ownerPlaying;
}

void InstancedStaticMeshComponent::RecordBodyReferencePose() noexcept {
    bodyReferenceLocation_ = WorldLocation();
    bodyReferenceRotation_ = WorldQuaternion();
}

// --- 충돌·재질(13.3절 7, ERD166) ---

void InstancedStaticMeshComponent::PushBodyCollision() noexcept {
    // UE는 값 틀에만 넣는다. Rocks는 모든 인스턴스 body에 바로 넣는다(13.4절).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || instanceBodies_.IsEmpty()) {
        return;
    }

    auto resolved = TryResolveCollision();
    if (!resolved) {
        return;
    }

    for (const PhysicsBodyHandle body : instanceBodies_) {
        if (!body.IsNull()) {
            scene->SetBodyCollision(body, resolved.Value());
        }
    }
}

void InstancedStaticMeshComponent::PushTriangleMaterials() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || !HasSystemState(SystemStateKind::Physics)) {
        return;
    }

    Array<BodyMaterial> materials(instanceTriangleMaterials_.GetAllocator());
    Array<SharedPtr<const TriangleMaterialMask>> masks(instanceTriangleMasks_.GetAllocator());
    Result<void> built = BuildTriangleMaterials(materials);
    if (built) {
        built = BuildTriangleMasks(masks);
    }

    if (!built) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogInstancedStaticMeshPhysics,
                     "Instanced static mesh component #{Slot} kept its previous triangle physical "
                     "materials: {Error}",
                     Handle().slot, ErrorCodeName(built.Error()));
        return;
    }

    // 같은 표면 인스턴스 수만큼의 갱신을 건너뛴다(재질 이벤트마다 불린다).
    if (SameMaterials(materials.View(), instanceTriangleMaterials_.View()) &&
        SameMasks(masks.View(), instanceTriangleMasks_.View())) {
        return;
    }

    // 뒤에 만드는 body도 새 표를 쓴다.
    instanceTriangleMaterials_ = Move(materials);
    instanceTriangleMasks_ = Move(masks);
    for (const PhysicsBodyHandle body : instanceBodies_) {
        if (!body.IsNull()) {
            scene->SetBodyTriangleMaterials(body, Handle(), instanceTriangleMaterials_.View());
            scene->SetBodyTriangleMasks(body, Handle(), instanceTriangleMasks_.View());
        }
    }
}

void InstancedStaticMeshComponent::OnBodyMaterialRefreshed() noexcept {
    // UE SetPhysMaterialOverride → body마다 UpdatePhysicalMaterials(전체 값 — 질량도).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const BodyMaterial& material = GetBodyMaterial();
    if (scene == nullptr || !HasSystemState(SystemStateKind::Physics) ||
        instanceSceneMaterial_ == material) {
        return;
    }

    instanceSceneMaterial_ = material;
    for (const PhysicsBodyHandle body : instanceBodies_) {
        if (!body.IsNull()) {
            scene->SetBodyMaterial(body, Handle(), material);
        }
    }
}

void InstancedStaticMeshComponent::OnBodyContactMaterialRefreshed() noexcept {
    // 접촉 값만 넣는다(밀도·거듭제곱은 장면 값 — UE UMeshComponent::SetMaterial →
    // UpdatePhysicalMaterials, 질량을 다시 계산하지 않는다).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || !HasSystemState(SystemStateKind::Physics)) {
        return;
    }

    BodyMaterial contact = GetBodyMaterial();
    contact.density = instanceSceneMaterial_.density;
    contact.raiseMassToPower = instanceSceneMaterial_.raiseMassToPower;
    if (contact == instanceSceneMaterial_) {
        return;
    }

    instanceSceneMaterial_ = contact;
    for (const PhysicsBodyHandle body : instanceBodies_) {
        if (!body.IsNull()) {
            scene->SetBodyMaterial(body, Handle(), contact);
        }
    }
}

bool InstancedStaticMeshComponent::AllowsWeldToParent() noexcept {
    // UE는 조용히 weld하지 않는다(값 틀 BodyInstance — PhysicsModule 13.3절 6). 부착이 되풀이돼도
    // 컴포넌트마다 한 번 알린다.
    if (!weldRejectReported_) {
        weldRejectReported_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogInstancedStaticMeshPhysics,
                     "Instanced static mesh component #{Slot} does not weld to its parent; its "
                     "instance bodies stay separate ({Code})",
                     Handle().slot, DiagInstancedStaticMeshWeldUnsupported);
    }

    return false;
}

} // namespace rocks
