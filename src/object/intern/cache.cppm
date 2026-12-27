module blur.object:cache;

import std.compat;

import blur.aviutl;
import blur.mapping;

import :frame;
import :storage;

namespace blur::object::cache {
enum class Error : uint8_t {
    kTooFewFrames = 1u,
    kInvalidCount,
    kInvalidIndex,
    kObjectIdConflict,
    kLengthMismatch,
    kSnapshotUnavailable,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

struct Usage {
    size_t metadata;
    size_t mapped;
};

class Instance {
  public:
    [[nodiscard]] Usage usage() const noexcept;

    [[nodiscard]] std::expected<frame::Stencil, std::error_code> Update(const FILTER_PROC_VIDEO* ctx) noexcept;

  private:
    struct Layout {
        size_t frames;
        size_t objects;
    };

    struct Identity {
        int64_t id;
        int32_t frame;
    };

    class Collection {
      public:
        [[nodiscard]] static std::expected<Collection, std::error_code> Create(const Layout& layout) noexcept;

        // NOLINTBEGIN(readability-redundant-inline-specifier)
        [[nodiscard]] inline size_t frames() const noexcept { return frames_.size(); }
        [[nodiscard]] inline size_t objects() const noexcept { return last_.size(); }
        [[nodiscard]] inline std::optional<Identity>& last(const size_t object_idx) noexcept {
            return last_[object_idx];
        }
        // NOLINTEND(readability-redundant-inline-specifier)

        [[nodiscard]] Usage usage() const noexcept;

        [[nodiscard]] bool IsInitialized(size_t frame_idx) const noexcept;
        [[nodiscard]] std::error_code Read(size_t frame_idx, size_t object_idx,
                                           std::span<frame::Snapshot> dst) const noexcept;
        [[nodiscard]] std::error_code Write(size_t frame_idx, size_t object_idx, const frame::Snapshot& src) noexcept;

        template <typename Fn>
            requires requires(const Fn& fn, const frame::Snapshot& prev) {
                { fn(prev) } noexcept -> std::same_as<void>;
            }
        [[nodiscard]] std::error_code Resolve(const size_t frame_idx, const size_t object_idx, frame::Stencil& stencil,
                                              const Fn& inspect) noexcept {
            const size_t curr = stencil.curr_;
            const size_t st = frame_idx - curr;
            const size_t first = curr == 0uz ? 1uz : 0uz;
            const size_t second = curr == 2uz ? 1uz : 2uz;

            return mapping_.Access([&] noexcept {
                Copy(st + first, object_idx, stencil.frames_[first]);
                Copy(st + second, object_idx, stencil.frames_[second]);

                auto& slot = Slot(frame_idx, object_idx);
                inspect(std::as_const(slot));
                slot = stencil.frames_[curr];
            });
        }

      private:
        [[nodiscard]] frame::Snapshot& Slot(size_t frame_idx, size_t object_idx) noexcept;
        void Copy(size_t frame_idx, size_t object_idx, frame::Snapshot& dst) const noexcept;

        std::vector<std::optional<Identity>> last_;
        std::vector<frame::Snapshot*> frames_;
        mapping::File mapping_;
    };

    [[nodiscard]] static std::expected<Layout, std::error_code> Validate(const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Init(const Layout& layout, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Rebuild(const FILTER_PROC_VIDEO* ctx) noexcept;
    void Persist(size_t idx, const frame::Snapshot& snapshot, const FILTER_PROC_VIDEO* ctx) noexcept;
    [[nodiscard]] std::error_code Restore(const Layout& layout) noexcept;

    Collection collection_;
    storage::Store storage_;
    bool is_cleared_ = false;
};
}  // namespace blur::object::cache

template <>
struct std::is_error_code_enum<blur::object::cache::Error> : std::true_type {};
