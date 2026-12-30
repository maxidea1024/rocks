#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorHoleCheck.h>
#include <TerrainEditor/TerrainHoleMaterialSource.h>
#include <World/World.h>

namespace rocks {

namespace {

// component가 쓰는 조합을 out에 채운다. 구멍이 없으면 채우지 않는다.
Result<void> HoleCheckCombinations(World& world, ObjectHandle component,
                                   TerrainCombinations& out) noexcept {
    return world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            return world.With<TerrainProxy>(
                value.GetOwner(), [&](TerrainProxy& proxy) noexcept -> Result<void> {
                    const TerrainCombinationSource source =
                        TerrainCombinationSource::Of(value, proxy);
                    if (!source.HasHoles()) {
                        return Result<void>::Success();
                    }

                    return out.Build(source, value.subsectionSizeQuads, *world.Objects().Names());
                });
        });
}

} // namespace

TerrainEditorHoleCheck::Findings::Findings() noexcept
    : invisible(TerrainAllocator()), unchecked(TerrainAllocator()), unreadable(TerrainAllocator()) {
}

void TerrainEditorHoleCheck::Findings::Clear() noexcept {
    invisible.Clear();
    unchecked.Clear();
    unreadable.Clear();
}

TerrainEditorHoleCheck::TerrainEditorHoleCheck(World& world,
                                               const editor::TransactionHistory& history,
                                               TerrainHoleMaterialSource& materials) noexcept
    : world_(world), history_(history), materials_(materials) {
}

TerrainEditorHoleCheck::~TerrainEditorHoleCheck() {
    Detach();
}

Result<void> TerrainEditorHoleCheck::Attach() noexcept {
    if (observers_ != nullptr) {
        Log::Error(LogTerrainEditor, "Terrain hole check is already attached");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditObservers* observers = world_.Objects().GetEditObservers();
    if (observers == nullptr) {
        Log::Error(LogTerrainEditor,
                   "Terrain hole check could not attach: the world has no edit observer list");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = observers->Add(*this); !added) {
        Log::Error(LogTerrainEditor, "Terrain hole check could not watch world edits: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    observers_ = observers;
    return Result<void>::Success();
}

void TerrainEditorHoleCheck::Detach() noexcept {
    if (observers_ == nullptr) {
        return;
    }

    observers_->Remove(*this);
    observers_ = nullptr;
    found_.Clear();
    changed_ = true;
}

bool TerrainEditorHoleCheck::Tick(uint64 renderProcessCount) noexcept {
    const bool pending = changed_ || renderProcessCount != checkedRenderCount_;
    if (observers_ == nullptr || !pending || history_.OpenEditCount() > 0 || history_.IsOpen()) {
        return false;
    }

    // 실패해도 프레임마다 되풀이하지 않는다. 다음 변경이 다시 본다.
    changed_ = false;
    checkedRenderCount_ = renderProcessCount;
    Findings found;
    if (auto collected = Collect(found); !collected) {
        Log::Error(LogTerrainEditor, "Terrain holes could not be checked: {Error}",
                   ErrorCodeName(collected.Error()));
        return false;
    }

    bool appeared = false;
    for (const ObjectHandle component : found.invisible) {
        appeared = appeared || !found_.invisible.Contains(component);
    }

    found_ = Move(found);
    return appeared;
}

Result<void> TerrainEditorHoleCheck::Collect(Findings& found) noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Success();
    }

    // 에셋을 여는 동안 색인을 빌리지 않도록 component를 먼저 모은다.
    Array<ObjectHandle> components(TerrainAllocator());
    Array<ObjectHandle> listed(TerrainAllocator());
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        if (auto read = subsystem->InfoAt(index).ComponentsInRowMajorOrder(listed); !read) {
            return read;
        }

        if (auto added = components.TryAppend(listed.View()); !added) {
            return added;
        }
    }

    // 머티리얼마다 한 번만 묻는다.
    HashMap<AssetId, bool, SeededHash<AssetId>> blocked(TerrainAllocator());
    TerrainCombinations combinations(TerrainAllocator());
    for (const ObjectHandle component : components) {
        combinations.masksHoles = false;
        if (auto built = HoleCheckCombinations(world_, component, combinations); !built) {
            if (built.Error() == ErrorCode::OutOfMemory) {
                return built;
            }

            // 모은 뒤 사라진 객체는 볼 구멍이 없다.
            if (built.Error() == ErrorCode::StaleHandle || built.Error() == ErrorCode::Destroyed) {
                continue;
            }

            if (!found_.unchecked.Contains(component)) {
                Log::Warning(LogTerrainEditor,
                             "Terrain component {Slot}:{Generation} was skipped while checking "
                             "painted holes: {Error}",
                             component.slot, component.generation, ErrorCodeName(built.Error()));
            }

            if (auto added = found.unchecked.Add(component); !added) {
                return Result<void>::Failure(added.Error());
            }

            // 보지 못한 동안에는 앞 상태로 둔다. 다시 볼 수 있을 때 같은 구멍을 또 알리지 않는다.
            if (found_.invisible.Contains(component)) {
                if (auto kept = found.invisible.Add(component); !kept) {
                    return Result<void>::Failure(kept.Error());
                }
            }

            continue;
        }

        if (!combinations.masksHoles) {
            continue;
        }

        bool hidden = false;
        for (const AssetId& material : combinations.sources.materials) {
            // null은 엔진 기본 머티리얼이다.
            if (material.IsNull()) {
                hidden = true;
                continue;
            }

            if (const bool* known = blocked.Find(material)) {
                hidden = hidden || *known;
                continue;
            }

            auto masking = materials_.Find(material);
            if (!masking) {
                if (!found_.unreadable.Contains(material)) {
                    Log::Warning(LogTerrainEditor,
                                 "Terrain material {Asset} could not be read while checking "
                                 "painted holes: {Error}",
                                 material, ErrorCodeName(masking.Error()));
                }

                if (auto added = found.unreadable.Add(material); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            const bool blocks = masking && masking.Value() == TerrainHoleMasking::Impossible;
            if (auto added = blocked.Insert(material, blocks); !added) {
                return Result<void>::Failure(added.Error());
            }

            hidden = hidden || blocks;
        }

        if (hidden) {
            if (auto added = found.invisible.Add(component); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

void TerrainEditorHoleCheck::NoteEdit(const EditBatch& batch) noexcept {
    if (changed_) {
        return;
    }

    for (const ObjectHandle object : batch.objects) {
        auto type = world_.Objects().AcquireType(world_.Access(), object);
        // 읽지 못한 객체는 지형일 수 있으므로 본다.
        if (!type || type.Value().IsA(ObjectTypeIdOf<TerrainProxy>()) ||
            type.Value().IsA(ObjectTypeIdOf<TerrainComponent>())) {
            changed_ = true;
            return;
        }
    }
}

void TerrainEditorHoleCheck::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void TerrainEditorHoleCheck::OnAfterEdit(const EditBatch& batch) noexcept {
    NoteEdit(batch);
}

void TerrainEditorHoleCheck::OnEditCancelled(const EditBatch& batch) noexcept {
    NoteEdit(batch);
}

void TerrainEditorHoleCheck::OnUndoApplied(const EditBatch& batch) noexcept {
    NoteEdit(batch);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
