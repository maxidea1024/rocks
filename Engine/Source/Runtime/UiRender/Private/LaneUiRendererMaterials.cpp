#include <Core/Math/MathUtility.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <MaterialSchema/ParameterKey.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>

// LaneUiRenderer의 머티리얼 함수다(Docs/Design/UiToolkit 41.11절 b3a). 게임 lane이 기술을 깊게
// 복사하고 텍스처 칸을 렌더 lane 값으로 바꿔 작업으로 넘긴다. 렌더 lane 작업이 UiLaneRenderer의
// 머티리얼 표를 고친다(lane FIFO라 프레임 packet과 순서가 정해진다 — 8항). 값 갱신은 게임 lane에
// 보류했다가 프레임 기록 앞에 id마다 한 번 보낸다(41.12절 4항).

namespace rocks::ui::detail {

// 머티리얼 lane 작업 값이다. renderer는 렌더 lane 쪽 객체다(게임 주소가 아니다). 배열은 게임
// lane이 LaneUiRenderer allocator로 만들어 넘기고 렌더 lane이 놓는다(그 allocator는 다른 스레드의
// 해제를 허용해야 한다 — RenderBlob과 같은 규칙).
struct UiMaterialCreateTask {
    UiLaneRenderer* renderer = nullptr;
    UiMaterialId id{};
    UiMaterialSource source;
    Array<UiMaterialTextureInput> textures;
};

struct UiMaterialUpdateTask {
    UiLaneRenderer* renderer = nullptr;
    UiMaterialId id{};
    // 거짓이면 텍스처 칸만 바꾼다(텍스처 크기 변경·해제).
    bool hasValues = false;
    Array<material::MaterialParameterValue> values;
    Array<UiMaterialTextureInput> textures;
};

struct UiMaterialReleaseTask {
    UiLaneRenderer* renderer = nullptr;
    UiMaterialId id{};
};

struct UiMaterialDefaultTask {
    UiLaneRenderer* renderer = nullptr;
    UiMaterialId id{};
};

struct UiMaterialClearTask {
    UiLaneRenderer* renderer = nullptr;
};

struct UiMaterialQualityTask {
    UiLaneRenderer* renderer = nullptr;
    material::MaterialQualityLevel quality = material::MaterialQualityLevel::None;
};

} // namespace rocks::ui::detail

ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialCreateTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialUpdateTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialReleaseTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialDefaultTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialQualityTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiMaterialClearTask);

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiLaneMaterial{"UiRender"};

// 렌더 lane 표 갱신 실패는 그 머티리얼이 옛 상태(또는 없음 — 대체로 그린다)로 남는다는 뜻이라 크게
// 알린다(조용한 대체 금지).
void LogLaneFailure(const char* action, UiMaterialId id, ErrorCode error) noexcept {
    Log::Error(LogUiLaneMaterial,
               "UI material {Index}:{Generation} {Action} failed on the render lane ({Error}); it "
               "keeps its previous state",
               id.index, id.generation, action, ErrorCodeName(error));
}

void CreateMaterialOnLane(render::RenderLaneContext&, detail::UiMaterialCreateTask& task) noexcept {
    auto created =
        task.renderer->Materials().Create(task.id, Move(task.source), task.textures.View());
    if (!created) {
        LogLaneFailure("create", task.id, created.Error());
    }
}

void UpdateMaterialOnLane(render::RenderLaneContext&, detail::UiMaterialUpdateTask& task) noexcept {
    UiMaterialTable& table = task.renderer->Materials();
    auto updated = task.hasValues ? table.Update(task.id, task.values.View(), task.textures.View())
                                  : table.UpdateTextures(task.id, task.textures.View());
    if (!updated) {
        LogLaneFailure("update", task.id, updated.Error());
    }
}

void ReleaseMaterialOnLane(render::RenderLaneContext&,
                           detail::UiMaterialReleaseTask& task) noexcept {
    task.renderer->Materials().Release(task.id);
}

void SetDefaultMaterialOnLane(render::RenderLaneContext&,
                              detail::UiMaterialDefaultTask& task) noexcept {
    // 게임 lane이 살아 있는 id만 넘기므로 실패는 lane 순서 계약 위반이다.
    if (auto set = task.renderer->Materials().SetDefault(task.id); !set) {
        LogLaneFailure("set default", task.id, set.Error());
    }
}

void ClearMaterialsOnLane(render::RenderLaneContext&, detail::UiMaterialClearTask& task) noexcept {
    task.renderer->Materials().Clear();
}

void SetMaterialQualityOnLane(render::RenderLaneContext&,
                              detail::UiMaterialQualityTask& task) noexcept {
    task.renderer->SetMaterialQuality(task.quality);
}

} // namespace

Result<void>
LaneUiRenderer::MakeTextureInputs(Span<const UiTextureId> ids,
                                  Array<UiMaterialTextureInput>& inputs) const noexcept {
    if (auto reserved = inputs.TryEnsureCapacity(ids.Size()); !reserved) {
        return reserved;
    }

    inputs.Clear();
    for (const UiTextureId id : ids) {
        UiMaterialTextureInput input;
        if (id.IsNull()) {
            input.kind = UiMaterialTextureKind::None;
        } else if (const TextureEntry* entry = textures_.Find(id)) {
            input.kind = UiMaterialTextureKind::Live;
            input.handle = entry->handle;
            input.extent = {entry->desc.width, entry->desc.height, 1};
        } else {
            input.kind = UiMaterialTextureKind::Missing;
        }

        (void)inputs.TryPushBack(input);
    }

    return Result<void>::Success();
}

Result<UiMaterialId> LaneUiRenderer::CreateMaterial(const UiMaterialDesc& desc) noexcept {
    using Created = Result<UiMaterialId>;
    if (desc.textures.Size() < desc.referencedTextureCount) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    detail::UiMaterialCreateTask task{&laneRenderer_,
                                      {},
                                      UiMaterialSource(allocator_),
                                      Array<UiMaterialTextureInput>(allocator_)};
    if (auto copied = UiMaterialSource::TryCopy(desc, allocator_); !copied) {
        return Created::Failure(copied.Error());
    } else {
        task.source = Move(copied.Value());
    }

    if (auto made = MakeTextureInputs(desc.textures, task.textures); !made) {
        return Created::Failure(made.Error());
    }

    if (!lifetime_) {
        auto made = SharedPtr<UiRendererLifetime>::TryMake(allocator_);
        if (!made) {
            return Created::Failure(made.Error());
        }

        lifetime_ = Move(made.Value());
    }

    MaterialEntry entry(allocator_);
    if (auto copied = material::TryCopyMaterialParameters(desc.parameters, allocator_); !copied) {
        return Created::Failure(copied.Error());
    } else {
        entry.parameters = Move(copied.Value());
    }

    entry.referencedTextureCount = desc.referencedTextureCount;
    if (auto copied = entry.textures.TryAppend(desc.textures); !copied) {
        return Created::Failure(copied.Error());
    }

    auto id = materials_.TryAdd(Move(entry));
    if (!id) {
        return id;
    }

    task.id = id.Value();
    if (auto posted = lane_.PostResource(Move(task), &CreateMaterialOnLane); !posted) {
        (void)materials_.TryRemove(id.Value());
        return Created::Failure(posted.Error());
    }

    return id;
}

Result<void> LaneUiRenderer::UpdateMaterial(UiMaterialId material,
                                            Span<const material::MaterialParameterInfo> parameters,
                                            Span<const UiTextureId> textures) noexcept {
    MaterialEntry* entry = materials_.Find(material);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (parameters.Size() != entry->parameters.Size() ||
        textures.Size() < entry->referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 값만 바뀐 같은 표여야 한다(렌더 lane은 값 묶음을 번호마다 덮어쓴다).
    for (usize index = 0; index < parameters.Size(); ++index) {
        const material::MaterialParameterInfo& registered = entry->parameters[index];
        if (parameters[index].type != registered.type ||
            material::CompareParameterKeys(parameters[index].key, registered.key) != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 할당을 먼저 확보한다(실패하면 보류는 그대로다).
    if (auto resized = entry->pendingValues.TryResize(parameters.Size()); !resized) {
        return resized;
    }

    if (auto reserved = entry->pendingTextures.TryEnsureCapacity(textures.Size()); !reserved) {
        return reserved;
    }

    (void)material::CopyMaterialParameterValues(parameters, entry->pendingValues.View());
    entry->pendingTextures.Clear();
    (void)entry->pendingTextures.TryAppend(textures);
    if (!entry->pending) {
        entry->pending = true;
        ++pendingMaterials_;
    }

    // 새 값은 재시도를 기다리지 않고 다시 그리기를 요청한다.
    if (entry->retrying) {
        entry->retrying = false;
        --retryingMaterials_;
    }

    return Result<void>::Success();
}

void LaneUiRenderer::FlushMaterialUpdates() noexcept {
    materialTexturesReplaced_ = false;
    for (usize index = 0; pendingMaterials_ > 0 && index < materials_.SlotCount(); ++index) {
        FlushMaterialEntry(index);
    }
}

void LaneUiRenderer::FlushMaterialUpdatesUsing(UiTextureId texture) noexcept {
    for (usize index = 0; pendingMaterials_ > 0 && index < materials_.SlotCount(); ++index) {
        const MaterialEntry* entry = materials_.FindAt(index);
        if (entry == nullptr || !entry->pending) {
            continue;
        }

        bool uses = false;
        for (const UiTextureId id : entry->textures) {
            uses = uses || id == texture;
        }

        if (uses) {
            FlushMaterialEntry(index);
        }
    }
}

void LaneUiRenderer::FlushMaterialEntry(usize index) noexcept {
    MaterialEntry* entry = materials_.FindAt(index);
    if (entry == nullptr || !entry->pending) {
        return;
    }

    const UiMaterialId material = materials_.HandleAt(index);
    detail::UiMaterialUpdateTask task{&laneRenderer_, material, true,
                                      Array<material::MaterialParameterValue>(allocator_),
                                      Array<UiMaterialTextureInput>(allocator_)};
    ErrorCode error = ErrorCode::None;
    if (auto copied = task.values.TryAppend(entry->pendingValues.View()); !copied) {
        error = copied.Error();
    } else if (auto made = MakeTextureInputs(entry->pendingTextures.View(), task.textures); !made) {
        error = made.Error();
    } else if (auto posted = lane_.PostResource(Move(task), &UpdateMaterialOnLane); !posted) {
        error = posted.Error();
    }

    if (error != ErrorCode::None) {
        // 보류로 남겨 다음에 그리는 프레임의 Flush에서 다시 보낸다(렌더 lane은 그동안 옛
        // 값으로 그린다). 재시도는 다시 그리기를 요청하지 않는다(41.12절 4항 — 실패가
        // 이어져도 매 프레임 그리지 않는다).
        if (!entry->flushFailureReported) {
            entry->flushFailureReported = true;
            Log::Error(LogUiLaneMaterial,
                       "UI material {Index}:{Generation} update could not be posted ({Error}); "
                       "it is retried with the next drawn frame",
                       material.index, material.generation, ErrorCodeName(error));
        }

        if (!entry->retrying) {
            entry->retrying = true;
            ++retryingMaterials_;
        }

        return;
    }

    // 보낸 텍스처 목록이 확정 목록이 된다(재게시가 본다). 옛 목록은 다음 보류에 재사용한다.
    Array<UiTextureId> sent = Move(entry->pendingTextures);
    entry->pendingTextures = Move(entry->textures);
    entry->textures = Move(sent);
    entry->pending = false;
    entry->flushFailureReported = false;
    --pendingMaterials_;
    if (entry->retrying) {
        entry->retrying = false;
        --retryingMaterials_;
    }
}

bool LaneUiRenderer::HasPendingMaterialUpdates() const noexcept {
    return pendingMaterials_ > retryingMaterials_ || materialTexturesReplaced_;
}

WeakPtr<UiRendererLifetime> LaneUiRenderer::LifetimeToken() const noexcept {
    return lifetime_;
}

void LaneUiRenderer::ReleaseMaterial(UiMaterialId material) noexcept {
    const MaterialEntry* entry = materials_.Find(material);
    if (entry == nullptr) {
        return;
    }

    // 보류 갱신은 버린다(41.12절 4항).
    if (entry->pending) {
        --pendingMaterials_;
    }

    if (entry->retrying) {
        --retryingMaterials_;
    }

    (void)materials_.TryRemove(material);
    // 게시가 실패하면 렌더 lane 행이 남지만, 같은 index를 다음 generation으로 다시 만들 때 표가 옛
    // 행을 대체한다(UiMaterialTable::Create).
    if (auto posted = lane_.PostResource(detail::UiMaterialReleaseTask{&laneRenderer_, material},
                                         &ReleaseMaterialOnLane);
        !posted) {
        Log::Error(LogUiLaneMaterial,
                   "UI material {Index}:{Generation} release could not be posted ({Error})",
                   material.index, material.generation, ErrorCodeName(posted.Error()));
    }
}

Result<void> LaneUiRenderer::SetDefaultMaterial(UiMaterialId material) noexcept {
    if (!material.IsNull() && materials_.Find(material) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return lane_.PostResource(detail::UiMaterialDefaultTask{&laneRenderer_, material},
                              &SetDefaultMaterialOnLane);
}

Result<void> LaneUiRenderer::SetMaterialQuality(material::MaterialQualityLevel quality) noexcept {
    return lane_.PostResource(detail::UiMaterialQualityTask{&laneRenderer_, quality},
                              &SetMaterialQualityOnLane);
}

void LaneUiRenderer::ClearMaterials() noexcept {
    // 렌더 lane 표는 이 발급자의 id·allocator로 만든 행을 쥔다 — 남김없이 지운다(새 발급자가
    // generation 1부터 쓴다). lane이 이미 멈췄으면(ShuttingDown) 지울 것이 없다. 표는
    // UiLaneRenderer와 함께 사라진다(그때까지 이 allocator가 살아 있어야 한다 — LaneUiRenderer 수명
    // 계약).
    if (auto posted =
            lane_.PostResource(detail::UiMaterialClearTask{&laneRenderer_}, &ClearMaterialsOnLane);
        !posted && posted.Error() != ErrorCode::ShuttingDown) {
        Log::Warning(LogUiLaneMaterial,
                     "UI materials could not be cleared on the render lane ({Error})",
                     ErrorCodeName(posted.Error()));
    }

    materials_.Clear();
    pendingMaterials_ = 0;
    retryingMaterials_ = 0;
}

usize LaneUiRenderer::LiveMaterials() const noexcept {
    return materials_.Size();
}

uint64 LaneUiRenderer::MaterialContentRevision(UiMaterialId material) const noexcept {
    uint64 revision = 0;
    if (const MaterialEntry* entry = materials_.Find(material)) {
        for (const UiTextureId texture : entry->textures) {
            revision = math::Max(revision, TextureContentRevision(texture));
        }
    }

    return revision;
}

bool LaneUiRenderer::PostMaterialTextureUpdates(UiTextureId texture) noexcept {
    bool used = false;
    // 머티리얼 수가 작아 역색인 없이 훑는다(41.11절 4항).
    for (usize index = 0; index < materials_.SlotCount(); ++index) {
        const MaterialEntry* entry = materials_.FindAt(index);
        if (entry == nullptr) {
            continue;
        }

        bool uses = false;
        for (const UiTextureId id : entry->textures) {
            uses = uses || id == texture;
        }

        if (!uses) {
            continue;
        }

        used = true;
        const UiMaterialId material = materials_.HandleAt(index);
        detail::UiMaterialUpdateTask task{&laneRenderer_, material, false,
                                          Array<material::MaterialParameterValue>(allocator_),
                                          Array<UiMaterialTextureInput>(allocator_)};
        ErrorCode error = ErrorCode::None;
        if (auto made = MakeTextureInputs(entry->textures.View(), task.textures); !made) {
            error = made.Error();
        } else if (auto posted = lane_.PostResource(Move(task), &UpdateMaterialOnLane); !posted) {
            error = posted.Error();
        }

        if (error != ErrorCode::None) {
            // 갱신을 놓치면 그 머티리얼이 Retire된 handle을 보고 실패로 판정된다 — 원인을 남긴다.
            Log::Error(
                LogUiLaneMaterial,
                "UI material {Index}:{Generation} could not follow a texture change ({Error})",
                material.index, material.generation, ErrorCodeName(error));
        }
    }

    return used;
}

} // namespace rocks::ui
