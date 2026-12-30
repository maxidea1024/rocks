#include <DynamicMesh/MeshEditStatus.h>

namespace rocks {

const char* MeshEditStatusName(MeshEditStatus status) noexcept {
    switch (status) {
    case MeshEditStatus::Ok:
        return "Ok";
    case MeshEditStatus::OutOfMemory:
        return "OutOfMemory";
    case MeshEditStatus::TooManyElements:
        return "TooManyElements";
    case MeshEditStatus::InvalidValue:
        return "InvalidValue";
    case MeshEditStatus::NotAVertex:
        return "NotAVertex";
    case MeshEditStatus::NotAnEdge:
        return "NotAnEdge";
    case MeshEditStatus::NotATriangle:
        return "NotATriangle";
    case MeshEditStatus::NotAnElement:
        return "NotAnElement";
    case MeshEditStatus::AlreadyExists:
        return "AlreadyExists";
    case MeshEditStatus::RepeatedVertex:
        return "RepeatedVertex";
    case MeshEditStatus::NonmanifoldEdge:
        return "NonmanifoldEdge";
    case MeshEditStatus::IsBoundaryEdge:
        return "IsBoundaryEdge";
    case MeshEditStatus::NotABoundaryEdge:
        return "NotABoundaryEdge";
    case MeshEditStatus::EdgeExists:
        return "EdgeExists";
    case MeshEditStatus::OrientationMismatch:
        return "OrientationMismatch";
    case MeshEditStatus::InvalidNeighborhood:
        return "InvalidNeighborhood";
    case MeshEditStatus::CollapsesComponent:
        return "CollapsesComponent";
    case MeshEditStatus::CreatesBowtie:
        return "CreatesBowtie";
    case MeshEditStatus::ElementOfOtherVertex:
        return "ElementOfOtherVertex";
    case MeshEditStatus::AttributeSeam:
        return "AttributeSeam";
    }

    return "Unknown";
}

ErrorCode ToErrorCode(MeshEditStatus status) noexcept {
    switch (status) {
    case MeshEditStatus::Ok:
        return ErrorCode::None;
    case MeshEditStatus::OutOfMemory:
        return ErrorCode::OutOfMemory;
    case MeshEditStatus::TooManyElements:
        return ErrorCode::CapacityExceeded;
    case MeshEditStatus::NotAVertex:
    case MeshEditStatus::NotAnEdge:
    case MeshEditStatus::NotATriangle:
    case MeshEditStatus::NotAnElement:
        return ErrorCode::NotFound;
    case MeshEditStatus::AlreadyExists:
    case MeshEditStatus::EdgeExists:
        return ErrorCode::AlreadyExists;
    case MeshEditStatus::NonmanifoldEdge:
    case MeshEditStatus::InvalidNeighborhood:
    case MeshEditStatus::CollapsesComponent:
    case MeshEditStatus::CreatesBowtie:
    case MeshEditStatus::AttributeSeam:
        return ErrorCode::Unsupported;
    case MeshEditStatus::InvalidValue:
    case MeshEditStatus::RepeatedVertex:
    case MeshEditStatus::IsBoundaryEdge:
    case MeshEditStatus::NotABoundaryEdge:
    case MeshEditStatus::OrientationMismatch:
    case MeshEditStatus::ElementOfOtherVertex:
        return ErrorCode::InvalidArgument;
    }

    return ErrorCode::InvalidArgument;
}

} // namespace rocks
