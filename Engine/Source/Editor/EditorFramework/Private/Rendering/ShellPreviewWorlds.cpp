#include "ShellPreviewWorlds.h"

#include "../Shell/ShellOuterSubsystems.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>

namespace rocks::editor {

namespace {

// 미리보기 World 문맥 id의 윗자리다("PREVIEW" 표지).
constexpr uint64 PreviewWorldContextHigh = 0x5052455649455700ull;

// 미리보기 World가 볼 수 있는 바깥 subsystem만 답한다(클래스 설명).
void* FindPreviewOuter(const void* context, SubsystemKey key) noexcept {
    if (key != SubsystemKeyOf<RenderSceneEngineSubsystem>() &&
        key != SubsystemKeyOf<AssetManager>()) {
        return nullptr;
    }

    return static_cast<const ShellOuterSubsystems*>(context)->Find(key);
}

} // namespace

ShellPreviewWorlds::ShellPreviewWorlds(Allocator& allocator,
                                       const ShellPreviewWorldConfig& config) noexcept
    : allocator_(allocator), config_(config), clients_(allocator) {
}

ShellPreviewWorlds::~ShellPreviewWorlds() noexcept {
    if (const uint32 left = FrameClientCount(); left != 0) {
        Log::Error(LogEditorFramework, "{Count} asset previews outlived the preview World service",
                   left);
    }
}

bool ShellPreviewWorlds::IsReady() const noexcept {
    return config_.types != nullptr && config_.outer != nullptr && config_.scenes != nullptr &&
           config_.scenes->IsSceneConnected();
}

Result<UniquePtr<World>> ShellPreviewWorlds::MakeWorld(StringView name) noexcept {
    if (!IsReady()) {
        return Result<UniquePtr<World>>::Failure(ErrorCode::NotReady);
    }

    Array<WorldSubsystemType> subsystems(allocator_);
    if (config_.subsystemCatalog != nullptr) {
        if (auto collected = config_.subsystemCatalog->Collect(subsystems); !collected) {
            return Result<UniquePtr<World>>::Failure(collected.Error());
        }
    }

    WorldDesc desc;
    desc.name = name;
    desc.kind = WorldKind::Preview;
    desc.context = {PreviewWorldContextHigh, ++made_};
    desc.objects.names = config_.names;
    desc.tags = config_.tags;
    desc.subsystems = subsystems.View();
    desc.settings = config_.settings;
    desc.outerSubsystems = {&FindPreviewOuter, config_.outer};
    auto world = UniquePtr<World>::TryMake(allocator_, allocator_, *config_.types, desc);
    if (!world) {
        return Result<UniquePtr<World>>::Failure(world.Error());
    }

    if (auto initialized = world.Value()->Initialize(); !initialized) {
        Log::Error(LogEditorFramework,
                   "The preview World {Name} could not be initialized ({Error})", name,
                   ErrorCodeName(initialized.Error()));
        return Result<UniquePtr<World>>::Failure(initialized.Error());
    }

    return world;
}

Result<void> ShellPreviewWorlds::AddFrameClient(PreviewWorldFrameClient& client) noexcept {
    for (const PreviewWorldFrameClient* added : clients_) {
        if (added == &client) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return clients_.TryPushBack(&client);
}

void ShellPreviewWorlds::RemoveFrameClient(PreviewWorldFrameClient& client) noexcept {
    for (usize at = 0; at < clients_.Size(); ++at) {
        if (clients_[at] != &client) {
            continue;
        }

        if (updating_) {
            clients_[at] = nullptr;
        } else {
            (void)clients_.TryRemoveAt(at);
        }

        return;
    }
}

void ShellPreviewWorlds::UpdateFrames(double seconds) noexcept {
    if (updating_) {
        return;
    }

    updating_ = true;
    // 갱신 도중에 더한 것은 다음 프레임부터다.
    const usize count = clients_.Size();
    for (usize at = 0; at < count; ++at) {
        if (PreviewWorldFrameClient* client = clients_[at]) {
            client->UpdateFrame(seconds);
        }
    }

    updating_ = false;
    for (usize at = clients_.Size(); at > 0; --at) {
        if (clients_[at - 1] == nullptr) {
            (void)clients_.TryRemoveAt(at - 1);
        }
    }
}

uint32 ShellPreviewWorlds::FrameClientCount() const noexcept {
    uint32 count = 0;
    for (const PreviewWorldFrameClient* client : clients_) {
        count += client != nullptr ? 1u : 0u;
    }

    return count;
}

} // namespace rocks::editor
