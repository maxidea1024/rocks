#include "LevelViewportSocketSnap.h"

#include "../LevelEditorLog.h"
#include "../Outliner/ActorAttachReason.h"
#include "../Outliner/OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/ComponentSocket.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 마름모 가운데에서 꼭짓점까지의 거리(소켓 공간 cm)와 색이다(UE DrawWireDiamond 호출 값).
constexpr double DiamondSize = 2.0;
constexpr uint32 DiamondColor = render::RenderSimpleColor(255, 128, 128);
constexpr usize DiamondEdgeCount = 12;
// 까닭을 읽을 시간(초)이다.
constexpr float AttachNoticeSeconds = 8.0f;
// Transaction 제목이다(UE "Level Socket Clicked").
constexpr StringView AttachTitle = "Level Socket Clicked";

constexpr TextLiteral AttachFailedText =
    Loc("LevelEditor.SocketSnap.Failed", "Attachments Failed!");
constexpr TextLiteral AttachFailedReasonText =
    Loc("LevelEditor.SocketSnap.FailedReason", "Attachments Failed!\n{Reason}");

struct DiamondEdge {
    Vec3d start{};
    Vec3d end{};
};

void MakeDiamond(const Mat4d& place, DiamondEdge (&edges)[DiamondEdgeCount]) noexcept {
    const double side = DiamondSize * math::Sqrt(0.5);
    const Vec3d top = place.TransformPoint(Vec3d(0.0, 0.0, DiamondSize));
    const Vec3d bottom = place.TransformPoint(Vec3d(0.0, 0.0, -DiamondSize));
    const Vec3d corners[] = {place.TransformPoint(Vec3d(side, side, 0.0)),
                             place.TransformPoint(Vec3d(side, -side, 0.0)),
                             place.TransformPoint(Vec3d(-side, -side, 0.0)),
                             place.TransformPoint(Vec3d(-side, side, 0.0))};
    constexpr usize CornerCount = 4;
    for (usize index = 0; index < CornerCount; ++index) {
        edges[index] = {top, corners[index]};
        edges[CornerCount + index] = {bottom, corners[index]};
        edges[CornerCount * 2 + index] = {corners[index], corners[(index + 1) % CornerCount]};
    }
}

// 보이는 Actor의 소켓마다 visit(actor, component, name, world 행렬)를 부른다.
template <class TVisitor>
Result<void> VisitSockets(Allocator& allocator, World& world, TVisitor&& visit) noexcept {
    Array<ComponentSocket> sockets(allocator);
    auto visited = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!visited || world.IsActorTemporarilyHiddenInEditor(actor) ||
            world.IsPendingDestroy(actor)) {
            return;
        }

        (void)world.With<Actor>(actor, [&](const Actor& owner) noexcept {
            for (const ObjectHandle component : owner.Components()) {
                (void)world.With<SceneComponent>(component, [&](const SceneComponent& scene) {
                    if (!visited || !scene.HasAnySockets()) {
                        return;
                    }

                    sockets.Clear();
                    visited = scene.CollectSockets(sockets);
                    for (usize index = 0; visited && index < sockets.Size(); ++index) {
                        const ComponentSocket& socket = sockets[index];
                        if (socket.type != ComponentSocketType::Socket) {
                            continue;
                        }

                        const auto place =
                            scene.GetSocketTransform(socket.name.View(), TransformSpace::World);
                        if (place) {
                            visited = visit(actor, component, socket.name.View(),
                                            place.Value().ToMatrix());
                        }
                    }
                });
            }
        });
    });
    return visited;
}

double DistanceToSegment(const Vec2d& point, const Vec2d& start, const Vec2d& end) noexcept {
    const Vec2d along = end - start;
    const double lengthSquared = Dot(along, along);
    const double ratio = lengthSquared > 0.0
                             ? math::Clamp(Dot(point - start, along) / lengthSquared, 0.0, 1.0)
                             : 0.0;
    return (point - (start + along * ratio)).Length();
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// 같은 Actor의 다른 소켓으로 옮길 수 있으므로 이미 붙어 있는 것은 막지 않는다.
bool CanAttach(ActorAttachCheck check) noexcept {
    return check == ActorAttachCheck::Allowed || check == ActorAttachCheck::AlreadyAttached;
}

void NotifyRefused(const OutlinerEditTarget& target, ActorAttachCheck refused,
                   EditorNotifications* notifications) noexcept {
    const Optional<Text> reason = ActorAttachReason(refused);
    Log::Warning(LogLevelEditor,
                 "Some selected actors were not attached to the socket (check {Check})",
                 static_cast<uint32>(refused));
    if (notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(*target.allocator);
    info.text = reason ? Text::Format(AttachFailedReasonText, {{"Reason", *reason}})
                       : Text(AttachFailedText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = AttachNoticeSeconds;
    (void)notifications->Add(Move(info));
}

CommandResult Failed(const OutlinerEditTarget& target, ErrorCode error) noexcept {
    CommandResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    result.revision = target.document->Revision();
    return result;
}

} // namespace

Result<void> AppendLevelSockets(Allocator& allocator, World& world,
                                SceneViewElements& out) noexcept {
    return VisitSockets(
        allocator, world,
        [&out](ObjectHandle, ObjectHandle, StringView, const Mat4d& place) noexcept {
            DiamondEdge edges[DiamondEdgeCount];
            MakeDiamond(place, edges);
            for (const DiamondEdge& edge : edges) {
                if (auto added =
                        out.AddLine(render::RenderDepthGroup::Foreground,
                                    {.start = edge.start, .end = edge.end, .color = DiamondColor});
                    !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

Result<Optional<LevelSocket>> FindLevelSocket(Allocator& allocator, World& world,
                                              const EditorViewportProjection& projection,
                                              const Vec2d& pixel, double reach) noexcept {
    using FindResult = Result<Optional<LevelSocket>>;
    LevelSocket best(allocator);
    bool found = false;
    double bestDistance = reach;
    double bestDepth = 0.0;
    auto visited = VisitSockets(
        allocator, world,
        [&](ObjectHandle actor, ObjectHandle component, StringView name,
            const Mat4d& place) noexcept -> Result<void> {
            DiamondEdge edges[DiamondEdgeCount];
            MakeDiamond(place, edges);
            bool reached = false;
            double distance = reach;
            for (const DiamondEdge& edge : edges) {
                const Optional<Vec2d> start = projection.WorldToPixel(edge.start);
                const Optional<Vec2d> end = projection.WorldToPixel(edge.end);
                if (start && end) {
                    const double away = DistanceToSegment(pixel, *start, *end);
                    reached = reached || away <= reach;
                    distance = math::Min(distance, away);
                }
            }

            const double depth =
                (place.TransformPoint(Vec3d()) - projection.ViewLocation()).Length();
            if (!reached || (found && (distance > bestDistance ||
                                       (distance == bestDistance && depth >= bestDepth)))) {
                return Result<void>::Success();
            }

            found = true;
            bestDistance = distance;
            bestDepth = depth;
            best.actor = actor;
            best.component = component;
            return best.name.TryAssign(name);
        });
    if (!visited) {
        return FindResult::Failure(visited.Error());
    }

    return FindResult::Success(found ? Optional<LevelSocket>(Move(best)) : Optional<LevelSocket>());
}

CommandResult AttachSelectionToSocket(const OutlinerEditTarget& target, const LevelSocket& socket,
                                      EditorNotifications* notifications) noexcept {
    LevelSelectionView selected(*target.allocator);
    if (auto read = selected.Read(*target.world, target.document->Selection().Elements()); !read) {
        return Failed(target, read.Error());
    }

    Array<ObjectHandle> children(*target.allocator);
    auto refused = ActorAttachCheck::Allowed;
    for (const ObjectHandle actor : selected.Actors()) {
        const ActorAttachCheck check = CheckAttachActor(*target.world, actor, socket.actor);
        if (!CanAttach(check)) {
            refused = check;
        } else if (auto added = children.TryPushBack(actor); !added) {
            return Failed(target, added.Error());
        }
    }

    if (refused != ActorAttachCheck::Allowed) {
        NotifyRefused(target, refused, notifications);
    }

    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    CommandResult last;
    last.revision = header.expectedRevision;
    if (children.IsEmpty()) {
        return last;
    }

    last = target.commands->BeginTransaction(header, AttachTitle);
    if (!last.IsSuccess()) {
        return last;
    }

    header.transactionId = last.transactionId;
    for (const ObjectHandle actor : children) {
        header.expectedRevision = last.revision;
        last = target.structure->Attach(header, RootOf(*target.world, actor), socket.component,
                                        AttachmentRules::SnapToTargetNotIncludingScale(),
                                        socket.name.View());
        if (!last.IsSuccess()) {
            break;
        }
    }

    return FinishCommandScope(*target.commands, header.document, header.transactionId, last,
                              "attach actors to a socket");
}

} // namespace rocks::editor
