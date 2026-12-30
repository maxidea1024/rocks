#include "InspectorGalleryScene.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Catalog.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <InspectorGallery/InspectorGallery.module.generated.h>
#include <InspectorGallery/InspectorGalleryActor.generated.h>
#include <InspectorGallery/InspectorGalleryComponent.generated.h>
#include <InspectorGallery/InspectorGalleryPulse.generated.h>

namespace rocks::editor {

namespace {

// 갤러리 World 이름·문맥 ID다(셸 레벨 World와 겹치지 않는 값 — "GALL").
constexpr StringView GalleryWorldName = "InspectorGallery";
constexpr ContextId GalleryWorldContext{0x47414c4cull, 1};
constexpr double GalleryFrameSeconds = 1.0 / 60.0;
constexpr double GalleryMaxFrameSeconds = 0.25;
constexpr uint32 GalleryMaxSubsteps = 8;

// 장면이 채우는 기본값이다.
constexpr StringView GalleryLabel = "Gallery object";
constexpr StringView GalleryTag = "Showcase";
// 화면 문구 칸 값이다(첫 객체 에셋 문구 — 고정 id, 둘째 Invariant).
constexpr StringView GalleryCaption = "Hello {Name}";
constexpr TextLiteral GallerySecondCaption = Invariant("Not translated");
constexpr TextId GalleryCaptionId{0x4741434150544e31ull, 0x9c2e5b7a1d4f6083ull};
constexpr StringView GallerySetNames[] = {"Alpha", "Beta"};
constexpr int32 GalleryNumbers[] = {1, 2, 3};
constexpr float GalleryRadius = 2.5f;
// 둘째 대상의 다른 값이다(여럿 보기 Multiple Values).
constexpr int32 GallerySecondCount = 8;
constexpr float GallerySecondSpeed = 4.0f;
constexpr StringView GallerySecondLabel = "Second object";
constexpr float GallerySecondLocationX = 300.0f;

} // namespace

InspectorGalleryScene::InspectorGalleryScene(Allocator& allocator) noexcept
    : allocator_(allocator), types_(allocator), modules_(types_, allocator), names_(allocator),
      documents_(allocator), commands_(allocator, documents_) {
}

InspectorGalleryScene::~InspectorGalleryScene() noexcept {
    if (documentRegistered_) {
        documents_.Unregister(*document_);
    }

    document_.Reset();
    world_.Reset();
    if (typesRegistered_) {
        if (auto removed = modules_.Unregister(); !removed) {
            Log::Warning(LogInspector, "The gallery types could not be unregistered ({Error})",
                         ErrorCodeName(removed.Error()));
        }
    }

    if (namesReady_) {
        (void)names_.Shutdown();
    }
}

Result<void> InspectorGalleryScene::Start() noexcept {
    if (startCalled_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    startCalled_ = true;
    if (auto ready = names_.Initialize(); !ready) {
        return ready;
    }

    namesReady_ = true;
    if (auto registered = RegisterWorldTypes(modules_); !registered) {
        return registered;
    }

    typesRegistered_ = true;
    if (auto registered = generated::InspectorGallery::RegisterModuleTypes(modules_); !registered) {
        return registered;
    }

    WorldDesc desc;
    desc.name = GalleryWorldName;
    desc.context = GalleryWorldContext;
    desc.timeStep = {GalleryFrameSeconds, GalleryMaxFrameSeconds, GalleryMaxSubsteps};
    desc.kind = WorldKind::Editor;
    desc.objects.names = &names_;
    auto world = UniquePtr<World>::TryMake(allocator_, allocator_, types_, desc);
    if (!world) {
        return Result<void>::Failure(world.Error());
    }

    world_ = Move(world.Value());
    if (auto ready = world_->Initialize(); !ready) {
        return ready;
    }

    auto document = UniquePtr<WorldDocument>::TryMake(allocator_, allocator_, *world_);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    document_ = Move(document.Value());
    if (auto ready = document_->Start(); !ready) {
        return ready;
    }

    if (auto registered = documents_.Register(*document_); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    documentRegistered_ = true;
    for (usize index = 0; index < ObjectCount; ++index) {
        auto actor = world_->SpawnActor<inspector_gallery::InspectorGalleryActor>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto component =
            world_->AddComponent<inspector_gallery::InspectorGalleryComponent>(actor.Value());
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        actors_[index] = actor.Value();
        components_[index] = component.Value();
        if (auto filled = Fill(component.Value(), index != 0); !filled) {
            return filled;
        }
    }

    started_ = true;
    return Result<void>::Success();
}

ObjectHandle InspectorGalleryScene::ComponentAt(usize index) const noexcept {
    return started_ && index < ObjectCount ? components_[index] : ObjectHandle{};
}

ObjectHandle InspectorGalleryScene::ActorAt(usize index) const noexcept {
    return started_ && index < ObjectCount ? actors_[index] : ObjectHandle{};
}

Result<void> InspectorGalleryScene::Fill(ObjectHandle component, bool second) noexcept {
    auto tag = names_.TryIntern(GalleryTag);
    if (!tag) {
        return Result<void>::Failure(tag.Error());
    }

    Name setNames[2]{};
    for (usize index = 0; index < 2; ++index) {
        auto name = names_.TryIntern(GallerySetNames[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        setNames[index] = name.Value();
    }

    TypeRegistry& types = types_;
    Allocator& allocator = allocator_;
    return world_->With<inspector_gallery::InspectorGalleryComponent>(
        component,
        [&](inspector_gallery::InspectorGalleryComponent& value) noexcept -> Result<void> {
            if (auto set = value.label.TryAssign(second ? GallerySecondLabel : GalleryLabel);
                !set) {
                return set;
            }

            value.tag = tag.Value();
            if (second) {
                value.caption = Text(GallerySecondCaption);
            } else {
                auto caption = Text::Localized(
                    GalleryCaptionId, CodeTextSourceRevision(GalleryCaption), GalleryCaption);
                if (!caption) {
                    return Result<void>::Failure(caption.Error());
                }

                value.caption = Move(caption.Value());
            }

            for (const int32 number : GalleryNumbers) {
                if (auto added = value.numbers.TryPushBack(number); !added) {
                    return added;
                }
            }

            if (auto added = value.entries.TryPushBack(inspector_gallery::InspectorGalleryEntry{});
                !added) {
                return added;
            }

            for (const Name& name : setNames) {
                if (auto added = value.labels.Add(name); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            if (auto added = value.scores.Insert(setNames[0], GalleryNumbers[2]); !added) {
                return Result<void>::Failure(added.Error());
            }

            value.radius = GalleryRadius;
            if (auto made = value.payload.Emplace<inspector_gallery::InspectorGalleryPulse>(
                    types, allocator);
                !made) {
                return made;
            }

            if (second) {
                value.count = GallerySecondCount;
                value.speed = GallerySecondSpeed;
                value.location.x = GallerySecondLocationX;
            }

            return Result<void>::Success();
        });
}

} // namespace rocks::editor
