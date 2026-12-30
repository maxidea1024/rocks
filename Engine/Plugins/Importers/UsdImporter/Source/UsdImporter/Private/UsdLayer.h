#pragma once

#include "UsdSurface.h"

namespace rocks::mesh_import::usd_reader {

// 문자열과 주석의 구분자가 위상 배열이나 prim 경계를 바꾸지 못하도록 토큰 단위로 읽는다.
class Tokens {
public:
    explicit Tokens(StringView text) noexcept : text_(text) {
        Next();
    }

    bool Take(StringView expected) noexcept {
        if (token != expected) {
            return false;
        }

        Next();
        return true;
    }

    void Next() noexcept {
        const auto* chars = text_.Data();
        const usize end = text_.ByteCount();
        while (at_ < end) {
            char c = chars[at_];
            if (c == '#') {
                while (at_ < end && chars[at_] != '\n') {
                    ++at_;
                }
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ';') {
                ++at_;
            } else {
                break;
            }
        }

        usize start = at_;
        if (at_ < end) {
            char c = chars[at_++];
            if (c == '@') {
                while (at_ < end && chars[at_] != '@') {
                    ++at_;
                }

                if (at_ < end) {
                    ++at_;
                }
            } else if (c == '<') {
                while (at_ < end && chars[at_] != '>') {
                    ++at_;
                }

                if (at_ < end) {
                    ++at_;
                }
            } else if (c == '"') {
                while (at_ < end && chars[at_] != '"') {
                    if (chars[at_] == '\\' && at_ + 1 < end) {
                        ++at_;
                    }

                    ++at_;
                }

                if (at_ < end) {
                    ++at_;
                }
            } else if (Word(c)) {
                while (at_ < end && Word(chars[at_])) {
                    ++at_;
                }
            }
        }

        token = text_.SliceBytes(start, at_ - start);
    }

    StringView token;

private:
    static bool Word(char c) noexcept {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || c == ':' || c == '-' || c == '+' || c == '.';
    }

    StringView text_;
    usize at_ = 0;
};

inline Result<void> InvalidUsd() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

inline Result<void> UnsupportedUsd() noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

template <class T, class Read>
Result<void> List(Tokens& tokens, Array<T>& values, Read read) noexcept {
    if (!tokens.Take("[")) {
        return InvalidUsd();
    }

    while (!tokens.Take("]")) {
        T value{};
        if (!read(value)) {
            return InvalidUsd();
        }

        if (auto added = values.TryPushBack(value); !added) {
            return added;
        }

        if (!tokens.Take(",") && tokens.token != "]") {
            return InvalidUsd();
        }
    }

    return Result<void>::Success();
}

inline bool Quoted(StringView token) noexcept {
    return token.ByteCount() >= 2 && token.Data()[0] == '"' &&
           token.Data()[token.ByteCount() - 1] == '"';
}

struct Layer {
    explicit Layer(Allocator& a) noexcept
        : surface(a), normals(a), points(a), counts(a), indices(a), joints(a), localJoints(a),
          binds(a), rests(a), jointIndices(a), weights(a), skeletonPath(a) {
    }

    SurfaceLayer surface;
    Array<Vec3> normals;
    StringView normalInterpolation = "vertex";
    Array<Vec3> points;
    Array<uint32> counts;
    Array<uint32> indices;
    Array<StringView> joints;
    Array<StringView> localJoints;
    Array<Mat4d> binds;
    Array<Mat4d> rests;
    Array<uint32> jointIndices;
    Array<float> weights;
    String skeletonPath;
    StringView binding;
    Mat4d geomBind = Mat4d::Identity();
    uint32 indexWidth = 1;
    uint32 weightWidth = 1;
    bool rigidIndices = false;
    bool rigidWeights = false;
    double centimeters = 1;
    bool zUp = false;
    bool leftHanded = false;
};

// USDA 원본 전체를 layer에 읽는다. skinned면 Skeleton prim도 받는다. 문자열 view는 bytes를
// 가리킨다.
Result<void> ReadLayer(Span<const uint8> bytes, Layer& layer, bool skinned) noexcept;
Result<void> SkeletonBinding(Tokens& tokens, StringView& binding) noexcept;
Result<void> SkeletonBody(Tokens& tokens, Layer& layer) noexcept;
Result<void> SkinProperty(Tokens& tokens, Layer& layer, StringView type, StringView name,
                          bool array) noexcept;
Result<void> BindMesh(Layer& layer, InterchangeMesh& mesh) noexcept;

} // namespace rocks::mesh_import::usd_reader
