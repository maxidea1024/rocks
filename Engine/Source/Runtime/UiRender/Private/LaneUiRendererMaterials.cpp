#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>

// LaneUiRenderer의 머티리얼 함수다(Docs/Design/UiToolkit 41.11절 b3a). 게임 lane이 기술을 깊게
// 복사하고 텍스처 칸을 렌더 lane 값으로 바꿔 작업으로 넘긴다. 렌더 lane 작업이 UiLaneRenderer의
// 머티리얼 표를 고친다(lane FIFO라 프레임 packet과 순서가 정해진다 — 8항).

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
    bool hasParameters = false;
    Array<material::MaterialParameterInfo> parameters;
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
    auto updated = task.hasParameters
                       ? table.Update(task.id, Move(task.parameters), task.textures.View())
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

    MaterialEntry entry(allocator_);
    entry.parameterCount = static_cast<uint32>(desc.parameters.Size());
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

    if (parameters.Size() != entry->parameterCount ||
        textures.Size() < entry->referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::UiMaterialUpdateTask task{&laneRenderer_, material, true,
                                      Array<material::MaterialParameterInfo>(allocator_),
                                      Array<UiMaterialTextureInput>(allocator_)};
    if (auto copied = UiMaterialSource::TryCopyParameters(parameters, allocator_); !copied) {
        return Result<void>::Failure(copied.Error());
    } else {
        task.parameters = Move(copied.Value());
    }

    if (auto made = MakeTextureInputs(textures, task.textures); !made) {
        return made;
    }

    // 게임 lane 기록을 먼저 확보한다(게시가 성공한 뒤 실패할 일이 없게).
    Array<UiTextureId> ids(allocator_);
    if (auto copied = ids.TryAppend(textures); !copied) {
        return copied;
    }

    if (auto posted = lane_.PostResource(Move(task), &UpdateMaterialOnLane); !posted) {
        return posted;
    }

    entry->textures = Move(ids);
    return Result<void>::Success();
}

void LaneUiRenderer::ReleaseMaterial(UiMaterialId material) noexcept {
    if (materials_.Find(material) == nullptr) {
        return;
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
    // generation 1부터 쓴다). 게시 실패는 lane이 이미 멈춘 경우다(표는 UiLaneRenderer와 함께
    // 사라진다 — 그때까지 이 allocator가 살아 있어야 한다, LaneUiRenderer 수명 계약).
    if (auto posted =
            lane_.PostResource(detail::UiMaterialClearTask{&laneRenderer_}, &ClearMaterialsOnLane);
        !posted) {
        Log::Warning(LogUiLaneMaterial,
                     "UI materials could not be cleared on the render lane ({Error})",
                     ErrorCodeName(posted.Error()));
    }

    materials_.Clear();
}

usize LaneUiRenderer::LiveMaterials() const noexcept {
    return materials_.Size();
}

void LaneUiRenderer::PostMaterialTextureUpdates(UiTextureId texture) noexcept {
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

        const UiMaterialId material = materials_.HandleAt(index);
        detail::UiMaterialUpdateTask task{&laneRenderer_, material, false,
                                          Array<material::MaterialParameterInfo>(allocator_),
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
}

} // namespace rocks::ui
