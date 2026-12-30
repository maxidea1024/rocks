#include "AtlasRectPacker.h"

#include <Core/Math/MathUtility.h>

#include "RoundUpToPowerOfTwo.h"

namespace rocks::ignis {

ErrorCode AtlasRectPacker::Find(uint32 width, uint32 height, bool canGrow, uint32& out) noexcept {
    out = NoNode;
    stack_.Clear();
    if (!stack_.TryPushBack(uint32{0})) {
        return ErrorCode::OutOfMemory;
    }

    while (!stack_.IsEmpty()) {
        const uint32 index = stack_[stack_.Size() - 1];
        (void)stack_.TryPopBack();
        const Node& node = nodes_[index];
        if (node.firstChild != NoNode) {
            // 앞의 자식을 먼저 보도록 나중에 넣는다.
            if (!stack_.TryPushBack(node.firstChild + 1) ||
                !stack_.TryPushBack(uint32{node.firstChild})) {
                return ErrorCode::OutOfMemory;
            }

            continue;
        }

        const bool isInside = node.x + width <= width_ && node.y + height <= height_;
        if (!node.isUsed && node.width >= width && node.height >= height && (canGrow || isInside)) {
            out = index;
            return ErrorCode::None;
        }
    }

    return ErrorCode::None;
}

ErrorCode AtlasRectPacker::Split(uint32 node, uint32 width, uint32 height, uint32& out) noexcept {
    out = node;
    while (nodes_[out].width != width || nodes_[out].height != height) {
        const Node parent = nodes_[out];
        Node first = parent;
        Node second = parent;
        // 더 많이 남는 쪽을 자른다. 다른 쪽은 다음 번에 자른다.
        if (parent.width - width > parent.height - height) {
            first.width = width;
            second.x += width;
            second.width -= width;
        } else {
            first.height = height;
            second.y += height;
            second.height -= height;
        }

        const uint32 child = static_cast<uint32>(nodes_.Size());
        if (!nodes_.TryPushBack(first) || !nodes_.TryPushBack(second)) {
            return ErrorCode::OutOfMemory;
        }

        nodes_[out].firstChild = child;
        out = child;
    }

    return ErrorCode::None;
}

void AtlasRectPacker::Grow(uint32 right, uint32 bottom) noexcept {
    width_ = math::Max(width_, RoundUpToPowerOfTwo(right));
    height_ = math::Max(height_, RoundUpToPowerOfTwo(bottom));
    width_ = math::Max(width_, height_ * 2);
    height_ = math::Max(height_, width_ / 2);
}

ErrorCode AtlasRectPacker::Add(uint32 width, uint32 height, Position& out) noexcept {
    out = Position{};
    const uint64 texels = static_cast<uint64>(width) * height;
    if (texels > freeTexels_ || (width >= failedWidth_ && height >= failedHeight_)) {
        return ErrorCode::None;
    }

    if (nodes_.IsEmpty() && !nodes_.TryPushBack(Node{.width = maxWidth_, .height = maxHeight_})) {
        return ErrorCode::OutOfMemory;
    }

    uint32 leaf = NoNode;
    for (uint32 attempt = 0; attempt < 2 && leaf == NoNode; ++attempt) {
        if (const ErrorCode error = Find(width, height, attempt == 1, leaf);
            error != ErrorCode::None) {
            return error;
        }
    }

    if (leaf == NoNode) {
        failedWidth_ = width;
        failedHeight_ = height;
        return ErrorCode::None;
    }

    if (const ErrorCode error = Split(leaf, width, height, leaf); error != ErrorCode::None) {
        return error;
    }

    nodes_[leaf].isUsed = true;
    freeTexels_ -= texels;
    out = Position{nodes_[leaf].x, nodes_[leaf].y, true};
    Grow(out.x + width, out.y + height);
    return ErrorCode::None;
}

} // namespace rocks::ignis
