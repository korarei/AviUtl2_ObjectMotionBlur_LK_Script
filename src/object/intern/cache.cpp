module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object;

import std;

import blur.aviutl;

import :cache;
import :storage;
import :sync;

namespace blur::object::cache {
namespace {
namespace aul = blur::aviutl;

constexpr size_t kSnapshotBytes = 57uz;
constexpr size_t kSnapshotsPerRecord = 2uz;
constexpr size_t kRecordBytes = kSnapshotBytes * kSnapshotsPerRecord;

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4uz);
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8uz);
static_assert(std::endian::native == std::endian::little || std::endian::native == std::endian::big);

template <typename T>
concept Serializable = std::same_as<T, float> || std::same_as<T, double> ||
                       (std::integral<T> && std::same_as<T, std::remove_cv_t<T>> && !std::same_as<T, bool> &&
                        (sizeof(T) == 1uz || sizeof(T) == 2uz || sizeof(T) == 4uz || sizeof(T) == 8uz));

template <Serializable T>
using RawBits = std::conditional_t<
    sizeof(T) == 1uz, uint8_t,
    std::conditional_t<sizeof(T) == 2uz, uint16_t, std::conditional_t<sizeof(T) == 4uz, uint32_t, uint64_t>>>;

template <Serializable... Ts>
[[nodiscard]] bool WriteLE(Storage::Writer& dst, const Ts... values) noexcept {
    const auto write = [&dst]<Serializable T>(const T val) noexcept {
        auto bits = std::bit_cast<RawBits<T>>(val);
        if constexpr (std::endian::native == std::endian::big) {
            bits = std::byteswap(bits);
        }
        return dst.Transfer(std::as_bytes(std::span<const RawBits<T>, 1uz>{&bits, 1uz}));
    };
    return (write(values) && ...);
}

template <Serializable... Ts>
[[nodiscard]] bool ReadLE(Storage::Reader& src, Ts&... values) noexcept {
    const auto read = [&src]<Serializable T>(T& val) noexcept {
        RawBits<T> bits{};
        if (!src.Transfer(std::as_writable_bytes(std::span<RawBits<T>, 1uz>{&bits, 1uz}))) {
            return false;
        }
        if constexpr (std::endian::native == std::endian::big) {
            bits = std::byteswap(bits);
        }
        val = std::bit_cast<T>(bits);
        return true;
    };
    return (read(values) && ...);
}

[[nodiscard]] bool WriteTransform(Storage::Writer& dst, const sync::Transform& xform) noexcept {
    return WriteLE(dst, xform.pos.x(), xform.pos.y(), xform.scale.x(), xform.scale.y(), xform.rot);
}

[[nodiscard]] bool ReadTransform(Storage::Reader& src, sync::Transform& xform) noexcept {
    return ReadLE(src, xform.pos.x(), xform.pos.y(), xform.scale.x(), xform.scale.y(), xform.rot);
}

[[nodiscard]] bool EncodeSnapshot(Storage::Writer& dst, const sync::Snapshot& snapshot) noexcept {
    return WriteLE(dst, snapshot.time, snapshot.offset.pivot.x(), snapshot.offset.pivot.y()) &&
           WriteTransform(dst, snapshot.offset.xform) && WriteLE(dst, std::to_underlying(snapshot.camera.view)) &&
           WriteTransform(dst, snapshot.camera.xform);
}

[[nodiscard]] std::optional<sync::Snapshot> DecodeSnapshot(Storage::Reader& src) noexcept {
    sync::Snapshot snapshot;
    uint8_t view = 0u;
    if (!ReadLE(src, snapshot.time, snapshot.offset.pivot.x(), snapshot.offset.pivot.y()) ||
        !ReadTransform(src, snapshot.offset.xform) || !ReadLE(src, view) ||
        !ReadTransform(src, snapshot.camera.xform)) {
        return std::nullopt;
    }

    if (view <= std::to_underlying(sync::Camera::View::kUser)) {
        snapshot.camera.view = static_cast<sync::Camera::View>(view);
    }
    return snapshot;
}

[[nodiscard]] bool EncodeEmptyRecord(Storage::Writer& dst) noexcept {
    const sync::Snapshot empty{.time = -1.0};
    if (!EncodeSnapshot(dst, empty)) {
        return false;
    }
    return EncodeSnapshot(dst, empty);
}

void UpdatePersistent(Storage& storage, const int pos, const sync::Snapshot& snapshot,
                      const FILTER_PROC_VIDEO* const ctx) {
    if (ctx->object->index < 0 || ctx->object->index >= ctx->object->num || pos < 0 ||
        std::cmp_greater_equal(pos, kSnapshotsPerRecord)) {
        return;
    }

    const size_t idx = (static_cast<size_t>(ctx->object->index) * kSnapshotsPerRecord) + static_cast<size_t>(pos);
    const auto encode = [&snapshot](Storage::Writer& dst) noexcept { return EncodeSnapshot(dst, snapshot); };
    if (storage.Write<kSnapshotBytes>(idx, ctx, encode) == Storage::Result::kNoCache &&
        storage.Rebuild<kRecordBytes>(ctx, EncodeEmptyRecord, static_cast<size_t>(ctx->object->num))) {
        static_cast<void>(storage.Write<kSnapshotBytes>(idx, ctx, encode));
    }
}

}  // namespace

void Instance::Restore(const FILTER_PROC_VIDEO* const ctx) {
    std::vector<State> restored;
    const auto decode = [&restored, ctx](Storage::Reader& src, const size_t count) {
        const auto s1 = DecodeSnapshot(src);
        if (!s1.has_value()) {
            return false;
        }
        const auto s2 = DecodeSnapshot(src);
        if (!s2.has_value()) {
            return false;
        }

        if (restored.empty()) {
            restored.reserve(count);
        }
        auto& snapshots = restored.emplace_back().snapshots;
        snapshots.assign(std::max(ctx->object->frame_total, 0), sync::Snapshot{.time = -1.0});

        if (s1->time >= 0.0 && 1uz < snapshots.size()) {
            snapshots[1uz] = *s1;
        }

        if (s2->time >= 0.0 && 2uz < snapshots.size()) {
            snapshots[2uz] = *s2;
        }
        return true;
    };
    if (const auto result = storage_.Restore<kRecordBytes>(decode); result == Storage::Result::kOk) {
        states_ = std::move(restored);
        aul::logger::Debug(std::format(L"restored {} cache records", states_.size()));
    } else if (result != Storage::Result::kNoCache) {
        states_.resize(ctx->object->num);
    }
}

Stencil Instance::Update(const FILTER_PROC_VIDEO* const ctx) {
    if (states_.empty()) {
        Restore(ctx);
    }

    if (states_.size() != static_cast<size_t>(ctx->object->num)) {
        states_.assign(ctx->object->num, State{});
        static_cast<void>(storage_.Rebuild<kRecordBytes>(ctx, EncodeEmptyRecord, states_.size()));
        aul::logger::Debug(L"initialized in-memory cache");
    }

    auto& snapshots = states_[ctx->object->index].snapshots;
    snapshots.resize(std::max(ctx->object->frame_total, 0), sync::Snapshot{.time = -1.0});
    if (snapshots.empty()) {
        return {};
    }

    const auto& object = *ctx->object;
    const auto key = static_cast<size_t>(std::clamp(static_cast<int64_t>(object.origin_frame) - object.frame_s,
                                                    int64_t{0}, static_cast<int64_t>(snapshots.size() - 1uz)));
    snapshots[key] = sync::Capture(ctx);

    if (key >= 1uz && key <= 2uz) {
        UpdatePersistent(storage_, static_cast<int>(key - 1uz), snapshots[key], ctx);
    }

    const size_t st = key - std::min(key, 2uz);
    return {
        .frames = std::span<const sync::Snapshot>{snapshots}.subspan(st, std::min(3uz, snapshots.size() - st)),
        .curr = key - st,
    };
}

size_t Instance::EstimateMemory(const size_t idx) const noexcept {
    return sizeof(Instance) + (states_.size() * sizeof(State)) +
           (states_[idx].snapshots.size() * sizeof(sync::Snapshot));
}
}  // namespace blur::object::cache
